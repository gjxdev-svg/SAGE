using Sage.Interop;

namespace Sage;

/// <summary>
/// Game time. <c>Clock.DeltaTime</c> is the number of seconds covered by the current Update, or the fixed step inside FixedUpdate.
/// <c>Clock.Scale</c> changes the speed of the whole game: 0.5 is slow motion, 2 is double speed, 0 pauses scripts, routines and physics.
/// </summary>
public static class Clock
{
    internal const float FixedStep = 1f / 60f;

    static float s_scale = 1f;
    internal static float Unscaled;           // real seconds covered by the last Update
    internal static float UnscaledTotal;      // real seconds since the scripts loaded
    internal static float FixedTotal;
    internal static int Frames;

    /// <summary>Seconds covered by this Update (or FixedUpdate), already multiplied by Scale.</summary>
    public static float DeltaTime => Api.FrameTime;
    /// <summary>Seconds covered by this Update, ignoring Scale. Use it for menus that must keep working while the game is paused.</summary>
    public static float UnscaledDeltaTime => Unscaled;
    /// <summary>Length of one physics step: 1/60 s.</summary>
    public static float FixedDeltaTime => FixedStep;
    /// <summary>Seconds since the scripts were loaded, affected by Scale.</summary>
    public static float Elapsed => Api.ElapsedTime;
    /// <summary>Real seconds since the scripts were loaded, ignoring Scale.</summary>
    public static float UnscaledElapsed => UnscaledTotal;
    /// <summary>Seconds of physics steps since the scripts were loaded, affected by Scale.</summary>
    public static float FixedElapsed => FixedTotal;
    /// <summary>Number of frames since the scripts were loaded.</summary>
    public static int FrameCount => Frames;

    /// <summary>Game speed. 1 is normal; 0 pauses scripts, routines, Invoke and physics; 2 is double speed. Values below 0 are clamped to 0.</summary>
    public static float Scale
    {
        get => Native.GetTimeScale();
        set
        {
            s_scale = float.IsFinite(value) ? Math.Clamp(value, 0f, 100f) : 1f;
            Native.SetTimeScale(s_scale);
        }
    }

    internal static void Reset()
    {
        s_scale = 1f;
        Native.SetTimeScale(1f);
        Unscaled = UnscaledTotal = FixedTotal = 0f;
        Frames = 0;
    }
}
