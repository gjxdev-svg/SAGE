
namespace Sage;

public static partial class Api
{
    /// <summary>Seconds covered by this Update or FixedUpdate. Multiply speeds by it.</summary>
    [Blueprint("Time")] public static float DeltaTime() => FrameTime;

    /// <summary>Seconds of gameplay since the scripts were loaded.</summary>
    [Blueprint("Time")] public static float GameTime() => ElapsedTime;
}
