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

    static void Write(LogLevel level, object?[] values) => Native.Log(level, string.Join(' ', values));
}
