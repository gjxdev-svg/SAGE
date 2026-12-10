using System.Numerics;
using Sage.Interop;

namespace Sage;

/// <summary>What a ray hit: the object, where, and the direction the surface faces.</summary>
public readonly record struct RaycastHit2D(bool hit, Entity entity, Vector2 point, Vector2 normal, float distance, float fraction)
{
    /// <summary>True if the ray hit something: if (Probe.Raycast(...)) ... works.</summary>
    public static implicit operator bool(RaycastHit2D h) => h.hit;
    /// <summary>The object that was hit (id 0 = level tiles).</summary>
    public Entity collider => entity;
}

/// <summary>Physics queries: ray casts and overlap tests against colliders.</summary>
public static class Probe
{
    const int MaxResults = 256;

    /// <summary>Casts a ray and returns the first solid thing it hits (sensors and the object in "ignore" are skipped).</summary>
    public static RaycastHit2D Raycast(Vector2 origin, Vector2 direction, float maxDistance = float.PositiveInfinity, Entity ignore = default)
    {
        float len = direction.Length();
        if (len < 1e-6f || maxDistance <= 0f) return default;
        if (!float.IsFinite(maxDistance)) maxDistance = 100000f;
        Vector2 dir = direction / len;
        if (!Native.Raycast(origin, dir, maxDistance, ignore.Id, out var point, out var normal, out float fraction, out ulong id)) return default;
        return new RaycastHit2D(true, new Entity(id), point, normal, fraction * maxDistance, fraction);
    }

    /// <summary>Every object whose collider overlaps the circle.</summary>
    public static Entity[] OverlapCircleAll(Vector2 center, float radius)
    {
        Span<ulong> ids = stackalloc ulong[MaxResults];
        int n = Native.OverlapCircle(center, radius, ids);
        return ToEntities(ids, n);
    }

    /// <summary>Every object whose collider overlaps the box (angle in radians).</summary>
    public static Entity[] OverlapBoxAll(Vector2 center, Vector2 size, float angle = 0f)
    {
        Span<ulong> ids = stackalloc ulong[MaxResults];
        int n = Native.OverlapBox(center, size, angle, ids);
        return ToEntities(ids, n);
    }

    /// <summary>True if anything overlaps the circle.</summary>
    public static bool CheckCircle(Vector2 center, float radius) => OverlapCircleAll(center, radius).Length > 0;

    /// <summary>True if anything overlaps the box.</summary>
    public static bool CheckBox(Vector2 center, Vector2 size, float angle = 0f) => OverlapBoxAll(center, size, angle).Length > 0;

    static Entity[] ToEntities(Span<ulong> ids, int n)
    {
        n = Math.Clamp(n, 0, ids.Length);
        var r = new Entity[n];
        for (int i = 0; i < n; i++) r[i] = new Entity(ids[i]);
        return r;
    }
}
