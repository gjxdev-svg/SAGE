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

    /// <summary>Turns a component of the object on or off: Sprite, RigidBody2D, BoxCollider2D, CircleCollider2D, SpriteAnimator, Mover, Follow, Lifetime, AudioSource or Script. A component that is off stays on the object but does nothing (a sprite is not drawn, a body or collider is not simulated, a script does not run).</summary>
    [Blueprint("Components")] public void SetEnabled(string component, bool enabled = true)
    {
        int index = ComponentIndex(component);
        if (index < 0) { Api.WarnOnce($"SetEnabled: '{component}' cannot be switched. Use Sprite, RigidBody2D, BoxCollider2D, CircleCollider2D, SpriteAnimator, Mover, Follow, Lifetime, AudioSource or Script."); return; }
        Native.SetComponentEnabled(Id, index, enabled);
    }

    /// <summary>True if the object's component is on (Sprite, RigidBody2D, BoxCollider2D, CircleCollider2D, SpriteAnimator, Mover, Follow, Lifetime, AudioSource or Script).</summary>
    [Blueprint("Components")] public bool IsEnabled(string component)
    {
        int index = ComponentIndex(component);
        if (index < 0) { Api.WarnOnce($"IsEnabled: '{component}' cannot be switched. Use Sprite, RigidBody2D, BoxCollider2D, CircleCollider2D, SpriteAnimator, Mover, Follow, Lifetime, AudioSource or Script."); return false; }
        return Native.IsComponentEnabled(Id, index);
    }

    /// <summary>Turns the whole object on or off. An inactive object and its children are not drawn, have no physics and run no scripts. Turn it back on from another object's script.</summary>
    [Blueprint("Components")] public void SetActive(bool active = true) => Native.SetComponentEnabled(Id, 4, active);

    /// <summary>True if the object is on (and so are its parents).</summary>
    [Blueprint("Components")] public bool IsActive() => Native.IsComponentEnabled(Id, 4);

    static int ComponentIndex(string name) => name?.Trim().ToLowerInvariant() switch
    {
        "sprite" => 0,
        "rigidbody2d" or "rigidbody" => 1,
        "boxcollider2d" or "collider" or "boxcollider" => 2,
        "script" => 3,
        "spriteanimator" or "animator" => 5,
        "mover" => 6,
        "follow" => 7,
        "lifetime" => 8,
        "circlecollider2d" or "circlecollider" => 9,
        _ => -1,
    };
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

    /// <summary>Turns a component of this object on or off: Sprite, RigidBody2D, BoxCollider2D, CircleCollider2D, SpriteAnimator, Mover, Follow, Lifetime, AudioSource or Script. A component that is off stays on the object but does nothing.</summary>
    [Blueprint("Components")] public static void SetEnabled(string component, bool enabled = true) => ThisObject.SetEnabled(component, enabled);
    /// <summary>True if this object's component is on (Sprite, RigidBody2D, BoxCollider2D, CircleCollider2D, SpriteAnimator, Mover, Follow, Lifetime, AudioSource or Script).</summary>
    [Blueprint("Components")] public static bool IsEnabled(string component) => ThisObject.IsEnabled(component);
    /// <summary>Turns this whole object on or off. An inactive object is not drawn, has no physics and runs no scripts, so switch it back on from another object.</summary>
    [Blueprint("Components")] public static void SetActive(bool active = true) => ThisObject.SetActive(active);
    /// <summary>True if this object is on.</summary>
    [Blueprint("Components")] public static bool IsActive() => ThisObject.IsActive();
}
