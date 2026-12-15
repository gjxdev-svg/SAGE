// Runs the real SageScriptCore runtime and the real Emberfall scripts with a fake engine underneath (no GPU, no physics).
// It drives the stage-clear flow the way the editor would: Update frames, Render frames, mouse clicks.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Sage;
using Sage.Interop;
using Sage.UI;

unsafe class Fake
{
    public static string AssetRoot = "";
    public static float TimeScale = 1f;
    public static float MouseX, MouseY; public static bool Inside, Held, Pressed;
    public static readonly List<(string Text, float A)> Strings = new();
    public static int Boxes; public static float MaxBoxAlpha;
    public static bool Verbose;

    [UnmanagedCallersOnly] static void Log(int l, byte* m) { if (Verbose || l >= 2) Console.WriteLine($"   [engine log {l}] " + Marshal.PtrToStringUTF8((nint)m)); }
    [UnmanagedCallersOnly] static void LogAt(int l, byte* c, byte* m, byte* f, int line) { if (Verbose || l >= 2) Console.WriteLine($"   [engine log {l}] " + Marshal.PtrToStringUTF8((nint)m)); }
    public static int StatsCalls;
    [UnmanagedCallersOnly] static void Stats(int a, int b, int c, float d) => StatsCalls++;
    static ulong s_nextObject = 5000;
    public static int ObjectsMade => (int)(s_nextObject - 5000);
    [UnmanagedCallersOnly] static ulong NewObject(byte* name, float a, float b, float c, float d, int e, int f) => ++s_nextObject;   // CreateSprite: a canvas asks for its Hierarchy object
    [UnmanagedCallersOnly] static int One(ulong id) => 1;
    [UnmanagedCallersOnly] static int One2(ulong id, int a) => 1;
    [UnmanagedCallersOnly] static int One3(ulong id, int a, int b) => 1;
    [UnmanagedCallersOnly] static void Screen(float* p) { p[0] = 1280; p[1] = 720; p[2] = 1; }
    [UnmanagedCallersOnly] static void Mouse(float* p) { p[0] = MouseX; p[1] = MouseY; p[2] = 0; p[3] = Inside ? 1 : 0; }
    [UnmanagedCallersOnly] static int MouseState(int b, int s) => b != 1 ? 0 : s == 1 ? (Pressed ? 1 : 0) : s == 0 ? (Held ? 1 : 0) : 0;
    [UnmanagedCallersOnly] static float GetScale() => TimeScale;
    [UnmanagedCallersOnly] static void SetScale(float s) => TimeScale = s;
    [UnmanagedCallersOnly] static float Zero1(uint a) => 0f;
    [UnmanagedCallersOnly] static float ClipLen(byte* a) => 1f;
    [UnmanagedCallersOnly] static int Root(byte* buf, int cap) { var b = Encoding.UTF8.GetBytes(AssetRoot); for (int i = 0; i < b.Length; i++) buf[i] = b[i]; return b.Length; }
    [UnmanagedCallersOnly] static void Str(byte* t, float x, float y, float s, float r, float g, float b, float a, int layer) => Strings.Add((Marshal.PtrToStringUTF8((nint)t)!, a));
    [UnmanagedCallersOnly] static void Box(float x, float y, float w, float h, float r, float g, float b, float a, int layer) { Boxes++; MaxBoxAlpha = Math.Max(MaxBoxAlpha, a); }
    [UnmanagedCallersOnly] static void Measure(byte* t, float size, float* r) { r[0] = Marshal.PtrToStringUTF8((nint)t)!.Length * size * 0.5f; r[1] = size; }

    [DllImport("libc")] static extern nint mmap(nint a, nuint len, int prot, int flags, int fd, nint off);

