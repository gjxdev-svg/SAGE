using System.Numerics;
using System.Reflection;
using Sage.Interop;

namespace Sage;

/// <summary>Helpers on any object: other.GetScript&lt;Enemy&gt;(), other.DistanceTo(Self), other.AddImpulse(0, 5) ...</summary>
public static class EntityExtensions
{
    /// <summary>The script of the given class on this object, or null.</summary>
    public static T? GetScript<T>(this Entity e) where T : Script => ScriptRuntime.ScriptOf(e.Id) as T;

    /// <summary>True and the script if the object has a script of this class.</summary>
    public static bool TryGetScript<T>(this Entity e, out T script) where T : Script
    {
        script = (ScriptRuntime.ScriptOf(e.Id) as T)!;
        return script is not null;
    }

    /// <summary>True if the object has a script of this class.</summary>
    public static bool HasScript<T>(this Entity e) where T : Script => ScriptRuntime.ScriptOf(e.Id) is T;

    /// <summary>Calls the method with this name (no inputs, or one input) on the object's script, if it has one. Does nothing otherwise.</summary>
    public static bool SendMessage(this Entity e, string methodName, object? value = null)
    {
        Script? s = ScriptRuntime.ScriptOf(e.Id);
        if (s is null) return false;
        const BindingFlags f = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
        // The method runs as the receiver: Position(), Destroy() and the other shortcuts must act on its object, not on the sender's.
        Entity sender = Api.Current;
        Api.Current = e;
        try
        {
            for (Type? t = s.GetType(); t is not null && t != typeof(Script); t = t.BaseType)
                foreach (MethodInfo m in t.GetMethods(f | BindingFlags.DeclaredOnly))
                {
                    if (m.Name != methodName) continue;
                    var ps = m.GetParameters();
                    try
                    {
                        if (ps.Length == 0) m.Invoke(s, null);
                        else if (ps.Length == 1 && (value is null ? !ps[0].ParameterType.IsValueType : ps[0].ParameterType.IsInstanceOfType(value))) m.Invoke(s, [value]);
                        else continue;
                        return true;
                    }
                    catch (TargetInvocationException ex) { Api.PrintError($"SendMessage {methodName}: {ex.InnerException?.Message}"); return true; }
                }
        }
        finally { Api.Current = sender; }
        return false;
    }

    /// <summary>Same as Is(name): true if the object has this name.</summary>
    public static bool CompareTag(this Entity e, string tag) => e.Is(tag);

    /// <summary>Distance from this object to another.</summary>
    public static float DistanceTo(this Entity e, Entity other) => Vector2.Distance(e.Position(), other.Position());

    /// <summary>Unit vector pointing from this object to another (zero if they are in the same place).</summary>
    public static Vector2 DirectionTo(this Entity e, Entity other)
    {
        Vector2 d = other.Position() - e.Position();
        return d.LengthSquared() < 1e-12f ? Vector2.Zero : Vector2.Normalize(d);
    }

    /// <summary>Turns the object so that its up side faces the point (rotation in radians).</summary>
    public static void LookAt(this Entity e, Vector2 target)
    {
        Vector2 d = target - e.Position();
        if (d.LengthSquared() > 1e-12f) e.SetRotation(MathF.Atan2(d.Y, d.X) - MathF.PI / 2f);
    }

    /// <summary>Moves the object toward a point by at most maxDelta, without overshooting.</summary>
    public static void MoveTowards(this Entity e, Vector2 target, float maxDelta)
    {
        Vector2 p = Vector2.MoveTowards(e.Position(), target, maxDelta);
        e.SetPosition(p.X, p.Y);
    }

    /// <summary>Pushes the object continuously: call it every FixedUpdate.</summary>
    public static void AddForce(this Entity e, Vector2 force) => Native.ApplyForce(e.Id, force, false);

    /// <summary>Gives the object an instant push: the velocity changes by impulse / mass.</summary>
    public static void AddImpulse(this Entity e, Vector2 impulse) => Native.ApplyForce(e.Id, impulse, true);

