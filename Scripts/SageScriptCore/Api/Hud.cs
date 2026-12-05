using System.Numerics;
using Sage.Interop;

namespace Sage;

public static partial class Api
{
    /// <summary>Width and height of the game area, in pixels.</summary>
    [Blueprint("Screen")] public static Vector2 ScreenSize()
    {
        Native.GetScreen(out var size, out _);
        return size;
    }

    /// <summary>Pixel density of the screen (2 on high-density displays such as Retina).</summary>
    [Blueprint("Screen")] public static float ScreenDensity()
    {
        Native.GetScreen(out _, out float density);
        return density;
    }

    /// <summary>Draws text on screen; (0, 0) is the bottom-left corner. Works only inside Draw(); anywhere else the Console warns once and nothing is drawn.</summary>
    [Blueprint("Screen")] public static void DrawText(string text, float x, float y, float size = 24f,
        Vector4? color = null, int layer = 10)
    {
        if (!InDraw)
        {
            WarnOnce("DrawText only works inside Draw(). Move this call out of Update() and into void Draw().");
            return;
        }
        Native.DrawText(text, new Vector2(x, y), size, color ?? Vector4.One, layer);
    }

    /// <summary>Width and height the text would take on screen.</summary>
    [Blueprint("Screen")] public static Vector2 MeasureText(string text, float size = 24f) => Native.MeasureText(text, size);
}
