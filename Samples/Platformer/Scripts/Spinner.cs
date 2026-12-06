/// <summary>Test script: spins its object. Attach with a Script component whose className is "Spinner".</summary>
public sealed class Spinner : Script
{
    
    // C# 14 `field` keyword: custom setter without declaring a backing field.
    public float Speed { get; set => field = float.Max(0f, value); } = 2f;

    void Start() => Print("Spinner started on object", ThisObject.Id);

    void Update() => ThisObject.Rotate(Speed * DeltaTime());
}