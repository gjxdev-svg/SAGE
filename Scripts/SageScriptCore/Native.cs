using System.Numerics;
using System.Runtime.InteropServices;
using System.Text;

namespace Sage.Interop;

// Field order must match NativeApi / ManagedApi in Editor/Scripting/ScriptEngine.cpp exactly.
[StructLayout(LayoutKind.Sequential)]
internal unsafe struct NativeApi
{
    public delegate* unmanaged<int, byte*, void> Log;
    public delegate* unmanaged<ulong, int> IsAlive;
    public delegate* unmanaged<byte*, ulong> FindEntityByName;
    public delegate* unmanaged<ulong, void> DestroyEntity;
    public delegate* unmanaged<ulong, float*, int> GetPosition;
    public delegate* unmanaged<ulong, float, float, float, int> SetPosition;
    public delegate* unmanaged<ulong, float*, int> GetRotationZ;
    public delegate* unmanaged<ulong, float, int> SetRotationZ;
    public delegate* unmanaged<byte*, uint> FindAction;
    public delegate* unmanaged<uint, float> GetActionValue;
    public delegate* unmanaged<uint, int> IsActionDown;
    public delegate* unmanaged<uint, int> IsActionPressed;
    public delegate* unmanaged<ulong, float*, int> GetVelocity;
    public delegate* unmanaged<ulong, float, float, int> SetVelocity;
    public delegate* unmanaged<ulong, int> IsGrounded;
    // ---- 2D game API ----
    public delegate* unmanaged<byte*, float, float, float, float, int, int, ulong> CreateSprite;
    public delegate* unmanaged<ulong, float, float, int> SetSpriteSize;
    public delegate* unmanaged<ulong, int, int> SetSpriteFlipX;
    public delegate* unmanaged<ulong, int, float, int, float, int> AddRigidBody;
    public delegate* unmanaged<ulong, float, float, float, float, float, float, float, int> AddBoxCollider;
    public delegate* unmanaged<ulong, float, float, int> Teleport;
    public delegate* unmanaged<ulong*, int, int> GetContacts;
    public delegate* unmanaged<int> GetBodyCount;
    public delegate* unmanaged<int> GetLevelSpawnCount;
    public delegate* unmanaged<int, int*, float*, int> GetLevelSpawn;
    public delegate* unmanaged<float*, void> GetLevelSize;
    public delegate* unmanaged<float, void> SetCameraOrthoHeight;
    public delegate* unmanaged<float*, void> GetCameraHalfExtents;
    public delegate* unmanaged<float*, void> GetCameraPosition;
    public delegate* unmanaged<float, float, float, float, int, void> CameraFollow;
    public delegate* unmanaged<float*, void> GetScreen;
    public delegate* unmanaged<byte*, float, float, float, float, float, float, float, int, void> DrawString;
    public delegate* unmanaged<byte*, float, float*, void> MeasureText;
    public delegate* unmanaged<int, int, int, float, void> SetStats;
    public delegate* unmanaged<int> ConsumeCrateRain;
    public delegate* unmanaged<void> RequestRestart;
    public delegate* unmanaged<void> ToggleDebugDraw;
    // ---- added with the flat script API ----
    public delegate* unmanaged<uint, int> IsActionReleased;
    public delegate* unmanaged<byte*, int, int> GetKeyState;
    public delegate* unmanaged<int, int, int> GetMouseState;
    public delegate* unmanaged<int, float, float, int, void> Rumble;
    public delegate* unmanaged<ulong, float, float, float, float, int> SetSpriteColor;
    public delegate* unmanaged<ulong, int, int> SetSpriteLayer;
    public delegate* unmanaged<float, float, void> SetGravity;
    public delegate* unmanaged<ulong, byte*, int> HasName;
    public delegate* unmanaged<ulong, byte*, int> AddScript;
    public delegate* unmanaged<void> ResetControls;
    public delegate* unmanaged<byte*, void> ClearControl;
    public delegate* unmanaged<byte*, int, byte*, int> BindInput;
    // ---- added with the Console job ----
    public delegate* unmanaged<int, byte*, byte*, byte*, int, void> LogAt;   // level, category, message, file, line
    // ---- added with component on / off ----
    public delegate* unmanaged<ulong, int, int> IsComponentEnabled;          // 1 on, 0 off, -1 no such object / component
    public delegate* unmanaged<ulong, int, int, int> SetComponentEnabled;    // 1 done, -1 no such object / component
    // ---- added with the gameplay components ----
    public delegate* unmanaged<ulong, byte*, byte*, int> SetComponentJson;   // adds the component if missing and sets the fields in the json; 1 done, <= 0 failed
    public delegate* unmanaged<ulong, byte*, int> RemoveComponent;           // 1 removed, 0 was not there, < 0 failed
    // ---- added with data assets ----
    public delegate* unmanaged<byte*, int, int> GetAssetRoot;                // UTF-8 path of the project's Assets folder into the buffer; its length, or -1
}

