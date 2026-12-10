using System.Numerics;

namespace Sage;

// The types behind Actions.<Name>. The Actions class itself is generated from controls.input.

/// <summary>An action that is either up or down, such as Actions.Jump. It can be used directly in an if.</summary>
public readonly struct ButtonAction(string name)
{
    /// <summary>The action's name.</summary>
    public string Name => name;
    /// <summary>True while any of its inputs is down.</summary>
    public bool Held => Api.Held(name);
    /// <summary>True only on the frame it goes down. Check it in Update().</summary>
    public bool Pressed => Api.Pressed(name);
    /// <summary>True only on the frame it comes up. Check it in Update().</summary>
    public bool Released => Api.Released(name);

    public static implicit operator bool(ButtonAction action) => action.Held;
    public static implicit operator string(ButtonAction action) => action.Name;
    public override string ToString() => name;
}

/// <summary>An action with a value from -1 to 1, such as Actions.Move.</summary>
public readonly struct AxisAction(string name)
{
    /// <summary>The action's name.</summary>
    public string Name => name;
    /// <summary>From -1 to 1. 0 when nothing is touched.</summary>
    public float Value => Api.Axis(name);
    /// <summary>True while it is pushed either way.</summary>
    public bool Held => Api.Held(name);
    /// <summary>True only on the frame it starts being pushed.</summary>
    public bool Pressed => Api.Pressed(name);
    /// <summary>True only on the frame it is let go.</summary>
    public bool Released => Api.Released(name);

    public static implicit operator float(AxisAction action) => action.Value;
    public static implicit operator string(AxisAction action) => action.Name;
    public override string ToString() => name;
}

/// <summary>A 2D direction: x is right, y is up.</summary>
public readonly struct Vector2Action(string name)
{
    /// <summary>The action's name.</summary>
    public string Name => name;
    /// <summary>Each part goes from -1 to 1. x is right, y is up. Diagonals are not shortened to length 1.</summary>
    public Vector2 Value => new(Api.Component(name, "/x"), Api.Component(name, "/y"));
    /// <summary>True while any direction is pushed.</summary>
    public bool Held => Api.Held(name);
    /// <summary>True only on the frame it starts being pushed.</summary>
    public bool Pressed => Api.Pressed(name);
    /// <summary>True only on the frame everything is let go.</summary>
    public bool Released => Api.Released(name);

    public static implicit operator Vector2(Vector2Action action) => action.Value;
    public static implicit operator string(Vector2Action action) => action.Name;
    public override string ToString() => name;
}

/// <summary>A 3D direction: x is right, y is up, z is forward.</summary>
public readonly struct Vector3Action(string name)
{
    /// <summary>The action's name.</summary>
    public string Name => name;
    /// <summary>Each part goes from -1 to 1. x is right, y is up, z is forward.</summary>
    public Vector3 Value => new(Api.Component(name, "/x"), Api.Component(name, "/y"), Api.Component(name, "/z"));
    /// <summary>True while any direction is pushed.</summary>
    public bool Held => Api.Held(name);
    /// <summary>True only on the frame it starts being pushed.</summary>
    public bool Pressed => Api.Pressed(name);
    /// <summary>True only on the frame everything is let go.</summary>
    public bool Released => Api.Released(name);

    public static implicit operator Vector3(Vector3Action action) => action.Value;
    public static implicit operator string(Vector3Action action) => action.Name;
    public override string ToString() => name;
}
