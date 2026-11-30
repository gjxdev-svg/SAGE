namespace Sage;

/// <summary>Handle to an engine object. Cheap to copy; the object may die, so check Exists.
/// Its functions are spread over Objects.cs, Movement.cs, Physics.cs and Sprites.cs.</summary>
public readonly partial record struct Entity(ulong Id);

/// <summary>Physics body types (the numbers match the engine's RigidBody2D.type).</summary>
public enum BodyType
{
    /// <summary>Never moves: floors, walls, spikes.</summary>
    Static = 0,
    /// <summary>Moves only by its velocity; gravity and hits do not push it. Moving platforms.</summary>
    Kinematic = 1,
    /// <summary>Falls and gets pushed: players, crates.</summary>
    Dynamic = 2
}

/// <summary>Marks a function that should get a Blueprint block, under the given menu category.</summary>
[AttributeUsage(AttributeTargets.Method)]
public sealed class BlueprintAttribute(string category) : Attribute
{
    public string Category { get; } = category;
}
