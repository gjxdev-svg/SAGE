using System.Numerics;
using Sage.Interop;

namespace Sage;

public static partial class Api
{
    /// <summary>Sets how many world units are visible from the bottom of the screen to the top. Smaller = zoomed in.</summary>
    [Blueprint("Camera")] public static void SetCameraHeight(float height) => Native.SetCameraOrthoHeight(height);

    /// <summary>The point the camera is looking at.</summary>
    [Blueprint("Camera")] public static Vector2 CameraPosition() => Native.CameraPosition();
    /// <summary>Half the width and height of the visible area, in world units.</summary>
    [Blueprint("Camera")] public static Vector2 CameraHalfSize() => Native.CameraHalfExtents();

    /// <summary>Jumps the camera to a point.</summary>
    [Blueprint("Camera")] public static void SetCamera(float x, float y) =>
        Native.CameraFollow(new Vector2(x, y), 0f, 0f, true);

    /// <summary>Smoothly moves the camera toward a point. Call it every frame. Higher speed = follows tighter.</summary>
    [Blueprint("Camera")] public static void FollowCamera(float x, float y, float speed = 8f) =>
        Native.CameraFollow(new Vector2(x, y), FrameTime, speed, false);
}
