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
    static readonly Dictionary<string, Type> s_types = [];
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
        foreach (Instance s in s_list) s.Run(s.End, "End", 0f);
        s_list.Clear();
        s_byEntity.Clear();
        s_types.Clear();
        s_dataTypes.Clear();
        AssetStore.Reset();
        Api.Reset();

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
            instance.Run(instance.Start, "Start", 0f);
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
        s.Run(s.End, "End", 0f);
    }

    [UnmanagedCallersOnly]
    public static void Update(float dt)
    {
        Api.ElapsedTime += dt;
        foreach (Instance s in s_list) s.Run(s.Update, "Update", dt);
    }

    [UnmanagedCallersOnly]
    public static void FixedUpdate(float dt)
    {
        DispatchHits(dt);
        foreach (Instance s in s_list) s.Run(s.FixedUpdate, "FixedUpdate", dt);
    }

    [UnmanagedCallersOnly]
    public static void Render()
    {
        Api.InDraw = true;
        try { foreach (Instance s in s_list) s.Run(s.Draw, "Draw", 0f); }
        finally { Api.InDraw = false; }
    }

    static readonly ulong[] s_contacts = new ulong[4096];   // 2048 pairs per physics step

    // Calls Hit(other) on both sides of every contact that began in the last physics step.
    static void DispatchHits(float dt)
    {
        try
        {
            int count = Native.GetContacts(s_contacts);
            for (int i = 0; i < count; i++)
            {
                ulong a = s_contacts[2 * i], b = s_contacts[2 * i + 1];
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
        public readonly Action? Start, Update, FixedUpdate, Draw, End;
        readonly Action<Entity>? _hit;
        readonly Entity _entity;
        readonly string _name;
        bool _faulted;

        public Instance(Type type, Entity entity, string? fields = null)
        {
            _entity = entity;
            _name = type.Name;

            Api.Current = entity;   // so field initializers and constructors can call the API
            object script;
            try { script = Activator.CreateInstance(type)!; }
            finally { Api.Current = default; }
            ScriptFields.Apply(script, fields);   // the values saved in the scene, before Start

            // A script is one class in two files: the blueprint half defines Blueprint_Start, Blueprint_Update ... and the code
            // half defines Start, Update ... Both are found; the blueprint's runs first, then the one written by hand.
            Start       = Both(script, "Start", "void Start()");
            Update      = Both(script, "Update", "void Update()");
            FixedUpdate = Both(script, "FixedUpdate", "void FixedUpdate()");
            Draw        = Both(script, "Draw", "void Draw()");
            End         = Both(script, "End", "void End()");
            _hit        = BothHit(script);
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

        public void Run(Action? method, string methodName, float dt)
        {
            if (_faulted) return;
            if (methodName != "End")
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