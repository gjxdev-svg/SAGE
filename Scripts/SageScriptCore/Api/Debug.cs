using Sage.Interop;

namespace Sage;

public static partial class Api
{
    /// <summary>Writes a normal message. Accepts any number of values: Print("Coins:", coins).</summary>
    [Blueprint("Debug")] public static void Print(params object?[] values)        => Write(LogLevel.Info, values);
    /// <summary>Writes a yellow warning (color shows in terminals that support it).</summary>
    [Blueprint("Debug")] public static void PrintWarning(params object?[] values) => Write(LogLevel.Warn, values);
    /// <summary>Writes a red error (color shows in terminals that support it).</summary>
    [Blueprint("Debug")] public static void PrintError(params object?[] values)   => Write(LogLevel.Error, values);

    /// <summary>Writes a message under your own category, for example Log("combat", "hit for", damage). The category shows in the Console's Source column and can be hidden there.</summary>
    /// <param name="category">A short name such as "combat" or "ai". Letters, digits, _ and - only; anything else is removed.</param>
    /// <param name="values">What to write. Any number of values, joined with spaces.</param>
    public static void Log(string category, params object?[] values) => Write(LogLevel.Info, values, category);
    /// <summary>Like Log, but shown as a yellow warning.</summary>
    /// <param name="category">A short name such as "combat" or "ai".</param>
    /// <param name="values">What to write.</param>
    public static void LogWarning(string category, params object?[] values) => Write(LogLevel.Warn, values, category);
    /// <summary>Like Log, but shown as a red error.</summary>
    /// <param name="category">A short name such as "combat" or "ai".</param>
    /// <param name="values">What to write.</param>
    public static void LogError(string category, params object?[] values) => Write(LogLevel.Error, values, category);

    static void Write(LogLevel level, object?[] values, string? category = null) =>
        Native.Log(level, CategoryTag(category) + string.Join(' ', values));

    // "[combat] " in front of the message: the Console turns it into the source column. Only a-z, 0-9, _ and - survive.
    static string CategoryTag(string? category)
    {
        if (string.IsNullOrEmpty(category)) return "";
        var clean = new System.Text.StringBuilder();
        foreach (char c in category.ToLowerInvariant())
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')
                clean.Append(c);
        if (clean.Length == 0 || !(clean[0] >= 'a' && clean[0] <= 'z')) return "";   // the Console only reads tags that start with a letter
        if (clean.Length > 24) clean.Length = 24;
        return $"[{clean}] ";
    }
}