    public static NativeApi* Build()
    {
        int size = Unsafe.SizeOf<NativeApi>();
        nint stub = mmap(0, 4096, 7, 0x22, -1, 0);
        ((byte*)stub)[0] = 0x31; ((byte*)stub)[1] = 0xC0; ((byte*)stub)[2] = 0xC3;   // xor eax,eax ; ret  (every unlisted engine call does nothing and returns 0)
        var api = (nint*)NativeMemory.AllocZeroed((nuint)size);
        for (int i = 0; i < size / 8; i++) api[i] = stub;
        void Set(string field, nint fn) => api[(int)Marshal.OffsetOf<NativeApi>(field) / 8] = fn;
        Set("CreateSprite", (nint)(delegate* unmanaged<byte*, float, float, float, float, int, int, ulong>)&NewObject);
        Set("Log", (nint)(delegate* unmanaged<int, byte*, void>)&Log);
        Set("LogAt", (nint)(delegate* unmanaged<int, byte*, byte*, byte*, int, void>)&LogAt);
        Set("IsAlive", (nint)(delegate* unmanaged<ulong, int>)&One);
        Set("IsComponentEnabled", (nint)(delegate* unmanaged<ulong, int, int>)&One2);
        Set("SetComponentEnabled", (nint)(delegate* unmanaged<ulong, int, int, int>)&One3);
        Set("GetScreen", (nint)(delegate* unmanaged<float*, void>)&Screen);
        Set("GetMouse", (nint)(delegate* unmanaged<float*, void>)&Mouse);
        Set("GetMouseState", (nint)(delegate* unmanaged<int, int, int>)&MouseState);
        Set("GetTimeScale", (nint)(delegate* unmanaged<float>)&GetScale);
        Set("SetTimeScale", (nint)(delegate* unmanaged<float, void>)&SetScale);
        Set("GetActionValue", (nint)(delegate* unmanaged<uint, float>)&Zero1);
        Set("ClipLength", (nint)(delegate* unmanaged<byte*, float>)&ClipLen);
        Set("GetAssetRoot", (nint)(delegate* unmanaged<byte*, int, int>)&Root);
        Set("DrawString", (nint)(delegate* unmanaged<byte*, float, float, float, float, float, float, float, int, void>)&Str);
        Set("DrawBox", (nint)(delegate* unmanaged<float, float, float, float, float, float, float, float, int, void>)&Box);
        Set("SetStats", (nint)(delegate* unmanaged<int, int, int, float, void>)&Stats);
        Set("MeasureText", (nint)(delegate* unmanaged<byte*, float, float*, void>)&Measure);
        return (NativeApi*)api;
    }
}

static unsafe class Prog
{
    static delegate* unmanaged<float, void> s_update;
    static delegate* unmanaged<void> s_render;
    static int s_fail;
    static int s_checks;

    static void Check(bool ok, string what) { s_checks++; Console.WriteLine((ok ? "  PASS  " : "  FAIL  ") + what); if (!ok) s_fail++; }

    static void Frame(int n = 1) { for (int i = 0; i < n; i++) s_update(1f / 60f); }
    static void Seconds(float s) => Frame((int)MathF.Ceiling(s * 60f));

    // What the player would see: every text drawn this frame with its opacity.
    static List<(string Text, float A)> Render()
    {
        Fake.Strings.Clear(); Fake.Boxes = 0; Fake.MaxBoxAlpha = 0;
        s_render();
        return new(Fake.Strings);
    }
    static bool Visible(string text) => Render().Any(s => s.Text.Contains(text) && s.A > 0.9f);

    static Button? FindButton(string text)
    {
        for (int i = Canvas.All.Count - 1; i >= 0; i--)
            foreach (Button b in Canvas.All[i].FindAll<Button>()) if (b.Text == text && b.Visible) return b;
        return null;
    }

    // Move the pointer onto a widget and click it, like the player does.
    static void Click(Widget w)
    {
        Canvas c = w.Canvas!;
        var r = w.Bounds;
        Fake.MouseX = (r.X + r.W / 2) * c.PixelScale; Fake.MouseY = 720 - (r.Y + r.H / 2) * c.PixelScale; Fake.Inside = true;
        Frame(2);
        Fake.Pressed = true; Fake.Held = true; Frame();
        Fake.Pressed = false; Frame();
        Fake.Held = false; Frame(2);
        Fake.Inside = false;
    }

