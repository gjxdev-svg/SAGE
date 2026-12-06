/// <summary>
/// Test script for the Console (Job 0.1). Attach it to any object with a Script component whose className is "ConsoleTest",
/// press Play, click the Game panel, then press:
///   T  writes one message, one warning and one error (double-click a row: the Script Editor opens at the line that wrote it)
///   Y  writes a message under your own category: Log("combat", ...) -> Source "combat"
///   U  throws an exception on purpose: red row with a stack trace and a clickable line. The script keeps running, so press any key again.
///   O  like U, but with a real null access. NOTE: if you run the editor from Visual Studio (F5), the debugger stops on
///      "Access violation reading location 0x0" because .NET reports a null access that way. Press Continue (the green
///      triangle, or F5) once: the game's script is caught and shows up in the Console. To stop the debugger asking, open
///      Exception Settings and untick "0xC0000005 Access violation".
///   I  writes 3000 messages in one frame: the Console shows "N more messages hidden" and stays fast
/// Delete this file when you do not need it any more.
/// </summary>
public sealed class ConsoleTest : Script
{
    int _tick;

    void Start() => Print("ConsoleTest started. Keys: T messages, Y category, U crash, O null crash, I flood");

    void Update()
    {
        
        if (Pressed("T"))
        {
            Print("Hello from ConsoleTest", _tick++);
            PrintWarning("This is a warning");
            PrintError("This is an error");
        }

        if (Pressed("Y")) Log("combat", "hit for", 12, "damage");

        if (Pressed("I"))
        {
            for (int i = 0; i < 3000; i++) Print("flood", i);
        }

        if (Pressed("U")) throw new InvalidOperationException("ConsoleTest: crash on purpose (U)");

        if (Pressed("O"))
        {
            string text = null!;
            Print(text.Length);   // NullReferenceException on purpose
        }
    }
}
