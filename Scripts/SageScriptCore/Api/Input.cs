using Sage.Interop;

namespace Sage;

public static partial class Api
{
    /// <summary>
    /// <para>True while the input is down.</para>
    /// <para>Takes an action name ("Jump"), a key ("Space", "A", "Left", "Shift", "Ctrl", "Esc") or a mouse button ("LeftClick", "RightClick", "MiddleClick").</para>
    /// </summary>
    [Blueprint("Input")] public static bool Held(string name)     => Check(name, 0);
    /// <summary>
    /// <para>True only on the frame the input goes down. Check it in Update().</para>
    /// <para>Takes an action name ("Jump"), a key ("Space", "A", "Left", "Shift", "Ctrl", "Esc") or a mouse button ("LeftClick", "RightClick", "MiddleClick").</para>
    /// </summary>
    [Blueprint("Input")] public static bool Pressed(string name)  => Check(name, 1);
    /// <summary>
    /// <para>True only on the frame the input comes up. Check it in Update().</para>
    /// <para>Takes an action name ("Jump"), a key ("Space", "A", "Left", "Shift", "Ctrl", "Esc") or a mouse button ("LeftClick", "RightClick", "MiddleClick").</para>
    /// </summary>
    [Blueprint("Input")] public static bool Released(string name) => Check(name, 2);

    /// <summary>A value from -1 to 1 for an Axis action such as "Move". Does not take key names.</summary>
    [Blueprint("Input")] public static float Axis(string action)
    {
        uint id = ActionId(action);
        if (id == InvalidAction) WarnOnce($"Unknown input action '{action}'");
        return Native.ActionValue(id);
    }

    /// <summary>
    /// <para>Replaces an action's inputs while the game runs: Bind(Actions.Jump, "F", "Pad:North").</para>
    /// <para>Combos use +: "Shift+W". Axis inputs start with - or +. 2D and 3D inputs name a direction: "Up:W".</para>
    /// <para>The normal place to set inputs is the Input Actions window (or controls.input).</para>
    /// </summary>
    [Blueprint("Input")] public static void Bind(string action, params string[] inputs)
    {
        Native.ClearControl(action);
        s_actions.Remove(action);
        int type = s_actionTypes.GetValueOrDefault(action);
        foreach (string input in inputs)
            if (!Native.BindInput(action, type, input)) WarnOnce($"Action '{action}': can't use input '{input}'");
    }

    /// <summary>Used by the generated Actions class.</summary>
    [System.ComponentModel.EditorBrowsable(System.ComponentModel.EditorBrowsableState.Never)]
    public static void Declare(string action, int type, params string[] inputs)
    {
        s_actionTypes[action] = type;
        Bind(action, inputs);
    }

    // One direction ("/x", "/y", "/z") of a 2D or 3D action.
    internal static float Component(string action, string axis)
    {
        if (ActionId(action) == InvalidAction) WarnOnce($"Unknown input action '{action}'");
        return Native.ActionValue(ActionId(action + axis));
    }

    /// <summary>Shakes a gamepad. Strength goes from 0 to 1, time is in seconds (at most 10).</summary>
    [Blueprint("Input")] public static void Rumble(float strength = 0.5f, float seconds = 0.2f, int gamepad = 0)
    {
        float s = Math.Clamp(strength, 0f, 1f);
        Native.Rumble(gamepad, s, s, (int)(Math.Clamp(seconds, 0f, 10f) * 1000f));
    }

    static readonly Dictionary<string, uint> s_actions = [];
    internal static readonly Dictionary<string, int> s_actionTypes = [];
    const uint InvalidAction = uint.MaxValue;

    // Short spellings for the names the engine's input library uses.
    static readonly Dictionary<string, string[]> s_keyAliases = new(StringComparer.OrdinalIgnoreCase)
    {
        ["Shift"]  = ["Left Shift", "Right Shift"],
        ["Ctrl"]   = ["Left Ctrl", "Right Ctrl"],
        ["Alt"]    = ["Left Alt", "Right Alt"],
        ["LShift"] = ["Left Shift"], ["RShift"] = ["Right Shift"],
        ["LCtrl"]  = ["Left Ctrl"],  ["RCtrl"]  = ["Right Ctrl"],
        ["Enter"]  = ["Return"],
        ["Esc"]    = ["Escape"],
        ["Comma"]  = [","],
        ["Minus"]  = ["-"],
        ["LAlt"]   = ["Left Alt"],   ["RAlt"]   = ["Right Alt"],
    };

    static uint ActionId(string name)
    {
        if (s_actions.TryGetValue(name, out uint id)) return id;
        id = Native.FindAction(name);
        if (id != InvalidAction) s_actions[name] = id;   // not cached while unknown: the editor may add it any time
        return id;
    }

    static bool Check(string name, int state)
    {
        uint action = ActionId(name);
        if (action != InvalidAction)
            return state switch { 0 => Native.ActionDown(action), 1 => Native.ActionPressed(action), _ => Native.ActionReleased(action) };

        int button = name.ToLowerInvariant() switch { "leftclick" => 1, "middleclick" => 2, "rightclick" => 3, _ => 0 };
        if (button != 0) return Native.MouseState(button, state);

        if (!s_keyAliases.TryGetValue(name, out string[]? keys)) return Key(name, state);
        bool any = false;
        foreach (string key in keys) any |= Key(key, state);
        return any;
    }

    static bool Key(string name, int state)
    {
        int result = Native.KeyState(name, state);
        if (result < 0) WarnOnce($"Unknown input '{name}'");
        return result > 0;
    }
}