    static int Main(string[] args)
    {
        string gameDll = args[0]; Fake.AssetRoot = args[1]; string label = args.Length > 2 ? args[2] : "game";
        Fake.Verbose = Environment.GetEnvironmentVariable("VERBOSE") == "1";
        var origOut = Console.Out; var origErr = Console.Error; var native = Fake.Build();
        var managed = (nint*)NativeMemory.AllocZeroed((nuint)Unsafe.SizeOf<ManagedApi>());
        ((delegate* unmanaged<nint, nint, int, void>)&Bootstrap.Initialize)((nint)native, (nint)managed, Unsafe.SizeOf<NativeApi>());
        Console.SetOut(origOut); Console.SetError(origErr);   // the runtime redirects Console into the engine log; keep the harness output on the terminal
        fixed (byte* path = Encoding.UTF8.GetBytes(gameDll + "\0"))
            if (((delegate* unmanaged<byte*, int>)managed[0])(path) == 0) { Console.WriteLine("could not load the game dll"); return 2; }
        var create = (delegate* unmanaged<ulong, byte*, byte*, int>)managed[2];
        s_update = (delegate* unmanaged<float, void>)managed[4]; s_render = (delegate* unmanaged<void>)managed[6];
        Console.WriteLine($"=== {label} ===");

        fixed (byte* cls = "Game\0"u8) fixed (byte* fields = "{\"Config\": \"Config/Game\"}\0"u8) create(1, cls, fields);
        Frame(5);
        var types = (Dictionary<string, Type>)typeof(Bootstrap).Assembly.GetType("Sage.Interop.ScriptRuntime")!.GetField("s_types", BindingFlags.NonPublic | BindingFlags.Static)!.GetValue(null)!;
        Assembly asm = types["Game"].Assembly;
        Type gameType = asm.GetType("Game")!, menusType = asm.GetType("Menus")!;
        dynamic game = gameType.GetProperty("Current")!.GetValue(null)!;
        Check(game is not null && game.State.ToString() == "Title", "game starts on the title screen");
        Check(Canvas.Find("Title") is not null, "title canvas is up");

        // A "UI Canvas" object placed in the Hierarchy shows its screen by itself (no script code).
        Check(types.ContainsKey("UICanvas"), "UICanvas is a built-in script");
        Check(Canvas.Find("Pause") is null, "pause screen is not up before the UI Canvas object exists");
        fixed (byte* cls = "UICanvas\0"u8) fixed (byte* fields = "{\"Canvas\": \"Pause\", \"SortOrder\": 7}\0"u8) create(2, cls, fields);
        Frame(3);
        Check(Fake.ObjectsMade > 0, "canvases made by code ask for an object in the Hierarchy");
        Canvas? placed = Canvas.Find("Pause");
        Check(placed is not null && placed.SortOrder == 7 && placed.Visible, "a UI Canvas object shows the screen it points at");
        placed?.Destroy();

        string[] expectNext = { "Hollow Mines", "Ashen Spire", "" };
        dynamic? stage = game.Settings.FirstStage;
        Func<int, object> StageAt = i => ((System.Collections.IList)menusType.GetMethod("AllStages")!.Invoke(null, new object[] { (object)game })!)[i]!;
        for (int n = 1; stage is not null && n <= 3; n++)
        {
            Console.WriteLine($"--- stage {n}: {stage.Title} ---");
            Enter((object)game, (object)stage);
            if (Environment.GetEnvironmentVariable("NOSLOW") != "1") Fake.TimeScale = 0.05f;      // worst case: a stomp hit-stop is still running the moment the flag is touched
            game.Win();
            Check(game.State.ToString() == "Complete", "touching the flag completes the stage");
            Seconds(1.0f);               // fireworks + the 0.5 s wait + the fade-in
            Check(Fake.TimeScale >= 1f, "game time is back to normal after winning");
            Seconds(4f);
            Console.WriteLine("   canvases: " + string.Join(", ", Canvas.All.Select(x => x.Name)) + $"  | timescale {Fake.TimeScale} state {game.State} statsCalls {Fake.StatsCalls} routines-any {((object)game).GetType().GetField("Runner", BindingFlags.NonPublic|BindingFlags.Instance|BindingFlags.Public)?.GetValue((object)game) != null}");
            Canvas? c = Canvas.Find("Complete");
            Check(c is not null, "stage-clear canvas exists");
            if (c is null) { Summary(); continue; }
            float eff = c.Opacity * c.Root.Opacity;
            Check(eff > 0.99f, $"stage-clear screen is opaque (canvas {c.Opacity:0.00} x root {c.Root.Opacity:0.00})");
            Check(Visible("Level beat"), "\"Level beat\" text is actually drawn on screen");
            Check(Fake.Boxes > 0 && Fake.MaxBoxAlpha > 0.5f, "panels are drawn on screen");
            bool last = n == 3;
            Check(FindButton("Back Home") is not null, "Back Home button");
            Check(FindButton("Go to Leaderboard") is not null, "Go to Leaderboard button");
            Check(FindButton("Replay") is not null, "Replay button");
            Check((FindButton("Continue To Next Level") is not null) == !last, last ? "no Continue button on the last stage" : "Continue To Next Level button");

            // leaderboard and back
            Click(FindButton("Go to Leaderboard")!);
            Check(Canvas.Find("Board") is not null && Visible("Leaderboard"), "Go to Leaderboard opens the leaderboard");
            Click(FindButton("Back")!);
            Check(Canvas.Find("Board") is null && Canvas.Find("Complete") is not null, "leaderboard Back returns to the stage-clear screen");

            if (!last)
            {
                Click(FindButton("Continue To Next Level")!);
                Check(game.Stage != null && (string)game.Stage.Title == expectNext[n - 1], "Continue To Next Level starts " + expectNext[n - 1]);
                Check(Canvas.Find("Complete") is null, "stage-clear screen closes");
                Console.WriteLine($"   now on: {game.Stage?.Title}");
                stage = StageAt(n);
            }
            else
            {
                Click(FindButton("Back Home")!);
                Check(game.State.ToString() == "Title" && Canvas.Find("Complete") is null && Canvas.Find("Title") is not null, "Back Home returns to the title screen");
                stage = null;
            }
        }
        UiScriptChecks();
        Summary();
        Console.WriteLine(s_fail == 0 ? $"RESULT {label}: ALL {s_checks} CHECKS PASSED" : $"RESULT {label}: {s_fail} OF {s_checks} CHECKS FAILED");
        return s_fail == 0 ? 0 : 1;
    }
    static void Summary() { }