[StructLayout(LayoutKind.Sequential)]
internal unsafe struct ManagedApi
{
    public delegate* unmanaged<byte*, int> LoadGameAssembly;
    public delegate* unmanaged<void> UnloadGameAssembly;
    public delegate* unmanaged<ulong, byte*, byte*, int> CreateScript;   // entity, class name, saved fields (JSON)
    public delegate* unmanaged<ulong, void> DestroyScript;
    public delegate* unmanaged<float, void> Update;
    public delegate* unmanaged<float, void> FixedUpdate;
    public delegate* unmanaged<void> Render;
    public delegate* unmanaged<byte*, byte*, int, int> DescribeScript;   // class name, out buffer, capacity
    public delegate* unmanaged<byte*, int, int> ListDataTypes;           // out buffer, capacity
}

internal enum LogLevel { Info = 0, Warn = 1, Error = 2 }

// Safe wrappers around the native function table. Everything pointer-related lives here,
// so the public script API stays free of `unsafe`.
internal static unsafe class Native
{
    public static NativeApi Api;

    static byte[] Utf8Z(string s) => [.. Encoding.UTF8.GetBytes(s), 0];

    public static void Log(LogLevel level, string message)
    {
        fixed (byte* p = Utf8Z(message)) Api.Log((int)level, p);
    }

    /// <summary>A message with its own Console source (category, may be null) and the script line that wrote it (file may be null).</summary>
    public static void LogAt(LogLevel level, string? category, string message, string? file, int line)
    {
        fixed (byte* c = Utf8Z(category ?? ""))
        fixed (byte* m = Utf8Z(message))
        fixed (byte* f = Utf8Z(file ?? ""))
            Api.LogAt((int)level, c, m, f, line);
    }

    public static bool IsAlive(ulong id) => id != 0 && Api.IsAlive(id) != 0;
    public static void Destroy(ulong id) => Api.DestroyEntity(id);

    public static ulong FindEntity(string name)
    {
        fixed (byte* p = Utf8Z(name)) return Api.FindEntityByName(p);
    }

    public static bool TryGetPosition(ulong id, out Vector3 value)
    {
        float* p = stackalloc float[3];
        bool ok = Api.GetPosition(id, p) != 0;
        value = ok ? new Vector3(p[0], p[1], p[2]) : default;
        return ok;
    }

    public static void SetPosition(ulong id, Vector3 v) => Api.SetPosition(id, v.X, v.Y, v.Z);

    public static float GetRotation(ulong id)
    {
        float r = 0;
        Api.GetRotationZ(id, &r);
        return r;
    }

    public static void SetRotation(ulong id, float radians) => Api.SetRotationZ(id, radians);

    public static bool TryGetVelocity(ulong id, out Vector2 value)
    {
        float* p = stackalloc float[2];
        bool ok = Api.GetVelocity(id, p) != 0;
        value = ok ? new Vector2(p[0], p[1]) : default;
        return ok;
    }

    public static void SetVelocity(ulong id, Vector2 v) => Api.SetVelocity(id, v.X, v.Y);
    public static bool IsGrounded(ulong id) => Api.IsGrounded(id) != 0;

    public static uint FindAction(string name)
    {
        fixed (byte* p = Utf8Z(name)) return Api.FindAction(p);
    }

    public static float ActionValue(uint action) => Api.GetActionValue(action);
    public static bool ActionDown(uint action) => Api.IsActionDown(action) != 0;
    public static bool ActionPressed(uint action) => Api.IsActionPressed(action) != 0;

    public static bool ActionReleased(uint action) => Api.IsActionReleased(action) != 0;
    public static bool MouseState(int button, int state) => Api.GetMouseState(button, state) != 0;

    public static bool HasName(ulong id, string name)
    {
        fixed (byte* p = Utf8Z(name)) return Api.HasName(id, p) != 0;
    }

    public static void AddScript(ulong id, string className)
    {
        fixed (byte* p = Utf8Z(className)) Api.AddScript(id, p);
    }
    public static void Rumble(int pad, float low, float high, int ms) => Api.Rumble(pad, low, high, ms);
    public static void SetSpriteColor(ulong id, Vector4 c) => Api.SetSpriteColor(id, c.X, c.Y, c.Z, c.W);
    public static void SetSpriteLayer(ulong id, int layer) => Api.SetSpriteLayer(id, layer);

    // component: 0 Sprite, 1 RigidBody2D, 2 BoxCollider2D, 3 Script (the same numbers as ComponentToggle in the engine).
    public static bool IsComponentEnabled(ulong id, int component) => Api.IsComponentEnabled(id, component) != 0;
    public static int SetComponentJson(ulong id, string component, string json)
    {
        fixed (byte* c = Utf8Z(component))
        fixed (byte* j = Utf8Z(json))
            return Api.SetComponentJson(id, c, j);
    }

