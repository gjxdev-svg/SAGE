using System.Numerics;

namespace Sage;

/// <summary>
/// A color with red, green, blue and alpha from 0 to 1. Use it with SetColor:
/// <code>SetColor(Color.red);   SetColor(new Color(1f, 0.5f, 0f, 0.5f));   SetColor(Color.Lerp(Color.white, Color.red, 0.5f));</code>
/// </summary>
public readonly record struct Color(float r, float g, float b, float a = 1f)
{
    public static Color white   => new(1f, 1f, 1f);
    public static Color black   => new(0f, 0f, 0f);
    public static Color red     => new(1f, 0f, 0f);
    public static Color green   => new(0f, 1f, 0f);
    public static Color blue    => new(0f, 0f, 1f);
    public static Color yellow  => new(1f, 0.92156863f, 0.015686275f);
    public static Color cyan    => new(0f, 1f, 1f);
    public static Color magenta => new(1f, 0f, 1f);
    public static Color gray    => new(0.5f, 0.5f, 0.5f);
    public static Color grey    => gray;
    public static Color orange  => new(1f, 0.5f, 0f);
    public static Color clear   => new(0f, 0f, 0f, 0f);

    /// <summary>Between two colors: t = 0 is a, t = 1 is b (t is kept between 0 and 1).</summary>
    public static Color Lerp(Color a, Color b, float t)
    {
        t = Maths.Clamp01(t);
        return new Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
    }

    /// <summary>Makes a color from hue, saturation and value (all 0 to 1).</summary>
    public static Color HSVToRGB(float h, float s, float v)
    {
        h = Maths.Repeat(h, 1f) * 6f;
        s = Maths.Clamp01(s);
        v = Maths.Clamp01(v);
        int i = (int)MathF.Floor(h);
        float f = h - i, p = v * (1f - s), q = v * (1f - s * f), t = v * (1f - s * (1f - f));
        return (i % 6) switch
        {
            0 => new Color(v, t, p),
            1 => new Color(q, v, p),
            2 => new Color(p, v, t),
            3 => new Color(p, q, v),
            4 => new Color(t, p, v),
            _ => new Color(v, p, q),
        };
    }

    /// <summary>This color with another alpha (transparency).</summary>
    public Color WithAlpha(float alpha) => this with { a = alpha };

    public static Color operator *(Color c, float k) => new(c.r * k, c.g * k, c.b * k, c.a * k);
    public static Color operator *(Color c, Color d) => new(c.r * d.r, c.g * d.g, c.b * d.b, c.a * d.a);
    public static Color operator +(Color c, Color d) => new(c.r + d.r, c.g + d.g, c.b + d.b, c.a + d.a);

    public static implicit operator Vector4(Color c) => new(c.r, c.g, c.b, c.a);
    public static implicit operator Color(Vector4 v) => new(v.X, v.Y, v.Z, v.W);
}