    // a widget that names a UiScript in its .ui file gets that script when the canvas is loaded
    static void UiScriptChecks()
    {
        const string json = """
            { "name": "ScriptProbe", "widgets": [
                { "type": "Panel", "props": { "Name": "box" }, "children": [
                    { "type": "Button", "props": { "Name": "go", "Text": "Go", "Script": "HeadlessProbe" } },
                    { "type": "Label",  "props": { "Name": "msg", "Script": "NoSuchScript" } } ] } ] }
            """;
        HeadlessProbe.Started = 0; HeadlessProbe.Updates = 0; HeadlessProbe.SawSibling = false;
        Canvas? c = Canvas.FromJson(json);
        Check(c is not null, "a canvas with Script properties loads");
        if (c is null) return;
        Check(HeadlessProbe.Started == 1, "the named UiScript is created and started once");
        Check(HeadlessProbe.SawSibling, "OnStart can already find the other widgets by name");
        Button go = c.FindWidget<Button>("go")!;
        Check(go.Script == "HeadlessProbe", "the Script name survives loading");
        c.Update(1280, 720, 1f, 0.016f); c.Update(1280, 720, 1f, 0.016f);
        Check(HeadlessProbe.Updates == 2, "OnUpdate runs every frame");
        go.Click();
        Check(HeadlessProbe.Clicked, "the script set the button's OnClick");
        Check(c.ToJson().Contains("\"Script\": \"HeadlessProbe\""), "Script is written back to the .ui file");
        c.Destroy();
    }

    // put the director into "playing this stage" without needing the physics engine
    static void Enter(object g, object stage)
    {
        var t = g.GetType();
        void P(string n, object v) => t.GetProperty(n)!.GetSetMethod(true)!.Invoke(g, new[] { v });
        t.Assembly.GetType("Menus")!.GetMethod("CloseAll")!.Invoke(null, null);
        P("Stage", stage); P("State", Enum.Parse(t.GetProperty("State")!.PropertyType, "Playing")); P("StageTime", 41.5f); P("CoinsTotal", 20); P("Coins", 20);
    }
}

public class HeadlessProbe : UiScript
{
    public static int Started, Updates; public static bool SawSibling, Clicked;
    public override void OnStart()
    {
        Started++;
        SawSibling = Find<Label>("msg") is not null;
        if (Widget is Button b) b.OnClick = () => Clicked = true;
    }
    public override void OnUpdate(float dt) => Updates++;
}
