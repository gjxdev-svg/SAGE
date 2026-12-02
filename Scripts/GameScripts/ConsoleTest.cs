/// <summary>
/// Test script for the Console (Job 0.1). Attach it to any object with a Script component whose className is "ConsoleTest",
/// press Play, click the Game panel, then press:
///   T  writes one message, one warning and one error
///   Y  writes a message under your own category: Log("combat", ...)
///   U  crashes on purpose: the error appears with a stack trace and a clickable line (this script is then disabled)
///   I  writes 3000 messages in one frame: the Console shows "N more messages hidden" and stays fast
/// Delete this file when you do not need it any more.
/// </summary>
public sealed class ConsoleTest : Script
{
    int _tick;

    void Start() => Print("ConsoleTest started. Keys: T messages, Y category, U crash, I flood");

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

        if (Pressed("U"))
        {
            string text = null!;
            Print(text.Length);   // NullReferenceException on purpose
        }
    }
}
