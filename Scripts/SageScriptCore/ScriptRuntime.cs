using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Loader;

namespace Sage.Interop;

public static class Bootstrap
{
    /// <summary>Called once by the native host: receives the native table, fills the managed one.</summary>
    [UnmanagedCallersOnly]
    public static unsafe void Initialize(nint native, nint managed, int nativeSize)
    {
        // A size mismatch means the C++ and C# tables are out of sync: leave 'managed' empty so the engine reports it.
        if (nativeSize != sizeof(NativeApi))
        {
            Console.Error.WriteLine($"SAGE: native API table is {nativeSize} bytes, C# expects {sizeof(NativeApi)}. Rebuild both.");
            return;
        }

        Native.Api = *(NativeApi*)native;

        // Console.WriteLine and Console.Error from scripts show up in the editor's Console too.
        Console.SetOut(new ConsoleWriter(LogLevel.Info));
        Console.SetError(new ConsoleWriter(LogLevel.Error));

        var m = (ManagedApi*)managed;
        m->LoadGameAssembly   = &ScriptRuntime.LoadGameAssembly;
        m->UnloadGameAssembly = &ScriptRuntime.UnloadGameAssembly;
        m->CreateScript       = &ScriptRuntime.CreateScript;
        m->DescribeScript     = &ScriptRuntime.DescribeScript;
        m->ListDataTypes      = &ScriptRuntime.ListDataTypes;
        m->DestroyScript      = &ScriptRuntime.DestroyScript;
        m->Update             = &ScriptRuntime.Update;
        m->FixedUpdate        = &ScriptRuntime.FixedUpdate;
        m->Render             = &ScriptRuntime.Render;
        m->EndPlay            = &ScriptRuntime.EndPlay;
    }
}

/// <summary>Sends what is written to System.Console to the engine log, one line at a time.</summary>
internal sealed class ConsoleWriter(LogLevel level) : TextWriter
{
    readonly System.Text.StringBuilder _line = new();

    public override System.Text.Encoding Encoding => System.Text.Encoding.UTF8;

    public override void Write(char value)
    {
        if (value == '\n') Send();
        else if (value != '\r') _line.Append(value);
    }

    public override void Write(string? value)
    {
        if (value is null) return;
        foreach (char c in value) Write(c);
    }

    public override void Flush()
    {
        if (_line.Length > 0) Send();
    }

    void Send()
    {
        Native.Log(level, _line.ToString());
        _line.Clear();
    }
}

/// <summary>
/// Collectible context that holds the game's scripts. SageScriptCore (this assembly) is loaded by the native host into its
/// own context, so the game DLL cannot find it by file name. Resolve it to the instance that is already running: that is also
/// what makes <c>typeof(Script).IsAssignableFrom(...)</c> and the native function table work for game scripts.
/// </summary>
internal sealed class ScriptLoadContext : AssemblyLoadContext
{
    static readonly Assembly s_core = typeof(Script).Assembly;

    public ScriptLoadContext() : base("GameScripts", isCollectible: true) { }

    protected override Assembly? Load(AssemblyName assemblyName) =>
        string.Equals(assemblyName.Name, s_core.GetName().Name, StringComparison.Ordinal) ? s_core : null;
}

// Exceptions must never cross into native code: every entry point catches and logs.
internal static unsafe class ScriptRuntime
{
    static ScriptLoadContext? s_context;
    static readonly Dictionary<string, Type> s_types = new() { ["UICanvas"] = typeof(Sage.UI.UICanvas) };   // built-in scripts are always there
    static readonly Dictionary<string, Type> s_dataTypes = [];
    internal static IReadOnlyDictionary<string, Type> DataTypes => s_dataTypes;
    static readonly Dictionary<ulong, Instance> s_byEntity = [];
    static readonly List<Instance> s_list = [];

