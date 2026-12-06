using System.Text.Json;

namespace Sage;

/// <summary>
/// Base class for data assets (like Unity's ScriptableObject): a class that only holds data, saved as a
/// <c>.asset</c> file in the project's Assets folder. Make one in the Project panel (right-click > Create > Data Asset),
/// edit its fields in the Inspector, and use it from scripts with <see cref="Assets.Load{T}(string)"/> or as a script field.
/// <code>
/// public sealed class EnemyStats : DataAsset { public float Health = 10; public string Title = "Goblin"; }
/// public sealed class Enemy : Script { public EnemyStats? Stats; void Start() => Print(Stats?.Health); }
/// </code>
/// Supported field types are the same as for script fields: float, double, int, bool, string, Vector2, Vector3 and
/// references to other data assets.
/// </summary>
public abstract class DataAsset
{
    /// <summary>Where this asset was loaded from, relative to Assets/ (for example "Enemies/Goblin.asset").</summary>
    public string AssetPath { get; internal set; } = "";
}

/// <summary>Loads data assets (<c>.asset</c> files). Each file is loaded once and shared; editing the file reloads it on the next Load.</summary>
public static class Assets
{
    /// <summary>Loads Assets/<paramref name="path"/> as a <typeparamref name="T"/>; write it like "Enemies/Goblin" (the .asset is optional). Returns null (and logs why) if it is missing or another type.</summary>
    public static T? Load<T>(string path) where T : DataAsset => Interop.AssetStore.Load(typeof(T), path) as T;

    /// <summary>Reads a text file from the Assets folder (for example a level map: Assets.ReadText("Maps/world1.txt")). Returns null (and logs why) if it is missing. Read it again to pick up edits.</summary>
    public static string? ReadText(string path) => Interop.AssetStore.ReadText(path);
}
