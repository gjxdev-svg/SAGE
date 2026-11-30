using System.Numerics;
using Sage.Interop;

namespace Sage;

// object.Function(): works on any object
public readonly partial record struct Entity
{
    /// <summary>Where the object is.</summary>
    [Blueprint("Movement")] public Vector2 Position() =>
        Native.TryGetPosition(Id, out var p) ? new Vector2(p.X, p.Y) : default;

    /// <summary>Places the object at a point. For physics objects use Teleport.</summary>
    [Blueprint("Movement")] public void SetPosition(float x, float y)
    {
        if (Native.TryGetPosition(Id, out var p)) Native.SetPosition(Id, new Vector3(x, y, p.Z));
    }

    /// <summary>Shifts the object by an amount: Move(y: 2). For physics objects use velocity.</summary>
    [Blueprint("Movement")] public void Move(float x = 0f, float y = 0f)
    {
        if (Native.TryGetPosition(Id, out var p)) Native.SetPosition(Id, p + new Vector3(x, y, 0f));
    }

    /// <summary>Rotation of the object, in radians.</summary>
    [Blueprint("Movement")] public float Rotation() => Native.GetRotation(Id);
    /// <summary>Sets the rotation of the object, in radians.</summary>
    [Blueprint("Movement")] public void SetRotation(float radians) => Native.SetRotation(Id, radians);
    /// <summary>Turns the object by an angle in radians.</summary>
    [Blueprint("Movement")] public void Rotate(float radians) => SetRotation(Rotation() + radians);
}

// Function(): shortcut for ThisObject.Function()
public static partial class Api
{
    /// <summary>Where this object is.</summary>
    [Blueprint("Movement")] public static Vector2 Position() => ThisObject.Position();
    /// <summary>Places this object at a point. For physics objects use Teleport.</summary>
    [Blueprint("Movement")] public static void SetPosition(float x, float y) => ThisObject.SetPosition(x, y);
    /// <summary>Shifts this object by an amount: Move(y: 2). For physics objects use velocity.</summary>
    [Blueprint("Movement")] public static void Move(float x = 0f, float y = 0f) => ThisObject.Move(x, y);
    /// <summary>Rotation of this object, in radians.</summary>
    [Blueprint("Movement")] public static float Rotation() => ThisObject.Rotation();
    /// <summary>Sets the rotation of this object, in radians.</summary>
    [Blueprint("Movement")] public static void SetRotation(float radians) => ThisObject.SetRotation(radians);
    /// <summary>Turns this object by an angle in radians.</summary>
    [Blueprint("Movement")] public static void Rotate(float radians) => ThisObject.Rotate(radians);
}
