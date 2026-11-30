using System.Numerics;

namespace Sage;

public static partial class Api
{
    /// <summary>A random number from min up to (not including) max.</summary>
    [Blueprint("Math")] public static float RandomNumber(float min, float max) =>
        min + (max - min) * Random.Shared.NextSingle();

    /// <summary>Distance between two points.</summary>
    [Blueprint("Math")] public static float Distance(Vector2 a, Vector2 b) => Vector2.Distance(a, b);
}
