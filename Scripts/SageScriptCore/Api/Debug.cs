using System.Diagnostics;
using System.Runtime.CompilerServices;
using Sage.Interop;

namespace Sage;

public static partial class Api
{
    /// <summary>Writes a normal message. Accepts any number of values: Print("Coins:", coins).</summary>
    [Blueprint("Debug")] public static void Print(params object?[] values)        => Write(LogLevel.Info, values);
    /// <summary>Writes a yellow warning (color shows in terminals that support it).</summary>
    [Blueprint("Debug")] public static void PrintWarning(params object?[] values) => Write(LogLevel.Warn, values);
    /// <summary>Writes a red error (color shows in terminals that support it).</summary>
    [Blueprint("Debug")] public static void PrintError(params object?[] values)   => Write(LogLevel.Error, values);

    /// <summary>Writes a message under your own category, for example Log("combat", "hit for", damage). The category shows in the Console's Source column and can be hidden there.</summary>
    /// <param name="category">A short name such as "combat" or "ai". Letters, digits, _ and - only; anything else is removed.</param>
    /// <param name="values">What to write. Any number of values, joined with spaces.</param>
    [Blueprint("Debug")] public static void Log(string category, params object?[] values) => Write(LogLevel.Info, values, category);
    /// <summary>Like Log, but shown as a yellow warning.</summary>
    /// <param name="category">A short name such as "combat" or "ai".</param>
    /// <param name="values">What to write.</param>
    [Blueprint("Debug")] public static void LogWarning(string category, params object?[] values) => Write(LogLevel.Warn, values, category);
    /// <summary>Like Log, but shown as a red error.</summary>
    /// <param name="category">A short name such as "combat" or "ai".</param>
    /// <param name="values">What to write.</param>
    [Blueprint("Debug")] public static void LogError(string category, params object?[] values) => Write(LogLevel.Error, values, category);

    static void Write(LogLevel level, object?[] values, string? category = null)
    {
        CallerLocation(out string? file, out int line);
        Native.LogAt(level, CleanCategory(category), string.Join(' ', values), file, line);
    }

    // The Console source for Log("combat", ...): lower case, only a-z, 0-9, _ and - (it must start with a letter). null = "script".
    static string? CleanCategory(string? category)
    {
        if (string.IsNullOrEmpty(category)) return null;
        var clean = new System.Text.StringBuilder();
        foreach (char c in category.ToLowerInvariant())
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')
                clean.Append(c);
        if (clean.Length == 0 || !(clean[0] >= 'a' && clean[0] <= 'z')) return null;
        if (clean.Length > 24) clean.Length = 24;
        return clean.ToString();
    }

    // ---- where was Print called from? -----------------------------------------------------------------------------------------
    // The first stack frame that is not the engine's own is the script line that wrote the message. The file name and line come
    // from the game's .pdb (loaded next to the DLL). Looking them up is slower than walking the stack, so every (method, IL
    // offset) is looked up once and remembered. The cache holds only numbers and strings (no types), and is cleared on reload.
    static readonly Dictionary<(nint Method, int Offset), (string? File, int Line)> s_locations = [];

    [MethodImpl(MethodImplOptions.NoInlining)]
    static void CallerLocation(out string? file, out int line)
    {
        file = null;
        line = 0;
        try
        {
            if (!FindScriptFrame(new StackTrace(false), out StackFrame? frame)) return;
            var key = (frame!.GetMethod()!.MethodHandle.Value, frame.GetILOffset());
            if (!s_locations.TryGetValue(key, out var found))
            {
                // first time: ask again with file information on (this is the slow part)
                found = FindScriptFrame(new StackTrace(true), out StackFrame? detailed) && detailed!.GetFileName() is { Length: > 0 } name
                    ? (name, detailed!.GetFileLineNumber())
                    : (null, 0);
                s_locations[key] = found;
            }
            file = found.File;
            line = found.Line;
        }
        catch
        {
            // never let a message fail because its location could not be found
        }
    }

    static bool FindScriptFrame(StackTrace trace, out StackFrame? frame)
    {
        System.Reflection.Assembly core = typeof(Api).Assembly;
        for (int i = 0; i < trace.FrameCount; i++)
        {
            StackFrame? f = trace.GetFrame(i);
            System.Reflection.MethodBase? method = f?.GetMethod();
            if (method?.DeclaringType is null || method.Module.Assembly == core) continue;   // the engine's own frames
            frame = f;
            return true;
        }
        frame = null;
        return false;
    }
}