    [UnmanagedCallersOnly]
    public static int LoadGameAssembly(byte* path)
    {
        try
        {
            string p = Marshal.PtrToStringUTF8((nint)path)!;
            UnloadInternal();

            // Load from memory so the DLL on disk is never locked (Windows) and can be rebuilt.
            var ctx = new ScriptLoadContext();
            using var dll = new MemoryStream(File.ReadAllBytes(p));

            string pdbPath = Path.ChangeExtension(p, ".pdb");
            Assembly asm;
            if (File.Exists(pdbPath))
            {
                using var pdb = new MemoryStream(File.ReadAllBytes(pdbPath));
                asm = ctx.LoadFromStream(dll, pdb);
            }
            else
            {
                asm = ctx.LoadFromStream(dll);
            }

            foreach (Type t in asm.GetTypes())
            {
                if (t is { IsAbstract: false } && typeof(Script).IsAssignableFrom(t))
                    s_types[t.Name] = t;
                else if (t is { IsAbstract: false } && typeof(DataAsset).IsAssignableFrom(t))
                    s_dataTypes[t.Name] = t;
            }

            s_context = ctx;

            // The Actions class generated from controls.input binds its keys here, also after a hot reload.
            Native.ResetControls();
            asm.GetType("Actions")?.GetMethod("Register", BindingFlags.Static | BindingFlags.NonPublic)?.Invoke(null, null);
            Api.Print($"Scripts loaded: {s_types.Count} script class(es), {s_dataTypes.Count} data asset class(es) from {Path.GetFileName(p)}");
            return 1;
        }
        catch (Exception e)
        {
            Api.PrintError($"LoadGameAssembly failed: {e}");
            return 0;
        }
    }

