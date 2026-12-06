using System.Globalization;
using System.Text.Json;
using Sage.Interop;

namespace Sage;

// Put this file in Scripts/SageScriptCore/Api/Components.cs
//
// The gameplay components (SpriteAnimator, Mover, Follow, Lifetime, CircleCollider2D) from a script.
// Each call adds the component to the object if it is not there yet, then sets its values.

// object.Function(): works on any object
public readonly partial record struct Entity
{
    // ---- Animation --------------------------------------------------------------------------------------------

    /// <summary>Plays sprite sheet frames on the object. frames lists cells: "0,1,2,3", "4-7" or "0,2-4,1". Cells count left to right, then down, on the grid set by SetAnimationGrid (8 by 4 by default).</summary>
    [Blueprint("Animation")] public void PlayAnimation(string frames, float fps = 8f, bool loop = true) =>
        SetComponent("SpriteAnimator", ("frames", frames), ("fps", fps), ("loop", loop), ("playing", true), ("time", 0f));

    /// <summary>Pauses the animation on the frame it is showing.</summary>
    [Blueprint("Animation")] public void StopAnimation() => SetComponent("SpriteAnimator", ("playing", false));

    /// <summary>Tells the animation how the sprite sheet is cut up: columns by rows cells.</summary>
    [Blueprint("Animation")] public void SetAnimationGrid(int columns, int rows) =>
        SetComponent("SpriteAnimator", ("columns", columns), ("rows", rows));

    // ---- Movement ---------------------------------------------------------------------------------------------

    /// <summary>Moves the object by itself, without physics: units per second, and spin in degrees per second.</summary>
    [Blueprint("Movement")] public void MoveBy(float speedX, float speedY, float spin = 0f) =>
        SetComponent("Mover", ("velocity", new[] { speedX, speedY }), ("spin", spin));

    /// <summary>Spins the object by itself, in degrees per second. Negative turns the other way.</summary>
    [Blueprint("Movement")] public void Spin(float degreesPerSecond) => SetComponent("Mover", ("spin", degreesPerSecond));

    /// <summary>Stops the automatic movement and spin started by MoveBy or Spin.</summary>
    [Blueprint("Movement")] public void StopMoving() => Native.RemoveComponent(Id, "Mover");

    /// <summary>Makes the object follow the first object with this name, keeping the offset. speed is how fast it catches up; 0 sticks to it at once.</summary>
    [Blueprint("Movement")] public void Follow(string target, float offsetX = 0f, float offsetY = 0f, float speed = 5f) =>
        SetComponent("Follow", ("target", target), ("offset", new[] { offsetX, offsetY }), ("speed", speed));

    /// <summary>Stops following.</summary>
    [Blueprint("Movement")] public void StopFollowing() => Native.RemoveComponent(Id, "Follow");

    // ---- Objects ----------------------------------------------------------------------------------------------

    /// <summary>Removes the object after this many seconds.</summary>
    [Blueprint("Objects")] public void DestroyAfter(float seconds) => SetComponent("Lifetime", ("seconds", seconds));

    // ---- Physics ----------------------------------------------------------------------------------------------

    /// <summary>Gives the object a round collider. It needs a RigidBody2D to take part in physics.</summary>
    [Blueprint("Physics")] public void AddCircleCollider(float radius = 0.5f, float offsetX = 0f, float offsetY = 0f,
        float density = 1f, float friction = 0.6f, float restitution = 0f) =>
        SetComponent("CircleCollider2D", ("radius", radius), ("offset", new[] { offsetX, offsetY }),
            ("density", density), ("friction", friction), ("restitution", restitution));

    // Builds {"name": value, ...} and hands it to the engine. Numbers always use a dot, whatever the computer's language.
    void SetComponent(string component, params (string Name, object Value)[] values)
    {
        if (Id == 0) return;
        using var stream = new MemoryStream();
        using (var writer = new Utf8JsonWriter(stream))
        {
            writer.WriteStartObject();
            foreach (var (name, value) in values)
            {
                writer.WritePropertyName(name);
                switch (value)
                {
                    case string s: writer.WriteStringValue(s); break;
                    case bool b: writer.WriteBooleanValue(b); break;
                    case int i: writer.WriteNumberValue(i); break;
                    case float f: writer.WriteNumberValue(float.IsFinite(f) ? f : 0f); break;
                    case float[] array:
                        writer.WriteStartArray();
                        foreach (float f in array) writer.WriteNumberValue(float.IsFinite(f) ? f : 0f);
                        writer.WriteEndArray();
                        break;
                    default: writer.WriteStringValue(Convert.ToString(value, CultureInfo.InvariantCulture)); break;
                }
            }
            writer.WriteEndObject();
        }
        int result = Native.SetComponentJson(Id, component, System.Text.Encoding.UTF8.GetString(stream.ToArray()));
        if (result <= 0) Api.WarnOnce($"Could not set {component} (code {result}).");
    }
}

// Function(): shortcut for ThisObject.Function()
public static partial class Api
{
    /// <summary>Plays sprite sheet frames on this object. frames lists cells: "0,1,2,3", "4-7" or "0,2-4,1".</summary>
    [Blueprint("Animation")] public static void PlayAnimation(string frames, float fps = 8f, bool loop = true) => ThisObject.PlayAnimation(frames, fps, loop);
    /// <summary>Pauses this object's animation on the frame it is showing.</summary>
    [Blueprint("Animation")] public static void StopAnimation() => ThisObject.StopAnimation();
    /// <summary>Tells this object's animation how the sprite sheet is cut up: columns by rows cells.</summary>
    [Blueprint("Animation")] public static void SetAnimationGrid(int columns, int rows) => ThisObject.SetAnimationGrid(columns, rows);

    /// <summary>Moves this object by itself, without physics: units per second, and spin in degrees per second.</summary>
    [Blueprint("Movement")] public static void MoveBy(float speedX, float speedY, float spin = 0f) => ThisObject.MoveBy(speedX, speedY, spin);
    /// <summary>Spins this object by itself, in degrees per second.</summary>
    [Blueprint("Movement")] public static void Spin(float degreesPerSecond) => ThisObject.Spin(degreesPerSecond);
    /// <summary>Stops this object's automatic movement and spin.</summary>
    [Blueprint("Movement")] public static void StopMoving() => ThisObject.StopMoving();
    /// <summary>Makes this object follow the first object with this name, keeping the offset.</summary>
    [Blueprint("Movement")] public static void Follow(string target, float offsetX = 0f, float offsetY = 0f, float speed = 5f) => ThisObject.Follow(target, offsetX, offsetY, speed);
    /// <summary>Stops this object following.</summary>
    [Blueprint("Movement")] public static void StopFollowing() => ThisObject.StopFollowing();

    /// <summary>Removes this object after this many seconds.</summary>
    [Blueprint("Objects")] public static void DestroyAfter(float seconds) => ThisObject.DestroyAfter(seconds);

    /// <summary>Gives this object a round collider. It needs a RigidBody2D to take part in physics.</summary>
    [Blueprint("Physics")] public static void AddCircleCollider(float radius = 0.5f, float offsetX = 0f, float offsetY = 0f,
        float density = 1f, float friction = 0.6f, float restitution = 0f) =>
        ThisObject.AddCircleCollider(radius, offsetX, offsetY, density, friction, restitution);
}
