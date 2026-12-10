using System.Numerics;
using Sage.Interop;

namespace Sage.UI;

/// <summary>Editing keys seen this frame by a focused widget.</summary>
public readonly record struct KeyPresses(bool Backspace, bool Delete, bool Enter, bool Escape, bool Left, bool Right, bool Home, bool End, bool Tab);

/// <summary>Colors and sizes shared by the built-in widgets. Change <see cref="Ui.Theme"/> to restyle every canvas.</summary>
public sealed class Theme
{
    public Vector4 Text = new(0.93f, 0.94f, 0.96f, 1f);
    public Vector4 TextDim = new(0.62f, 0.65f, 0.70f, 1f);
    public Vector4 Panel = new(0.11f, 0.12f, 0.15f, 0.92f);
    public Vector4 PanelAlt = new(0.16f, 0.17f, 0.21f, 0.95f);
    public Vector4 Border = new(0.30f, 0.32f, 0.38f, 1f);
    public Vector4 Button = new(0.22f, 0.24f, 0.30f, 1f);
    public Vector4 ButtonHover = new(0.29f, 0.32f, 0.40f, 1f);
    public Vector4 ButtonPressed = new(0.16f, 0.18f, 0.23f, 1f);
    public Vector4 Accent = new(0.25f, 0.52f, 0.96f, 1f);
    public Vector4 Good = new(0.30f, 0.75f, 0.42f, 1f);
    public Vector4 Warn = new(0.95f, 0.70f, 0.20f, 1f);
    public Vector4 Bad = new(0.90f, 0.30f, 0.30f, 1f);
    public float FontSize = 18f;
    public float Corner = 0f;
    public float Row = 30f;
}

/// <summary>Draws in UI units (top-left origin, y down) and handles scale, opacity and clipping.</summary>
public sealed class Painter
{
    internal float Scale = 1f;
    internal float ScreenH;
    internal int Layer = 100;
    public float Opacity = 1f;
    readonly Stack<Rect> _clips = new();
    Rect _clip = new(0, 0, 1e9f, 1e9f);
    public Theme Theme => Ui.Theme;

    /// <summary>Limits drawing to a rectangle until <see cref="PopClip"/>. Text and pictures that are not fully inside are skipped.</summary>
    public void PushClip(Rect r)
    {
        _clips.Push(_clip);
        float x = MathF.Max(_clip.X, r.X), y = MathF.Max(_clip.Y, r.Y);
        float right = MathF.Min(_clip.Right, r.Right), bottom = MathF.Min(_clip.Bottom, r.Bottom);
        _clip = new Rect(x, y, MathF.Max(0f, right - x), MathF.Max(0f, bottom - y));
    }
    public void PopClip() { if (_clips.Count > 0) _clip = _clips.Pop(); }
    internal void ResetClip() { _clips.Clear(); _clip = new Rect(0, 0, 1e9f, 1e9f); }

    Vector4 Fade(Vector4 c) => new(c.X, c.Y, c.Z, c.W * Opacity);

    bool Inside(Rect r) => r.X >= _clip.X - 0.01f && r.Y >= _clip.Y - 0.01f && r.Right <= _clip.Right + 0.01f && r.Bottom <= _clip.Bottom + 0.01f;

    /// <summary>Filled rectangle.</summary>
    public void Box(Rect r, Vector4 color)
    {
        float x = MathF.Max(r.X, _clip.X), y = MathF.Max(r.Y, _clip.Y);
        float right = MathF.Min(r.Right, _clip.Right), bottom = MathF.Min(r.Bottom, _clip.Bottom);
        if (right <= x || bottom <= y) return;
        Vector4 c = Fade(color);
        if (c.W <= 0f) return;
        Native.DrawBox(x * Scale, ScreenH - bottom * Scale, (right - x) * Scale, (bottom - y) * Scale, c, Layer);
    }

    /// <summary>Rectangle outline.</summary>
    public void Border(Rect r, Vector4 color, float thickness = 1f)
    {
        Box(new Rect(r.X, r.Y, r.W, thickness), color);
        Box(new Rect(r.X, r.Bottom - thickness, r.W, thickness), color);
        Box(new Rect(r.X, r.Y + thickness, thickness, r.H - thickness * 2f), color);
        Box(new Rect(r.Right - thickness, r.Y + thickness, thickness, r.H - thickness * 2f), color);
    }

    /// <summary>Text with its top-left corner at (x, y).</summary>
    public void Text(string text, float x, float y, float size, Vector4 color)
    {
        if (string.IsNullOrEmpty(text)) return;
        Vector2 m = Measure(text, size);
        if (!Inside(new Rect(x, y, m.X, m.Y))) return;
        Native.DrawText(text, new Vector2(x * Scale, ScreenH - y * Scale), size * Scale, Fade(color), Layer + 1);
    }

    /// <summary>Text size in UI units.</summary>
    public Vector2 Measure(string text, float size)
    {
        if (string.IsNullOrEmpty(text)) return new Vector2(0f, size);
        return Native.MeasureText(text, size * Scale) / Scale;
    }

    /// <summary>Text placed inside a rectangle.</summary>
    public void TextIn(Rect r, string text, float size, Vector4 color, Align h = Align.Center, Align v = Align.Center)
    {
        Vector2 m = Measure(text, size);
        float x = h == Align.Start ? r.X : h == Align.Center ? r.X + (r.W - m.X) * 0.5f : r.Right - m.X;
        float y = v == Align.Start ? r.Y : v == Align.Center ? r.Y + (r.H - m.Y) * 0.5f : r.Bottom - m.Y;
        Text(text, x, y, size, color);
    }

    /// <summary>An image from the project's assets by file name ("" draws the built-in sprite sheet cell).</summary>
    public bool Picture(string name, int cell, Rect r, Vector4 tint, bool flipX = false)
    {
        if (!Inside(r)) return false;
        Vector4 c = Fade(tint);
        return Native.DrawPicture(name, cell, new Vector2(r.X * Scale, ScreenH - r.Bottom * Scale), new Vector2(r.W * Scale, r.H * Scale), c, Layer, flipX);
    }
}
