using System.Numerics;
using Sage.Interop;

namespace Sage;

// object.Function(): works on any object
public readonly partial record struct Entity
{
    /// <summary>Gives the object a physics body. Add a collider too. Types: Static, Kinematic, Dynamic.</summary>
    [Blueprint("Physics")] public Entity AddPhysics(BodyType type = BodyType.Dynamic, float gravity = 1f,
        bool fixedRotation = false, float damping = 0f)
    {
        Native.AddRigidBody(Id, (int)type, gravity, fixedRotation, damping);
        return this;
    }

    /// <summary>Gives the object a collision box. bounce goes from 0 (none) to 1.</summary>
    [Blueprint("Physics")] public Entity AddCollider(float width = 1f, float height = 1f, float offsetX = 0f,
        float offsetY = 0f, float density = 1f, float friction = 0.6f, float bounce = 0f)
    {
        Native.AddBoxCollider(Id, new Vector2(width, height), new Vector2(offsetX, offsetY), density, friction, bounce);
        return this;
    }

    /// <summary>Speed and direction of the object.</summary>
    [Blueprint("Physics")] public Vector2 Velocity() => Native.TryGetVelocity(Id, out var v) ? v : default;
    /// <summary>Sets the speed and direction of the object.</summary>
    [Blueprint("Physics")] public void SetVelocity(float x, float y) => Native.SetVelocity(Id, new Vector2(x, y));

    /// <summary>Adds to the velocity of the object: AddVelocity(y: 12) is a jump.</summary>
    [Blueprint("Physics")] public void AddVelocity(float x = 0f, float y = 0f)
    {
        if (Native.TryGetVelocity(Id, out var v)) Native.SetVelocity(Id, v + new Vector2(x, y));
    }

    /// <summary>True if the object is standing on something.</summary>
    [Blueprint("Physics")] public bool OnGround() => Native.IsGrounded(Id);

    /// <summary>Moves the object instantly and stops it. Use for respawns.</summary>
    [Blueprint("Physics")] public void Teleport(float x, float y) => Native.Teleport(Id, new Vector2(x, y));
}

// Function(): shortcut for ThisObject.Function()
public static partial class Api
{
    /// <summary>Gives this object a physics body. Add a collider too. Types: Static, Kinematic, Dynamic.</summary>
    [Blueprint("Physics")] public static void AddPhysics(BodyType type = BodyType.Dynamic, float gravity = 1f,
        bool fixedRotation = false, float damping = 0f) => ThisObject.AddPhysics(type, gravity, fixedRotation, damping);

    /// <summary>Gives this object a collision box. bounce goes from 0 (none) to 1.</summary>
    [Blueprint("Physics")] public static void AddCollider(float width = 1f, float height = 1f, float offsetX = 0f,
        float offsetY = 0f, float density = 1f, float friction = 0.6f, float bounce = 0f) =>
        ThisObject.AddCollider(width, height, offsetX, offsetY, density, friction, bounce);

    /// <summary>Makes this object a trigger zone: things pass through it and OnTriggerEnter2D / OnTriggerExit2D run. Give it AddPhysics(Static) too.</summary>
    [Blueprint("Physics")] public static void AddTriggerBox(float width = 1f, float height = 1f, float offsetX = 0f, float offsetY = 0f) =>
        ThisObject.AddTrigger(width, height, offsetX, offsetY);

    /// <summary>Speed and direction of this object.</summary>
    [Blueprint("Physics")] public static Vector2 Velocity() => ThisObject.Velocity();
    /// <summary>Sets the speed and direction of this object.</summary>
    [Blueprint("Physics")] public static void SetVelocity(float x, float y) => ThisObject.SetVelocity(x, y);
    /// <summary>Adds to the velocity of this object: AddVelocity(y: 12) is a jump.</summary>
    [Blueprint("Physics")] public static void AddVelocity(float x = 0f, float y = 0f) => ThisObject.AddVelocity(x, y);
    /// <summary>True if this object is standing on something.</summary>
    [Blueprint("Physics")] public static bool OnGround() => ThisObject.OnGround();
    /// <summary>Moves this object instantly and stops it. Use for respawns.</summary>
    [Blueprint("Physics")] public static void Teleport(float x, float y) => ThisObject.Teleport(x, y);
    /// <summary>Sets gravity for the whole world. With no inputs it is normal gravity.</summary>
    [Blueprint("Physics")] public static void SetGravity(float x = 0f, float y = -9.81f) => Native.SetGravity(x, y);

    /// <summary>Fills pairs with object ids that started touching in the last physics step and returns the pair count. Most scripts only need Hit(Entity other).</summary>
    public static int GetContacts(Span<ulong> pairs) => Native.GetContacts(pairs);

    /// <summary>Number of physics bodies in the world.</summary>
    [Blueprint("Physics")] public static int BodyCount() => Native.BodyCount();
}