    /// <summary>The project's Assets folder on disk.</summary>
    public static string GetAssetRoot()
    {
        byte* buffer = stackalloc byte[2048];
        int n = Api.GetAssetRoot(buffer, 2048);
        return n < 0 ? "" : System.Text.Encoding.UTF8.GetString(buffer, n);
    }

    public static int RemoveComponent(ulong id, string component)
    {
        fixed (byte* c = Utf8Z(component)) return Api.RemoveComponent(id, c);
    }

    public static bool SetComponentEnabled(ulong id, int component, bool enabled) => Api.SetComponentEnabled(id, component, enabled ? 1 : 0) > 0;
    public static void SetGravity(float x, float y) => Api.SetGravity(x, y);

    // state: 0 held, 1 pressed, 2 released. Returns 1 yes, 0 no, -1 no key has that name.
    public static int KeyState(string name, int state)
    {
        fixed (byte* p = Utf8Z(name)) return Api.GetKeyState(p, state);
    }

    public static void ResetControls() => Api.ResetControls();

    public static void ClearControl(string control)
    {
        fixed (byte* p = Utf8Z(control)) Api.ClearControl(p);
    }

    public static bool BindInput(string control, int type, string input)
    {
        fixed (byte* c = Utf8Z(control))
        fixed (byte* i = Utf8Z(input))
            return Api.BindInput(c, type, i) != 0;
    }

    // ---- entities / physics ----
    public static ulong CreateSprite(string name, Vector2 position, Vector2 size, int cell, int layer)
    {
        fixed (byte* p = Utf8Z(name))
            return Api.CreateSprite(p, position.X, position.Y, size.X, size.Y, cell, layer);
    }

    public static void SetSpriteSize(ulong id, Vector2 size) => Api.SetSpriteSize(id, size.X, size.Y);
    public static void SetSpriteFlipX(ulong id, bool flip) => Api.SetSpriteFlipX(id, flip ? 1 : 0);

    public static void AddRigidBody(ulong id, int type, float gravityScale, bool fixedRotation, float damping) =>
        Api.AddRigidBody(id, type, gravityScale, fixedRotation ? 1 : 0, damping);

    public static void AddBoxCollider(ulong id, Vector2 size, Vector2 offset, float density, float friction, float restitution) =>
        Api.AddBoxCollider(id, size.X, size.Y, offset.X, offset.Y, density, friction, restitution);

    public static void Teleport(ulong id, Vector2 position) => Api.Teleport(id, position.X, position.Y);

    public static int GetContacts(Span<ulong> pairs)
    {
        fixed (ulong* p = pairs) return Api.GetContacts(p, pairs.Length / 2);
    }

    public static int BodyCount() => Api.GetBodyCount();

    // ---- level ----
    public static int LevelSpawnCount() => Api.GetLevelSpawnCount();

    public static bool TryGetLevelSpawn(int index, out char symbol, out Vector2 position)
    {
        int sym = 0;
        float* p = stackalloc float[2];
        bool ok = Api.GetLevelSpawn(index, &sym, p) != 0;
        symbol = ok ? (char)sym : '\0';
        position = ok ? new Vector2(p[0], p[1]) : default;
        return ok;
    }

    public static Vector2 LevelSize()
    {
        float* p = stackalloc float[2];
        Api.GetLevelSize(p);
        return new Vector2(p[0], p[1]);
    }

    // ---- camera ----
    public static void SetCameraOrthoHeight(float height) => Api.SetCameraOrthoHeight(height);

    public static Vector2 CameraHalfExtents()
    {
        float* p = stackalloc float[2];
        Api.GetCameraHalfExtents(p);
        return new Vector2(p[0], p[1]);
    }

    public static Vector2 CameraPosition()
    {
        float* p = stackalloc float[2];
        Api.GetCameraPosition(p);
        return new Vector2(p[0], p[1]);
    }

    public static void CameraFollow(Vector2 target, float dt, float speed, bool snap) =>
        Api.CameraFollow(target.X, target.Y, dt, speed, snap ? 1 : 0);

    // ---- screen / text / host ----
    public static void GetScreen(out Vector2 size, out float density)
    {
        float* p = stackalloc float[3];
        Api.GetScreen(p);
        size = new Vector2(p[0], p[1]);
        density = p[2];
    }

    public static void DrawText(string text, Vector2 position, float size, Vector4 color, int layer)
    {
        fixed (byte* p = Utf8Z(text))
            Api.DrawString(p, position.X, position.Y, size, color.X, color.Y, color.Z, color.W, layer);
    }

    public static Vector2 MeasureText(string text, float size)
    {
        float* r = stackalloc float[2];
        fixed (byte* p = Utf8Z(text)) Api.MeasureText(p, size, r);
        return new Vector2(r[0], r[1]);
    }

    public static void SetStats(int coins, int total, int deaths, float time) => Api.SetStats(coins, total, deaths, time);
    public static bool ConsumeCrateRain() => Api.ConsumeCrateRain() != 0;
    public static void RequestRestart() => Api.RequestRestart();
    public static void ToggleDebugDraw() => Api.ToggleDebugDraw();
}