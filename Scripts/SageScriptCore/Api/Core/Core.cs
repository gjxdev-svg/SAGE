using Sage.Interop;

namespace Sage;

public static partial class Api
{
    // Set by ScriptRuntime around every script callback.
    internal static Entity Current;
    internal static float FrameTime;
    internal static float ElapsedTime;
    // True only while the Draw() methods run. Screen drawing is ignored by the engine at any other time.
    internal static bool InDraw;

    static readonly HashSet<string> s_warned = [];

    // Typos in key or action names are reported once instead of failing silently.
    internal static void WarnOnce(string message)
    {
        if (s_warned.Add(message)) Native.Log(LogLevel.Warn, message);
    }

    internal static void Reset()
    {
        Current = default;
        FrameTime = ElapsedTime = 0f;
        InDraw = false;
        s_warned.Clear();
        s_locations.Clear();
        s_actions.Clear();
        s_actionTypes.Clear();
        Clock.Reset();
    }
}