using System.Numerics;

namespace Sage;

public static partial class Api
{
    /// <summary>A random number from min up to (not including) max.</summary>
    [Blueprint("Math")] public static float RandomNumber(float min, float max) =>
        min + (max - min) * Random.Shared.NextSingle();

    /// <summary>Distance between two points.</summary>
    [Blueprint("Math")] public static float Distance(Vector2 a, Vector2 b) => Vector2.Distance(a, b);

    /// <summary>Keeps a number between min and max.</summary>
    /// <param name="value">The number to limit.</param>
    /// <param name="min">The lowest result.</param>
    /// <param name="max">The highest result.</param>
    [Blueprint("Math")] public static float Clamp(float value, float min, float max) => Maths.Clamp(value, min, max);

    /// <summary>Keeps a number between 0 and 1.</summary>
    [Blueprint("Math")] public static float Clamp01(float value) => Maths.Clamp01(value);

    /// <summary>Goes from a to b: t = 0 gives a, t = 1 gives b, in between is a mix. t is kept between 0 and 1.</summary>
    [Blueprint("Math")] public static float Lerp(float a, float b, float t) => Maths.Lerp(a, b, t);

    /// <summary>Where value lies between a and b, as 0 to 1 (the opposite of Lerp).</summary>
    [Blueprint("Math")] public static float InverseLerp(float a, float b, float value) => Maths.InverseLerp(a, b, value);

    /// <summary>Moves a number from one range to another: Remap(5, 0, 10, 0, 100) is 50.</summary>
    [Blueprint("Math")] public static float Remap(float value, float fromMin, float fromMax, float toMin, float toMax) =>
        Maths.Lerp(toMin, toMax, Maths.InverseLerp(fromMin, fromMax, value));

    /// <summary>Steps from current toward target by at most maxDelta, and never past it.</summary>
    [Blueprint("Math")] public static float MoveTowards(float current, float target, float maxDelta) => Maths.MoveTowards(current, target, maxDelta);

    /// <summary>A smooth start and end between a and b (t from 0 to 1).</summary>
    [Blueprint("Math")] public static float SmoothStep(float a, float b, float t) => Maths.SmoothStep(a, b, t);

    /// <summary>-1, 0 or 1 depending on whether the number is negative, zero or positive.</summary>
    [Blueprint("Math")] public static float Sign(float value) => value > 0f ? 1f : value < 0f ? -1f : 0f;

    /// <summary>The number without its minus sign.</summary>
    [Blueprint("Math")] public static float Abs(float value) => MathF.Abs(value);

    /// <summary>The smaller of two numbers.</summary>
    [Blueprint("Math")] public static float Min(float a, float b) => MathF.Min(a, b);

    /// <summary>The larger of two numbers.</summary>
    [Blueprint("Math")] public static float Max(float a, float b) => MathF.Max(a, b);

    /// <summary>Wraps a number around: Repeat(370, 360) is 10.</summary>
    [Blueprint("Math")] public static float Repeat(float value, float length) => Maths.Repeat(value, length);

    /// <summary>Goes up and down between 0 and length as value grows.</summary>
    [Blueprint("Math")] public static float PingPong(float value, float length) => Maths.PingPong(value, length);

    /// <summary>A random whole number from min up to (not including) max.</summary>
    [Blueprint("Math")] public static int RandomInt(int min, int max) => max <= min ? min : System.Random.Shared.Next(min, max);

    /// <summary>True with this chance (0 = never, 1 = always): RandomChance(0.25) is true one time in four.</summary>
    [Blueprint("Math")] public static bool RandomChance(float chance) => System.Random.Shared.NextSingle() < chance;

    /// <summary>A random direction as a vector of length 1.</summary>
    [Blueprint("Math")] public static Vector2 RandomDirection()
    {
        float a = System.Random.Shared.NextSingle() * MathF.Tau;
        return new Vector2(MathF.Cos(a), MathF.Sin(a));
    }
}
