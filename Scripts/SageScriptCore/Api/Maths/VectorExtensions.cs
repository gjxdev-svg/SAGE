using System.Numerics;

namespace Sage;

// Convenience members for System.Numerics.Vector2 / Vector3: lowercase component access, normalized, magnitude and common constants.
//
//   Vector2 dir = (target - Position()).normalized;
//   float d = (a - b).magnitude;
//   var p = Vector2.zero;  p.x += 1f;
//   Vector2 moved = Vector2.MoveTowards(from, to, 3f * Clock.DeltaTime);
//
// These are C# extension members. The underlying type stays System.Numerics.Vector2, so it works with every other API.
public static class Vector2Extensions
{
    // ================= Vector2 =================
    extension(Vector2)
    {
        public static Vector2 zero => Vector2.Zero;
        public static Vector2 one => Vector2.One;
        public static Vector2 up => new(0f, 1f);
        public static Vector2 down => new(0f, -1f);
        public static Vector2 left => new(-1f, 0f);
        public static Vector2 right => new(1f, 0f);

        /// <summary>Moves a towards b by at most maxDistanceDelta, never past b.</summary>
        public static Vector2 MoveTowards(Vector2 current, Vector2 target, float maxDistanceDelta)
        {
            Vector2 to = target - current;
            float d = to.Length();
            if (d <= maxDistanceDelta || d < 1e-6f) return target;
            return current + to / d * maxDistanceDelta;
        }

        /// <summary>The angle between two directions, in degrees (0 to 180).</summary>
        public static float Angle(Vector2 from, Vector2 to)
        {
            float denominator = MathF.Sqrt(from.LengthSquared() * to.LengthSquared());
            if (denominator < 1e-15f) return 0f;
            return MathF.Acos(Maths.Clamp(Vector2.Dot(from, to) / denominator, -1f, 1f)) * Maths.Rad2Deg;
        }

        /// <summary>The angle from one direction to another in degrees, positive counter-clockwise (-180 to 180).</summary>
        public static float SignedAngle(Vector2 from, Vector2 to)
        {
            float unsigned = Vector2.Angle(from, to);
            float sign = MathF.Sign(from.X * to.Y - from.Y * to.X);
            return unsigned * (sign == 0f ? 1f : sign);
        }

        /// <summary>The vector, but no longer than maxLength.</summary>
        public static Vector2 ClampMagnitude(Vector2 v, float maxLength)
        {
            float sqr = v.LengthSquared();
            if (sqr > maxLength * maxLength && sqr > 0f) return v / MathF.Sqrt(sqr) * maxLength;
            return v;
        }

        /// <summary>A direction from an angle in degrees: 0 is right, 90 is up.</summary>
        public static Vector2 FromAngle(float degrees)
        {
            float r = degrees * Maths.Deg2Rad;
            return new Vector2(MathF.Cos(r), MathF.Sin(r));
        }

        public static Vector2 LerpUnclamped(Vector2 a, Vector2 b, float t) => a + (b - a) * t;
        public static Vector2 Scale(Vector2 a, Vector2 b) => a * b;

        /// <summary>Like Maths.SmoothDamp, for positions. Keep velocity in a field.</summary>
        public static Vector2 SmoothDamp(Vector2 current, Vector2 target, ref Vector2 velocity, float smoothTime, float maxSpeed = float.PositiveInfinity)
        {
            float vx = velocity.X, vy = velocity.Y;
            float x = Maths.SmoothDamp(current.X, target.X, ref vx, smoothTime, maxSpeed);
            float y = Maths.SmoothDamp(current.Y, target.Y, ref vy, smoothTime, maxSpeed);
            velocity = new Vector2(vx, vy);
            return new Vector2(x, y);
        }
    }

    extension(Vector2 v)
    {
        public float magnitude => v.Length();
        public float sqrMagnitude => v.LengthSquared();
        /// <summary>The same direction with length 1 (zero stays zero).</summary>
        public Vector2 normalized { get { float l = v.Length(); return l > 1e-6f ? v / l : Vector2.Zero; } }
        /// <summary>This vector turned 90 degrees counter-clockwise.</summary>
        public Vector2 perpendicular => new(-v.Y, v.X);
        /// <summary>This vector turned by an angle in degrees (counter-clockwise).</summary>
        public Vector2 Rotated(float degrees)
        {
            float r = degrees * Maths.Deg2Rad, c = MathF.Cos(r), s = MathF.Sin(r);
            return new Vector2(v.X * c - v.Y * s, v.X * s + v.Y * c);
        }
        /// <summary>The angle of this vector in degrees: 0 is right, 90 is up.</summary>
        public float AngleDegrees() => MathF.Atan2(v.Y, v.X) * Maths.Rad2Deg;
    }

    // Lower-case x and y, settable: p.x += 1f. (ref receiver: changes the variable itself.)
    extension(ref Vector2 v)
    {
        public float x { get => v.X; set => v.X = value; }
        public float y { get => v.Y; set => v.Y = value; }
    }

}

// The Vector3 counterpart of the members above.
public static class Vector3Extensions
{
    // ================= Vector3 =================
    extension(Vector3)
    {
        public static Vector3 zero => Vector3.Zero;
        public static Vector3 one => Vector3.One;
        public static Vector3 up => new(0f, 1f, 0f);
        public static Vector3 down => new(0f, -1f, 0f);
        public static Vector3 left => new(-1f, 0f, 0f);
        public static Vector3 right => new(1f, 0f, 0f);
        public static Vector3 forward => new(0f, 0f, 1f);
        public static Vector3 back => new(0f, 0f, -1f);

        public static Vector3 MoveTowards(Vector3 current, Vector3 target, float maxDistanceDelta)
        {
            Vector3 to = target - current;
            float d = to.Length();
            if (d <= maxDistanceDelta || d < 1e-6f) return target;
            return current + to / d * maxDistanceDelta;
        }

        public static float Angle(Vector3 from, Vector3 to)
        {
            float denominator = MathF.Sqrt(from.LengthSquared() * to.LengthSquared());
            if (denominator < 1e-15f) return 0f;
            return MathF.Acos(Maths.Clamp(Vector3.Dot(from, to) / denominator, -1f, 1f)) * Maths.Rad2Deg;
        }

        public static Vector3 ClampMagnitude(Vector3 v, float maxLength)
        {
            float sqr = v.LengthSquared();
            if (sqr > maxLength * maxLength && sqr > 0f) return v / MathF.Sqrt(sqr) * maxLength;
            return v;
        }

        public static Vector3 LerpUnclamped(Vector3 a, Vector3 b, float t) => a + (b - a) * t;
        public static Vector3 Scale(Vector3 a, Vector3 b) => a * b;
    }

    extension(Vector3 v)
    {
        public float magnitude => v.Length();
        public float sqrMagnitude => v.LengthSquared();
        public Vector3 normalized { get { float l = v.Length(); return l > 1e-6f ? v / l : Vector3.Zero; } }
    }

    extension(ref Vector3 v)
    {
        public float x { get => v.X; set => v.X = value; }
        public float y { get => v.Y; set => v.Y = value; }
        public float z { get => v.Z; set => v.Z = value; }
    }

    // Vector2 <-> Vector3 conversions: z is dropped going down and set to 0 going up.
    extension(Vector3 v)
    {
        public Vector2 XY => new(v.X, v.Y);
    }

    extension(Vector2 v)
    {
        public Vector3 ToVector3(float z = 0f) => new(v.X, v.Y, z);
    }
}
