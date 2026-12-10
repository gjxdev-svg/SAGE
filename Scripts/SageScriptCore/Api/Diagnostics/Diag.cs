namespace Sage;

/// <summary>Console output for scripts: Diag.Info("hi"), Diag.Warn, Diag.Error, Diag.Assert.</summary>
public static class Diag
{
    /// <summary>Writes a normal message to the Console.</summary>
    public static void Info(object? message) => Api.Print(message);
    /// <summary>Writes a yellow warning to the Console.</summary>
    public static void Warn(object? message) => Api.PrintWarning(message);
    /// <summary>Writes a red error to the Console.</summary>
    public static void Error(object? message) => Api.PrintError(message);

    /// <summary>Writes an error if the condition is false.</summary>
    public static void Assert(bool condition, string? message = null)
    {
        if (!condition) Api.PrintError("Assertion failed" + (message is null ? "" : ": " + message));
    }

    /// <summary>Reserved for debug lines in the Scene view. Not drawn yet: logs a warning once.</summary>
    public static void DrawLine(System.Numerics.Vector2 a, System.Numerics.Vector2 b) =>
        Api.WarnOnce("Diag.DrawLine is not available yet and draws nothing.");
}
