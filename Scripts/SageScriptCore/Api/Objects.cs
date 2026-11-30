using System.Numerics;
using Sage.Interop;

namespace Sage;

// object.Function(): works on any object
public readonly partial record struct Entity
{
    /// <summary>False once the object has been destroyed.</summary>
    public bool Exists => Native.IsAlive(Id);

    /// <summary>True if the object has this name: other.Is("Spike").</summary>
    [Blueprint("Objects")] public bool Is(string name) => Native.HasName(Id, name);

    /// <summary>Removes the object.</summary>
    [Blueprint("Objects")] public void Destroy()
    {
        if (Id != 0) Native.Destroy(Id);
    }

    /// <summary>Attaches a script class to the object. The script starts on the next frame.</summary>
    [Blueprint("Objects")] public Entity AddScript(string className)
    {
        Native.AddScript(Id, className);
        return this;
    }
}

// Function(): shortcut for ThisObject.Function()
public static partial class Api
{
    /// <summary>The object this script is attached to.</summary>
    public static Entity ThisObject => Current;

    /// <summary>The first object with this name. Check Exists on the result.</summary>
    [Blueprint("Objects")] public static Entity Find(string name) => new(Native.FindEntity(name));

    /// <summary>Creates a sprite object. Only the name is required. cell picks the picture from the texture atlas; higher layers draw on top.</summary>
    [Blueprint("Objects")] public static Entity Spawn(string name, float x = 0f, float y = 0f,
        float width = 1f, float height = 1f, int cell = 0, int layer = 0) =>
        new(Native.CreateSprite(name, new Vector2(x, y), new Vector2(width, height), cell, layer));

    /// <summary>Removes this object.</summary>
    [Blueprint("Objects")] public static void Destroy() => ThisObject.Destroy();
    /// <summary>Attaches a script class to this object. The script starts on the next frame.</summary>
    [Blueprint("Objects")] public static void AddScript(string className) => ThisObject.AddScript(className);
}
