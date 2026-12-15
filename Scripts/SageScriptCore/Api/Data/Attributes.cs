namespace Sage;

// Field attributes. Put them above a field of a script to control how the Inspector shows and saves it.
//   [Expose] float speed = 3f;   a private field that still shows in the Inspector and is saved
//   [HideInInspector] public int hits;   a public field that stays out of the Inspector
//   [Range(0, 10)] public float power;   the value is kept between the two numbers
//   [Min(0)] public int lives;           the value never goes below this
//   [Tooltip("Seconds")] [Header("Movement")]   text for people who read the field's description

/// <summary>Shows a private field in the Inspector and saves it with the object.</summary>
[AttributeUsage(AttributeTargets.Field)] public sealed class ExposeAttribute : Attribute;

/// <summary>Keeps a public field out of the Inspector (it is also not saved).</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property)] public sealed class HideInInspectorAttribute : Attribute;

/// <summary>Keeps a number between min and max when it is loaded from the object.</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property)]
public sealed class RangeAttribute(float min, float max) : Attribute
{
    public float Min { get; } = min;
    public float Max { get; } = max;
}

/// <summary>Keeps a number at or above min when it is loaded from the object.</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property)]
public sealed class MinAttribute(float min) : Attribute { public float Value { get; } = min; }

/// <summary>A short explanation of the field.</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property)]
public sealed class TooltipAttribute(string text) : Attribute { public string Text { get; } = text; }

/// <summary>A heading above the field.</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property)]
public sealed class HeaderAttribute(string text) : Attribute { public string Text { get; } = text; }

/// <summary>Makes a text field pick a project file from a list: [AssetFile("UI", ".ui")] public string Canvas;</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property)]
public sealed class AssetFileAttribute(string folder, string extension) : Attribute
{
    public string Folder { get; } = folder;
    public string Extension { get; } = extension;
}
