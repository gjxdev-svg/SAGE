using System.Numerics;
using Sage.Interop;

namespace Sage;

public static class Log
{
    public static void Info(string message)  => Native.Log(LogLevel.Info, message);
    public static void Warn(string message)  => Native.Log(LogLevel.Warn, message);
    public static void Error(string message) => Native.Log(LogLevel.Error, message);
}

/// <summary>Box2D body types (the numbers match the engine's RigidBody2D.type).</summary>
public enum BodyType { Static = 0, Kinematic = 1, Dynamic = 2 }

/// <summary>Handle to an engine entity. Cheap to copy; the entity may die, so check <see cref="IsValid"/>.</summary>
public readonly record struct Entity(ulong Id)
{
    public bool IsValid => Native.IsAlive(Id);

    public static Entity Find(string name) => new(Native.FindEntity(name));

    public void Destroy()
    {
        if (Id != 0) Native.Destroy(Id);
    }

    /// <summary>Local position. Entities driven by physics should use <see cref="Velocity"/> instead.</summary>
    public Vector3 Position
    {
        get => Native.TryGetPosition(Id, out var v) ? v : default;
        set => Native.SetPosition(Id, value);
    }

    /// <summary>Rotation about Z in radians.</summary>
    public float Rotation
    {
        get => Native.GetRotation(Id);
        set => Native.SetRotation(Id, value);
    }

    public Vector2 Velocity
    {
        get => Native.TryGetVelocity(Id, out var v) ? v : default;
        set => Native.SetVelocity(Id, value);
    }

    public bool IsGrounded => Native.IsGrounded(Id);

    /// <summary>Moves a physics body instantly (and clears nothing else). Use for respawns.</summary>
    public void Teleport(Vector2 position) => Native.Teleport(Id, position);

    public void SetSpriteSize(Vector2 size) => Native.SetSpriteSize(Id, size);
    public void SetSpriteFlipX(bool flip) => Native.SetSpriteFlipX(Id, flip);

    /// <summary>Adds a Box2D body. Add the collider after it.</summary>
    public void AddRigidBody(BodyType type, float gravityScale, bool fixedRotation, float damping) =>
        Native.AddRigidBody(Id, (int)type, gravityScale, fixedRotation, damping);

    public void AddBoxCollider(Vector2 size, Vector2 offset, float density, float friction, float restitution) =>
        Native.AddBoxCollider(Id, size, offset, density, friction, restitution);
}

/// <summary>Creating entities and reading physics events.</summary>
public static class World
{
    /// <summary>Creates an entity with a Transform and a Sprite from a cell of the placeholder atlas.</summary>
    public static Entity CreateSprite(string name, Vector2 position, Vector2 size, int cell, int layer) =>
        new(Native.CreateSprite(name, position, size, cell, layer));

    public static int BodyCount => Native.BodyCount();

    /// <summary>Fills <paramref name="pairs"/> with (entityA, entityB) ids of the last physics step's contacts. Returns the pair count.</summary>
    public static int GetContacts(Span<ulong> pairs) => Native.GetContacts(pairs);
}

/// <summary>The loaded level: its size in tiles and its spawn markers (P, o, ^, c, F ...).</summary>
public static class Level
{
    public static Vector2 Size => Native.LevelSize();
    public static int SpawnCount => Native.LevelSpawnCount();

    public static bool TryGetSpawn(int index, out char symbol, out Vector2 position) =>
        Native.TryGetLevelSpawn(index, out symbol, out position);
}

/// <summary>The 2D game camera.</summary>
public static class Camera
{
    public static void SetOrthoHeight(float height) => Native.SetCameraOrthoHeight(height);
    public static Vector2 HalfExtents => Native.CameraHalfExtents();
    public static Vector2 Position => Native.CameraPosition();

    /// <summary>Smoothly follows <paramref name="target"/>; <paramref name="snap"/> jumps there instead.</summary>
    public static void Follow(Vector2 target, float dt, float speed, bool snap = false) =>
        Native.CameraFollow(target, dt, speed, snap);
}

public static class Screen
{
    public static Vector2 Size { get { Native.GetScreen(out var size, out _); return size; } }
    public static float Density { get { Native.GetScreen(out _, out float d); return d; } }
}

/// <summary>Screen-space text. Only valid inside <see cref="ScriptBehaviour.OnRender"/>. Origin is the bottom-left corner, in pixels.</summary>
public static class Hud
{
    public static void DrawText(string text, Vector2 position, float size, Vector4 color, int layer) =>
        Native.DrawText(text, position, size, color, layer);

    public static Vector2 MeasureText(string text, float size) => Native.MeasureText(text, size);
}

/// <summary>Requests to the game layer that must not run in the middle of a script callback.</summary>
public static class Host
{
    public static void SetStats(int coins, int total, int deaths, float time) => Native.SetStats(coins, total, deaths, time);
    public static bool ConsumeCrateRain() => Native.ConsumeCrateRain();
    public static void RequestRestart() => Native.RequestRestart();
    public static void ToggleDebugDraw() => Native.ToggleDebugDraw();
}

/// <summary>Named input actions registered by the engine (InputManager).</summary>
public static class Input
{
    static readonly Dictionary<string, uint> s_ids = [];

    static uint IdOf(string name)
    {
        if (!s_ids.TryGetValue(name, out uint id)) s_ids[name] = id = Native.FindAction(name);
        return id;
    }

    public static float GetAxis(string action)    => Native.ActionValue(IdOf(action));
    public static bool IsDown(string action)      => Native.ActionDown(IdOf(action));
    public static bool WasPressed(string action)  => Native.ActionPressed(IdOf(action));
}

/// <summary>Base class of all game scripts. Attach by class name through the Script component.</summary>
public abstract class ScriptBehaviour
{
    /// <summary>Set by the engine before <see cref="OnStart"/>. A field (not a property) so that
    /// <c>Entity.Rotation += x</c> compiles.</summary>
    public Entity Entity;

    internal bool Faulted;

    public virtual void OnStart() { }
    public virtual void OnUpdate(float dt) { }       // once per frame: read "pressed" input here
    public virtual void OnFixedUpdate(float dt) { }  // fixed 60 Hz, right after the physics step
    public virtual void OnRender() { }               // HUD pass: Hud.DrawText works only here
    public virtual void OnDestroy() { }
}