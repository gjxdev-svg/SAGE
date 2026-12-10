namespace Sage;

/// <summary>
/// Single-precision math helpers for gameplay code: clamping, interpolation, angles and easing.
/// <code>
/// float t = Maths.Clamp01(timer / 2f);
/// x = Maths.MoveTowards(x, targetX, 5f * Clock.DeltaTime);
/// </code>
/// </summary>
public static class Maths
{
    public const float PI = MathF.PI;
    public const float Infinity = float.PositiveInfinity;
    public const float NegativeInfinity = float.NegativeInfinity;
    public const float Deg2Rad = MathF.PI / 180f;
    public const float Rad2Deg = 180f / MathF.PI;
    public static readonly float Epsilon = 1.175494351e-38f;

    // ---- basics ---------------------------------------------------------------------------------------------------
    public static float Abs(float v) => MathF.Abs(v);
    public static int Abs(int v) => Math.Abs(v);
    public static float Min(float a, float b) => a < b ? a : b;
    public static int Min(int a, int b) => a < b ? a : b;
    public static float Min(params float[] values) { float m = values.Length > 0 ? values[0] : 0f; for (int i = 1; i < values.Length; i++) m = Min(m, values[i]); return m; }
    public static float Max(float a, float b) => a > b ? a : b;
    public static int Max(int a, int b) => a > b ? a : b;
    public static float Max(params float[] values) { float m = values.Length > 0 ? values[0] : 0f; for (int i = 1; i < values.Length; i++) m = Max(m, values[i]); return m; }
    public static float Sign(float v) => v >= 0f ? 1f : -1f;   // Sign(0) is 1, so the result is never zero

    public static float Clamp(float v, float min, float max) => v < min ? min : v > max ? max : v;
    public static int Clamp(int v, int min, int max) => v < min ? min : v > max ? max : v;
    public static float Clamp01(float v) => v < 0f ? 0f : v > 1f ? 1f : v;

    // ---- powers, roots, trigonometry ------------------------------------------------------------------------------
    public static float Sqrt(float v) => MathF.Sqrt(v);
    public static float Pow(float v, float p) => MathF.Pow(v, p);
    public static float Exp(float v) => MathF.Exp(v);
    public static float Log(float v) => MathF.Log(v);
    public static float Log(float v, float newBase) => MathF.Log(v) / MathF.Log(newBase);
    public static float Log10(float v) => MathF.Log10(v);
    public static float Sin(float rad) => MathF.Sin(rad);
    public static float Cos(float rad) => MathF.Cos(rad);
    public static float Tan(float rad) => MathF.Tan(rad);
    public static float Asin(float v) => MathF.Asin(v);
    public static float Acos(float v) => MathF.Acos(v);
    public static float Atan(float v) => MathF.Atan(v);
    public static float Atan2(float y, float x) => MathF.Atan2(y, x);

    // ---- rounding -------------------------------------------------------------------------------------------------
    public static float Floor(float v) => MathF.Floor(v);
    public static float Ceil(float v) => MathF.Ceiling(v);
    public static float Round(float v) => MathF.Round(v, MidpointRounding.ToEven);   // halves round to the nearest even number
    public static int FloorToInt(float v) => (int)MathF.Floor(v);
    public static int CeilToInt(float v) => (int)MathF.Ceiling(v);
    public static int RoundToInt(float v) => (int)MathF.Round(v, MidpointRounding.ToEven);

    // ---- interpolation --------------------------------------------------------------------------------------------
    /// <summary>a + (b - a) * t, with t kept between 0 and 1.</summary>
    public static float Lerp(float a, float b, float t) => a + (b - a) * Clamp01(t);
    public static float LerpUnclamped(float a, float b, float t) => a + (b - a) * t;
    /// <summary>Where value is between a and b, as 0 to 1. 0 when a and b are equal.</summary>
    public static float InverseLerp(float a, float b, float value) => a != b ? Clamp01((value - a) / (b - a)) : 0f;

    /// <summary>Lerp for angles in degrees: takes the short way round (350 to 10 goes through 0).</summary>
    public static float LerpAngle(float a, float b, float t)
    {
        float delta = Repeat(b - a, 360f);
        if (delta > 180f) delta -= 360f;
        return a + delta * Clamp01(t);
    }

    /// <summary>The shortest signed difference between two angles in degrees (-180 to 180).</summary>
    public static float DeltaAngle(float current, float target)
    {
        float delta = Repeat(target - current, 360f);
        if (delta > 180f) delta -= 360f;
        return delta;
    }

    /// <summary>Moves current towards target by at most maxDelta, never past it.</summary>
    public static float MoveTowards(float current, float target, float maxDelta) =>
        MathF.Abs(target - current) <= maxDelta ? target : current + MathF.Sign(target - current) * maxDelta;

    public static float MoveTowardsAngle(float current, float target, float maxDelta)
    {
        float delta = DeltaAngle(current, target);
        if (-maxDelta < delta && delta < maxDelta) return target;
        return MoveTowards(current, current + delta, maxDelta);
    }

    /// <summary>0 to 1 with soft start and end (3t² - 2t³).</summary>
    public static float SmoothStep(float from, float to, float t)
    {
        t = Clamp01(t);
        t = -2f * t * t * t + 3f * t * t;
        return to * t + from * (1f - t);
    }

    /// <summary>Wraps t into 0 up to (not including) length. Works for negative t.</summary>
    public static float Repeat(float t, float length) => Clamp(t - MathF.Floor(t / length) * length, 0f, length);

    /// <summary>Bounces t back and forth between 0 and length.</summary>
    public static float PingPong(float t, float length)
    {
        t = Repeat(t, length * 2f);
        return length - MathF.Abs(t - length);
    }

    /// <summary>
    /// Eases current towards target like a spring that does not overshoot. Keep velocity in a field and pass it each call.
    /// <code>x = Maths.SmoothDamp(x, targetX, ref vx, 0.3f);</code>
    /// </summary>
    public static float SmoothDamp(float current, float target, ref float currentVelocity, float smoothTime,
        float maxSpeed = float.PositiveInfinity, float? deltaTime = null)
    {
        float dt = deltaTime ?? Clock.DeltaTime;
        smoothTime = MathF.Max(0.0001f, smoothTime);
        float omega = 2f / smoothTime;
        float x = omega * dt;
        float exp = 1f / (1f + x + 0.48f * x * x + 0.235f * x * x * x);
        float change = current - target;
        float originalTo = target;

        float maxChange = maxSpeed * smoothTime;
        change = Clamp(change, -maxChange, maxChange);
        target = current - change;

        float temp = (currentVelocity + omega * change) * dt;
        currentVelocity = (currentVelocity - omega * temp) * exp;
        float output = target + (change + temp) * exp;

        // Do not overshoot.
        if (originalTo - current > 0f == output > originalTo)
        {
            output = originalTo;
            currentVelocity = (output - originalTo) / dt;
        }
        return output;
    }

    // ---- comparison, powers of two --------------------------------------------------------------------------------
    /// <summary>True if the two numbers are the same apart from float rounding noise.</summary>
    public static bool Approximately(float a, float b) =>
        MathF.Abs(b - a) < MathF.Max(0.000001f * MathF.Max(MathF.Abs(a), MathF.Abs(b)), Epsilon * 8f);

    public static bool IsPowerOfTwo(int v) => v > 0 && (v & (v - 1)) == 0;
    public static int NextPowerOfTwo(int v)
    {
        if (v <= 1) return 1;
        v--; v |= v >> 1; v |= v >> 2; v |= v >> 4; v |= v >> 8; v |= v >> 16;
        return v + 1;
    }
}