    /// <summary>
    /// Gives the object a trigger box: things pass through it, and its script gets OnTriggerEnter2D / OnTriggerStay2D / OnTriggerExit2D.
    /// The object needs a physics body too (AddPhysics(BodyType.Static) is enough).
    /// </summary>
    public static void AddTrigger(this Entity e, float width = 1f, float height = 1f, float offsetX = 0f, float offsetY = 0f) =>
        Native.SetComponentJson(e.Id, "BoxCollider2D", System.FormattableString.Invariant(
            $"{{\"size\":[{width},{height}],\"offset\":[{offsetX},{offsetY}],\"isTrigger\":true}}"));

    /// <summary>Mass of the object's body (0 without a body).</summary>
    public static float Mass(this Entity e) => Native.TryGetMass(e.Id, out float m) ? m : 0f;

    /// <summary>Spin of the object in radians per second.</summary>
    public static float AngularVelocity(this Entity e) => Native.TryGetAngularVelocity(e.Id, out float w) ? w : 0f;

    /// <summary>Sets the spin of the object in radians per second.</summary>
    public static void SetAngularVelocity(this Entity e, float radiansPerSecond) => Native.SetAngularVelocity(e.Id, radiansPerSecond);

    /// <summary>Makes a copy of the object with all its components (and its children). The copy appears at the same place or at "at".</summary>
    public static Entity Clone(this Entity e, Vector2? at = null) => new(Native.CloneEntity(e.Id, at));

    /// <summary>Sets the sprite color with a Color value: SetColor(Color.red).</summary>
    public static void SetColor(this Entity e, Color c) => e.SetColor(c.r, c.g, c.b, c.a);
}

public static partial class Api
{
    /// <summary>The script of the given class on any object (the first one found), or null.</summary>
    public static T? FindScript<T>() where T : Script
    {
        var list = new List<Script>();
        ScriptRuntime.CollectScripts(typeof(T), list);
        return list.Count > 0 ? (T)list[0] : null;
    }

    /// <summary>Every script of the given class.</summary>
    public static T[] FindScripts<T>() where T : Script
    {
        var list = new List<Script>();
        ScriptRuntime.CollectScripts(typeof(T), list);
        return list.Cast<T>().ToArray();
    }

    /// <summary>Every object with this name.</summary>
    public static Entity[] FindAll(string name)
    {
        Span<ulong> ids = stackalloc ulong[512];
        int n = Math.Clamp(Native.FindAll(name, ids), 0, ids.Length);
        var r = new Entity[n];
        for (int i = 0; i < n; i++) r[i] = new Entity(ids[i]);
        return r;
    }

    /// <summary>Copies an object with its components, children and script.</summary>
    public static Entity Instantiate(Entity original, Vector2? at = null) => original.Clone(at);

    /// <summary>
    /// Makes a copy of a prefab (a .prefab file saved with "Save as Prefab" in the Hierarchy): Instantiate("Enemy", new Vector2(5, 2)).
    /// Give the name with or without a folder ("Enemies/Orc" or "Orc"). Returns an object with id 0 if there is no such prefab.
    /// </summary>
    public static Entity Instantiate(string prefabName, Vector2? at = null)
    {
        var e = new Entity(Native.InstantiatePrefab(prefabName, at));
        if (e.Id == 0) PrintWarning($"Instantiate: no prefab named '{prefabName}' in the Assets folder.");
        return e;
    }

    /// <summary>Removes an object, after an optional delay in seconds.</summary>
    public static void Destroy(Entity e, float delay = 0f)
    {
        if (delay <= 0f) e.Destroy(); else e.DestroyAfter(delay);
    }

    /// Switches the sprite animator to a named clip (set "clips" on the SpriteAnimator, e.g. "idle=0-3@8, run=4-9@12, jump=10@1!").
    /// Playing the clip that is already running does nothing, so it is safe to call every frame.
    public static void Play(this Entity e, string clip)
    {
        Native.SetComponentJson(e.Id, "SpriteAnimator", System.FormattableString.Invariant($"{{\"clip\":\"{clip}\",\"playing\":true}}"));
    }
}
