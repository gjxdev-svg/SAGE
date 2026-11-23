using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Loader;

namespace Sage.Interop;

public static class Bootstrap
{
    /// <summary>Called once by the native host: receives the native table, fills the managed one.</summary>
    [UnmanagedCallersOnly]
    public static unsafe void Initialize(nint native, nint managed)
    {
        Native.Api = *(NativeApi*)native;

        var m = (ManagedApi*)managed;
        m->LoadGameAssembly   = &ScriptRuntime.LoadGameAssembly;
        m->UnloadGameAssembly = &ScriptRuntime.UnloadGameAssembly;
        m->CreateScript       = &ScriptRuntime.CreateScript;
        m->DestroyScript      = &ScriptRuntime.DestroyScript;
        m->Update             = &ScriptRuntime.Update;
        m->FixedUpdate        = &ScriptRuntime.FixedUpdate;
        m->Render             = &ScriptRuntime.Render;
    }
}

/// <summary>
/// Collectible context that holds the game's scripts. SageScriptCore (this assembly) is loaded by the native host into its
/// own context, so the game DLL cannot find it by file name. Resolve it to the instance that is already running: that is also
/// what makes <c>typeof(ScriptBehaviour).IsAssignableFrom(...)</c> and the native function table work for game scripts.
/// </summary>
internal sealed class ScriptLoadContext : AssemblyLoadContext
{
    static readonly Assembly s_core = typeof(ScriptBehaviour).Assembly;

    public ScriptLoadContext() : base("GameScripts", isCollectible: true) { }

    protected override Assembly? Load(AssemblyName assemblyName) =>
        string.Equals(assemblyName.Name, s_core.GetName().Name, StringComparison.Ordinal) ? s_core : null;
}

// Exceptions must never cross into native code: every entry point catches and logs.
internal static unsafe class ScriptRuntime
{
    static ScriptLoadContext? s_context;
    static readonly Dictionary<string, Type> s_types = [];
    static readonly Dictionary<ulong, ScriptBehaviour> s_byEntity = [];
    static readonly List<ScriptBehaviour> s_list = [];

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
                if (t is { IsAbstract: false } && typeof(ScriptBehaviour).IsAssignableFrom(t))
                    s_types[t.Name] = t;
            }

            s_context = ctx;
            Log.Info($"Scripts loaded: {s_types.Count} script class(es) from {Path.GetFileName(p)}");
            return 1;
        }
        catch (Exception e)
        {
            Log.Error($"LoadGameAssembly failed: {e}");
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
                Log.Warn("Script assembly was not fully unloaded (a static field, thread or timer still references its types).");
        }
        catch (Exception e)
        {
            Log.Error($"UnloadGameAssembly failed: {e}");
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    static WeakReference? UnloadInternal()
    {
        foreach (ScriptBehaviour s in s_list)
        {
            try { s.OnDestroy(); }
            catch (Exception e) { Log.Error($"{s.GetType().Name}.OnDestroy: {e}"); }
        }
        s_list.Clear();
        s_byEntity.Clear();
        s_types.Clear();

        if (s_context is null) return null;
        var weak = new WeakReference(s_context);
        s_context.Unload();
        s_context = null;
        return weak;
    }

    [UnmanagedCallersOnly]
    public static int CreateScript(ulong entity, byte* className)
    {
        string name = Marshal.PtrToStringUTF8((nint)className) ?? "";
        try
        {
            if (!s_types.TryGetValue(name, out Type? type))
            {
                Log.Error($"Script class '{name}' not found (entity {entity})");
                return 0;
            }

            var script = (ScriptBehaviour)Activator.CreateInstance(type)!;
            script.Entity = new Entity(entity);
            s_byEntity[entity] = script;
            s_list.Add(script);
            script.OnStart();
            return 1;
        }
        catch (Exception e)
        {
            Log.Error($"Creating script '{name}': {e}");
            return 0;
        }
    }

    [UnmanagedCallersOnly]
    public static void DestroyScript(ulong entity)
    {
        if (!s_byEntity.Remove(entity, out ScriptBehaviour? s)) return;
        s_list.Remove(s);
        try { s.OnDestroy(); }
        catch (Exception e) { Log.Error($"{s.GetType().Name}.OnDestroy: {e}"); }
    }

    [UnmanagedCallersOnly]
    public static void Update(float dt)
    {
        foreach (ScriptBehaviour s in s_list)
        {
            if (s.Faulted) continue;
            try { s.OnUpdate(dt); }
            catch (Exception e)
            {
                s.Faulted = true;
                Log.Error($"{s.GetType().Name}.OnUpdate threw, script disabled: {e}");
            }
        }
    }

    [UnmanagedCallersOnly]
    public static void FixedUpdate(float dt)
    {
        foreach (ScriptBehaviour s in s_list)
        {
            if (s.Faulted) continue;
            try { s.OnFixedUpdate(dt); }
            catch (Exception e)
            {
                s.Faulted = true;
                Log.Error($"{s.GetType().Name}.OnFixedUpdate threw, script disabled: {e}");
            }
        }
    }

    [UnmanagedCallersOnly]
    public static void Render()
    {
        foreach (ScriptBehaviour s in s_list)
        {
            if (s.Faulted) continue;
            try { s.OnRender(); }
            catch (Exception e)
            {
                s.Faulted = true;
                Log.Error($"{s.GetType().Name}.OnRender threw, script disabled: {e}");
            }
        }
    }
}