using Sage;

/// <summary>Test script: spins its entity. Attach with a Script component whose className is "Spinner".</summary>
public sealed class Spinner : ScriptBehaviour
{
    // C# 14 `field` keyword: custom setter without declaring a backing field.
    public float Speed { get; set => field = float.Max(0f, value); } = 2f;

    public override void OnStart() => Log.Info($"Spinner started on entity {Entity.Id}");

    public override void OnUpdate(float dt) => Entity.Rotation += Speed * dt;
}