    [UnmanagedCallersOnly]
    public static void UnloadGameAssembly()
    {
        try
        {
            WeakReference? weak = UnloadInternal();
            for (int i = 0; i < 3; i++)
            {
                GC.Collect();
                GC.WaitForPendingFinalizers();
            }
            if (weak is { IsAlive: true })
                Api.PrintWarning("Script assembly was not fully unloaded (a static field, thread or timer still references its types).");
        }
        catch (Exception e)
        {
            Api.PrintError($"UnloadGameAssembly failed: {e}");
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    static WeakReference? UnloadInternal()
    {
        foreach (Instance s in s_list.ToArray()) s.Destroy();
        s_list.Clear();
        s_byEntity.Clear();
        s_types.Clear();
        s_types["UICanvas"] = typeof(Sage.UI.UICanvas);
        s_dataTypes.Clear();
        s_touching.Clear();
        s_overlapping.Clear();
        SaveData.Reset();
        AssetStore.Reset();
        Api.Reset();
        UI.Ui.Reset();
        UI.UiJson.Reset();
        Sage.Sound.StopAll();

        if (s_context is null) return null;
        var weak = new WeakReference(s_context);
        s_context.Unload();
        s_context = null;
        return weak;
    }

    [UnmanagedCallersOnly]
    public static int CreateScript(ulong entity, byte* className, byte* fields)
    {
        string name = Marshal.PtrToStringUTF8((nint)className) ?? "";
        string? fieldsJson = fields == null ? null : Marshal.PtrToStringUTF8((nint)fields);
        try
        {
            if (!s_types.TryGetValue(name, out Type? type))
            {
                Api.PrintError($"Script class '{name}' not found (entity {entity})");
                return 0;
            }

            var instance = new Instance(type, new Entity(entity), fieldsJson);
            s_byEntity[entity] = instance;
            s_list.Add(instance);
            instance.Create();   // Awake, OnEnable, Start
            return 1;
        }
        catch (Exception e)
        {
            Api.PrintError($"Creating script '{name}': {e}");
            return 0;
        }
    }

    /// <summary>Writes the script's fields (see ScriptFields.Describe) as UTF-8 JSON into buf. Returns the byte count, or -1.</summary>
    [UnmanagedCallersOnly]
    public static int DescribeScript(byte* className, byte* buf, int cap)
    {
        try
        {
            string name = Marshal.PtrToStringUTF8((nint)className) ?? "";
            if (!s_types.TryGetValue(name, out Type? type) && !s_dataTypes.TryGetValue(name, out type)) return -1;
            byte[] bytes = System.Text.Encoding.UTF8.GetBytes(ScriptFields.Describe(type));
            if (bytes.Length + 1 > cap) return -1;
            Marshal.Copy(bytes, 0, (nint)buf, bytes.Length);
            buf[bytes.Length] = 0;
            return bytes.Length;
        }
        catch (Exception e) { Api.PrintError($"DescribeScript: {e}"); return -1; }
    }

    /// <summary>Names of the data asset classes in the game assembly, as a JSON array, for the Create menu.</summary>
    [UnmanagedCallersOnly]
    public static int ListDataTypes(byte* buf, int cap)
    {
        try
        {
            var list = new System.Text.Json.Nodes.JsonArray();
            foreach (string n in s_dataTypes.Keys.Order()) list.Add(n);
            byte[] bytes = System.Text.Encoding.UTF8.GetBytes(list.ToJsonString());
            if (bytes.Length + 1 > cap) return -1;
            Marshal.Copy(bytes, 0, (nint)buf, bytes.Length);
            buf[bytes.Length] = 0;
            return bytes.Length;
        }
        catch (Exception e) { Api.PrintError($"ListDataTypes: {e}"); return -1; }
    }

    [UnmanagedCallersOnly]
    public static void DestroyScript(ulong entity)
    {
        if (!s_byEntity.Remove(entity, out Instance? s)) return;
        s_list.Remove(s);
        s.Destroy();   // OnDisable, then End / OnDestroy
    }

    // ---- lookups for GetScript / FindScript / SendMessage ------------------------------------------------------------
    internal static Script? ScriptOf(ulong entity) =>
        s_byEntity.TryGetValue(entity, out Instance? s) && !s.Dead ? s.Script : null;

    internal static void CollectScripts(Type type, List<Script> into)
    {
        foreach (Instance s in s_list)
            if (!s.Dead && type.IsInstanceOfType(s.Script)) into.Add(s.Script);
    }

    // Scripts can be created or removed while a pass runs (Destroy, AddScript ...): every pass walks a copy of the list.
    static Instance[] s_snapshot = new Instance[64];
    static int Snapshot()
    {
        if (s_snapshot.Length < s_list.Count) s_snapshot = new Instance[Math.Max(s_list.Count, s_snapshot.Length * 2)];
        s_list.CopyTo(s_snapshot);
        return s_list.Count;
    }

    [UnmanagedCallersOnly]
    public static void EndPlay()
    {
        try
        {
            UI.Ui.Reset();
            Sage.Sound.StopAll();
        }
        catch (Exception e) { Api.PrintError($"EndPlay: {e}"); }
    }

    [UnmanagedCallersOnly]
    public static void Update(float dt)
    {
        try
        {
            // Native owns Clock.Scale (it also slows physics and the built-in systems), so a restart can reset it.
            float scaled = dt * Native.GetTimeScale();
            Clock.Unscaled = dt;
            Clock.UnscaledTotal += dt;
            Clock.Frames++;
            Api.ElapsedTime += scaled;

            // Frame order: every Update, then routines and Invoke, then every LateUpdate, then the end of the frame.
            int n = Snapshot();
            for (int i = 0; i < n; i++) s_snapshot[i].Tick(scaled, dt);
            n = Snapshot();
            for (int i = 0; i < n; i++) s_snapshot[i].RunCoroutines(RoutineWait.Stage.Update, scaled, dt);
            n = Snapshot();
            for (int i = 0; i < n; i++) s_snapshot[i].Run(s_snapshot[i].LateUpdate, "LateUpdate", scaled);
            n = Snapshot();
            for (int i = 0; i < n; i++) s_snapshot[i].RunCoroutines(RoutineWait.Stage.EndOfFrame, scaled, dt);
            Array.Clear(s_snapshot, 0, s_snapshot.Length);   // do not keep removed scripts (and their assembly) alive
            UI.Ui.Update(dt);
        }
        catch (Exception e) { Api.PrintError($"Update: {e}"); }
    }

    [UnmanagedCallersOnly]
    public static void FixedUpdate(float dt)
    {
        try
        {
            float scale = Native.GetTimeScale();
            if (scale <= 0f) return;   // paused: physics does not step either, so there is nothing new to react to
            float scaled = dt * scale;
            Clock.FixedTotal += scaled;

            DispatchHits(scaled);
            DispatchPhysicsEvents(scaled);
            int n = Snapshot();
            for (int i = 0; i < n; i++) s_snapshot[i].Run(s_snapshot[i].FixedUpdate, "FixedUpdate", scaled);
            n = Snapshot();
            for (int i = 0; i < n; i++) s_snapshot[i].RunCoroutines(RoutineWait.Stage.FixedUpdate, scaled, dt);
            Array.Clear(s_snapshot, 0, s_snapshot.Length);
        }
        catch (Exception e) { Api.PrintError($"FixedUpdate: {e}"); }
    }

    [UnmanagedCallersOnly]
    public static void Render()
    {
        Api.InDraw = true;
        try
        {
            int n = Snapshot();
            for (int i = 0; i < n; i++) s_snapshot[i].Run(s_snapshot[i].Draw, "Draw", 0f);
            Array.Clear(s_snapshot, 0, s_snapshot.Length);
            UI.Ui.Draw();
        }
        catch (Exception e) { Api.PrintError($"Render: {e}"); }
        finally { Api.InDraw = false; }
    }

    static readonly ulong[] s_contacts = new ulong[4096];   // 2048 pairs per physics step

    // Event kinds: the index into Instance._events, and the order of the native physics event lists (0 collision exit, 1 trigger enter, 2 trigger exit).
    const int CollisionExit = 0, CollisionStay = 1, TriggerEnter = 2, TriggerExit = 3, TriggerStay = 4;
    static readonly string[] EventNames = { "OnCollisionExit2D", "OnCollisionStay2D", "OnTriggerEnter2D", "OnTriggerExit2D", "OnTriggerStay2D" };

    // Pairs that are touching / overlapping right now, so the Stay callbacks can run every step. Key: (a, b) as the physics reported them.
    static readonly HashSet<(ulong, ulong)> s_touching = new(), s_overlapping = new();
    static readonly List<(ulong, ulong)> s_stale = new();

    static bool Gone(ulong id) => id != 0 && !Native.IsAlive(id);

    static void DispatchPhysicsEvents(float dt)
    {
        try
        {
            int count = Native.GetPhysicsEvents(1, s_contacts);                       // trigger enter: (the trigger, the visitor)
            for (int i = 0; i < count; i++)
            {
                ulong a = s_contacts[2 * i], b = s_contacts[2 * i + 1];
                s_overlapping.Add((a, b));
                DeliverEvent(a, b, TriggerEnter, dt);
                DeliverEvent(b, a, TriggerEnter, dt);
            }
            count = Native.GetPhysicsEvents(2, s_contacts);                           // trigger exit
            for (int i = 0; i < count; i++)
            {
                ulong a = s_contacts[2 * i], b = s_contacts[2 * i + 1];
                s_overlapping.Remove((a, b));
                DeliverEvent(a, b, TriggerExit, dt);
                DeliverEvent(b, a, TriggerExit, dt);
            }
            count = Native.GetPhysicsEvents(0, s_contacts);                           // collision exit
            for (int i = 0; i < count; i++)
            {
                ulong a = s_contacts[2 * i], b = s_contacts[2 * i + 1];
                if (!s_touching.Remove((a, b))) s_touching.Remove((b, a));
                DeliverEvent(a, b, CollisionExit, dt);
                DeliverEvent(b, a, CollisionExit, dt);
            }

            Stay(s_overlapping, TriggerStay, dt);
            Stay(s_touching, CollisionStay, dt);
        }
        catch (Exception e) { Api.PrintError($"Trigger / collision events: {e}"); }
    }

    // Calls the Stay callback on both sides of every pair still together. A pair with a destroyed object is dropped.
    static void Stay(HashSet<(ulong, ulong)> pairs, int kind, float dt)
    {
        if (pairs.Count == 0) return;
        s_stale.Clear();
        foreach (var pair in pairs.ToArray())
        {
            if (Gone(pair.Item1) || Gone(pair.Item2)) { s_stale.Add(pair); continue; }
            DeliverEvent(pair.Item1, pair.Item2, kind, dt);
            DeliverEvent(pair.Item2, pair.Item1, kind, dt);
        }
        foreach (var pair in s_stale) pairs.Remove(pair);
    }

    static void DeliverEvent(ulong self, ulong other, int kind, float dt)
    {
        if (s_byEntity.TryGetValue(self, out Instance? s) && Native.IsAlive(self)) s.RunEvent(kind, new Entity(other), dt);
    }

    // Calls Hit(other) on both sides of every contact that began in the last physics step.
    static void DispatchHits(float dt)
    {
        try
        {
            int count = Native.GetContacts(s_contacts);
            for (int i = 0; i < count; i++)
            {
                ulong a = s_contacts[2 * i], b = s_contacts[2 * i + 1];
                s_touching.Add((a, b));
                Deliver(a, b, dt);
                Deliver(b, a, dt);
            }
        }
        catch (Exception e) { Api.PrintError($"Hit detection: {e}"); }
    }

    // 'other' is 0 for the level's own walls and floors. A destroyed object gets no more hits.
    static void Deliver(ulong self, ulong other, float dt)
    {
        if (s_byEntity.TryGetValue(self, out Instance? s) && Native.IsAlive(self)) s.RunHit(new Entity(other), dt);
    }

    // One running script and the methods it chose to define.
    sealed class Instance
    {
        public readonly Action? Awake, OnEnable, OnDisable, Start, Update, LateUpdate, FixedUpdate, Draw, End;
        readonly Action<Entity>? _hit;
        readonly Action<Entity>?[] _events = new Action<Entity>?[5];   // see EventKind
        readonly Entity _entity;
        readonly string _name;
        public readonly Script Script;
        bool _faulted;
        bool _wasOn;           // was the script switched on at the last check (for OnEnable / OnDisable)
        public bool Dead;      // removed: gets no more calls

        public Instance(Type type, Entity entity, string? fields = null)
        {
            _entity = entity;
            _name = type.Name;

            Api.Current = entity;   // so field initializers and constructors can call the API
            object script;
            try { script = Activator.CreateInstance(type)!; }
            finally { Api.Current = default; }
            Script = (Script)script;
            Script.Self = entity;
            ScriptFields.Apply(script, fields);   // the values saved in the scene, before Start

            // A script is one class in two files: the blueprint half defines Blueprint_Start, Blueprint_Update ... and the code
            // half defines Start, Update ... Both are found; the blueprint's runs first, then the one written by hand.
            Awake       = Both(script, "Awake", "void Awake()");
            OnEnable    = Both(script, "OnEnable", "void OnEnable()");
            OnDisable   = Both(script, "OnDisable", "void OnDisable()");
            Start       = Both(script, "Start", "void Start()");
            Update      = Both(script, "Update", "void Update()");
            LateUpdate  = Both(script, "LateUpdate", "void LateUpdate()");
            FixedUpdate = Both(script, "FixedUpdate", "void FixedUpdate()");
            Draw        = Both(script, "Draw", "void Draw()");
            // Alternative callback names: OnDestroy is End, OnCollisionEnter2D is Hit.
            End         = Chain(Both(script, "End", "void End()"), Both(script, "OnDestroy", "void OnDestroy()"));
            _hit        = Chain(BothHit(script), Find<Action<Entity>>(script, "OnCollisionEnter2D", "void OnCollisionEnter2D(Entity other)", typeof(Entity)));
            for (int k = 0; k < EventNames.Length; k++)
                _events[k] = Find<Action<Entity>>(script, EventNames[k], $"void {EventNames[k]}(Entity other)", typeof(Entity));
        }

        static Action? Chain(Action? first, Action? second) => first is null ? second : second is null ? first : () => { first(); second(); };
        static Action<Entity>? Chain(Action<Entity>? first, Action<Entity>? second) =>
            first is null ? second : second is null ? first : other => { first(other); second(other); };

        /// <summary>Awake, OnEnable (if the script is on), then Start: in that order.</summary>
        public void Create()
        {
            Run(Awake, "Awake", 0f);
            _wasOn = Switchedon;
            if (_wasOn) Run(OnEnable, "OnEnable", 0f);
            Run(Start, "Start", 0f);
        }

        /// <summary>OnDisable (if it was on), then End / OnDestroy. Never called twice.</summary>
        public void Destroy()
        {
            if (Dead) return;
            if (_wasOn && OnDisable is not null) Run(OnDisable, "OnDisable", 0f);
            Run(End, "End", 0f);
            Script.Runner?.StopAll();
            Script.Runner?.CancelInvoke(null);
            Dead = true;
        }

        /// <summary>One frame of this script: notices a switch on / off (OnEnable / OnDisable), then Update.</summary>
        public void Tick(float scaledDt, float realDt)
        {
            if (Dead || _faulted) return;
            bool on = Switchedon;
            if (on != _wasOn)
            {
                _wasOn = on;
                Run(on ? OnEnable : OnDisable, on ? "OnEnable" : "OnDisable", scaledDt, force: true);
            }
            Run(Update, "Update", scaledDt);
        }

        /// <summary>Resumes the script's routines and Invoke timers for this part of the frame.</summary>
        public void RunCoroutines(RoutineWait.Stage stage, float scaledDt, float realDt)
        {
            RoutineRunner? runner = Script.Runner;
            if (runner is null || !runner.Any || Dead || _faulted || !Switchedon) return;
            Enter(scaledDt);
            try { runner.Tick(stage, scaledDt, realDt); }
            catch (Exception e) { Fault("routines", e); }
            finally { Api.Current = default; }
        }

        const string BlueprintPrefix = "Blueprint_";

        // One callable for an event: the blueprint half, then the code half. A throw in the first one is logged and does not stop the second.
        Action? Both(object script, string name, string signature)
        {
            Action? blueprint = Find<Action>(script, BlueprintPrefix + name, "void " + BlueprintPrefix + signature.Substring(5));
            Action? code = Find<Action>(script, name, signature);
            if (blueprint is null) return code;
            if (code is null) return blueprint;
            return () =>
            {
                try { blueprint(); }
                catch (Exception e) { Fault(BlueprintPrefix + name, e); }
                code();
            };
        }

        Action<Entity>? BothHit(object script)
        {
            Action<Entity>? blueprint = Find<Action<Entity>>(script, BlueprintPrefix + "Hit", "void Blueprint_Hit(Entity other)", typeof(Entity));
            Action<Entity>? code = Find<Action<Entity>>(script, "Hit", "void Hit(Entity other)", typeof(Entity));
            if (blueprint is null) return code;
            if (code is null) return blueprint;
            return other =>
            {
                try { blueprint(other); }
                catch (Exception e) { Fault(BlueprintPrefix + "Hit", e); }
                code(other);
            };
        }

        // Runs one method with this script's object as "self". A script that throws is disabled.
        const int ScriptComponent = 3;   // the Script switch (Native.IsComponentEnabled)
        bool _startPending;              // Start was due while the script was switched off

        bool Switchedon => Native.IsComponentEnabled(_entity.Id, ScriptComponent);

        public void Run(Action? method, string methodName, float dt, bool force = false)
        {
            if (_faulted || Dead && methodName != "End" && methodName != "OnDisable") return;
            if (methodName != "End" && !force && methodName != "OnDisable")
            {
                // A script that is switched off does nothing. Start waits until it is switched on.
                if (!Switchedon) { if (methodName == "Start") _startPending = true; return; }
                if (_startPending && methodName != "Start")
                {
                    _startPending = false;
                    if (Start is not null) { Enter(dt); try { Start(); } catch (Exception e) { Fault("Start", e); } finally { Api.Current = default; } }
                    if (_faulted) return;
                }
            }
            if (method is null) return;
            Enter(dt);
            try { method(); }
            catch (Exception e) { Fault(methodName, e); }
            finally { Api.Current = default; }
        }

        /// <summary>OnCollisionExit2D / OnCollisionStay2D / OnTriggerEnter2D / OnTriggerExit2D / OnTriggerStay2D, if the script has it.</summary>
        public void RunEvent(int kind, Entity other, float dt)
        {
            Action<Entity>? call = _events[kind];
            if (call is null || _faulted || !Switchedon) return;
            Enter(dt);
            try { call(other); }
            catch (Exception e) { Fault(EventNames[kind], e); }
            finally { Api.Current = default; }
        }

        public void RunHit(Entity other, float dt)
        {
            if (_hit is null || _faulted || !Switchedon) return;
            Enter(dt);
            try { _hit(other); }
            catch (Exception e) { Fault("Hit", e); }
            finally { Api.Current = default; }
        }

        void Enter(float dt)
        {
            Api.Current = _entity;
            Api.FrameTime = dt;
        }

        void Fault(string methodName, Exception e)
        {
            _faulted = true;
            Api.PrintError($"{_name}.{methodName} threw, script disabled: {Describe(e)}");
        }

        // The exception and where it happened in the game's code, without the engine's own stack frames.
        static string Describe(Exception e) =>
            string.Join('\n', e.ToString().Split('\n').Where(line => !line.Contains("at Sage.Interop."))).TrimEnd();

        static T? Find<T>(object script, string name, string signature, params Type[] parameters) where T : Delegate
        {
            // Walk the base classes too: private methods are not returned for derived types.
            for (Type? t = script.GetType(); t is not null && t != typeof(Script); t = t.BaseType)
            {
                const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public |
                                           BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
                foreach (MethodInfo m in t.GetMethods(flags))
                {
                    if (m.Name != name) continue;
                    if (m.ReturnType == typeof(void) && m.GetParameters().Select(p => p.ParameterType).SequenceEqual(parameters))
                        return m.CreateDelegate<T>(script);
                    Api.PrintWarning($"{t.Name}.{name} is ignored: it must be '{signature}'");
                }
            }
            return null;
        }
    }
}