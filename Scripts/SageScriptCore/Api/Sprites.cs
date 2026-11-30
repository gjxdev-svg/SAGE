using System.Numerics;
using Sage.Interop;

namespace Sage;

// object.Function(): works on any object
public readonly partial record struct Entity
{
    /// <summary>Sets the sprite width and height of the object.</summary>
    [Blueprint("Sprites")] public void SetSize(float width = 1f, float height = 1f) =>
        Native.SetSpriteSize(Id, new Vector2(width, height));

    /// <summary>Mirrors the sprite of the object horizontally.</summary>
    [Blueprint("Sprites")] public void Flip(bool flipped = true) => Native.SetSpriteFlipX(Id, flipped);

    /// <summary>Tints the object. Each value goes from 0 to 1; inputs you leave out are 1.</summary>
    [Blueprint("Sprites")] public void SetColor(float r = 1f, float g = 1f, float b = 1f, float a = 1f) =>
        Native.SetSpriteColor(Id, new Vector4(r, g, b, a));

    /// <summary>Sets the draw layer of the object. Higher draws on top.</summary>
    [Blueprint("Sprites")] public void SetLayer(int layer) => Native.SetSpriteLayer(Id, layer);
}

// Function(): shortcut for ThisObject.Function()
public static partial class Api
{
    /// <summary>Sets the sprite width and height of this object.</summary>
    [Blueprint("Sprites")] public static void SetSize(float width = 1f, float height = 1f) => ThisObject.SetSize(width, height);
    /// <summary>Mirrors the sprite of this object horizontally.</summary>
    [Blueprint("Sprites")] public static void Flip(bool flipped = true) => ThisObject.Flip(flipped);
    /// <summary>Tints this object. Each value goes from 0 to 1; inputs you leave out are 1.</summary>
    [Blueprint("Sprites")] public static void SetColor(float r = 1f, float g = 1f, float b = 1f, float a = 1f) =>
        ThisObject.SetColor(r, g, b, a);
    /// <summary>Sets the draw layer of this object. Higher draws on top.</summary>
    [Blueprint("Sprites")] public static void SetLayer(int layer) => ThisObject.SetLayer(layer);
}
