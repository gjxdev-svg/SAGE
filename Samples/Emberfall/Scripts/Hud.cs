using System.Globalization;

// The in-game overlay: hearts, coins, timer, dash meter, minimap, and touch controls when they are switched on.
public static class Hud
{
    public static float TouchMove { get; private set; }
    public static bool TouchJumpHeld { get; private set; }
    static bool s_jump, s_dash;

    static Canvas? s_canvas;
    static Panel? s_hearts, s_flash;
    static Label? s_coins, s_time, s_score;
    static Image? s_key;
    static ProgressBar? s_dashBar;
    static Joystick? s_stick;
    static float s_flashLeft, s_flashTotal;
    static float s_fade, s_fadeTarget, s_fadeSpeed;   // black cover for deaths and stage changes: 0 clear, 1 black
    static Vector4 s_flashColor;
    static int s_heartCount = -1;

    public static bool TakeTouchJump() { bool v = s_jump; s_jump = false; return v; }
    public static bool TakeTouchDash() { bool v = s_dash; s_dash = false; return v; }

    public static void Show(Game game)
    {
        Hide();
        var c = Canvas.Create("Hud", 5);
        c.ScaleMode = ScaleMode.ReferenceHeight;
        s_canvas = c;

        var top = c.Add(new Panel
        {
            Anchor = Anchor.TopLeft, Offset = new Vector2(16, 14), Layout = Layout.Horizontal, Spacing = 12, Padding = 8,
            ChildAlign = Align.Center, Fill = new Vector4(0f, 0f, 0f, 0.4f), BlocksPointer = false
        });
        s_hearts = top.Add(new Panel { Layout = Layout.Horizontal, Spacing = 4, Fill = new Vector4(0f, 0f, 0f, 0f), BlocksPointer = false });
        top.Add(new Image { Cell = LevelBuilder.Cell.Coin, Size = new Vector2(24, 24), Tooltip = "Coins collected" });
        s_coins = top.Add(new Label("0/0") { FontSize = 22 });
        s_key = top.Add(new Image { Cell = LevelBuilder.Cell.Coin, Tint = new Vector4(0.4f, 0.9f, 1f, 1f), Size = new Vector2(24, 24), Visible = false, Tooltip = "You have the key" });

        s_time = c.Add(new Label("0.0s") { Anchor = Anchor.Top, Offset = new Vector2(0, 16), FontSize = 28, HAlign = Align.Center });
        c.Add(new MiniMap { Anchor = Anchor.TopRight, Offset = new Vector2(-16, 16), Size = new Vector2(240, 30), Tooltip = "Stage overview" });
        s_score = c.Add(new Label("0") { Anchor = Anchor.TopRight, Offset = new Vector2(-16, 54), FontSize = 20, TextColor = Ui.Theme.TextDim });

        var dash = c.Add(new Panel { Anchor = Anchor.Bottom, Offset = new Vector2(0, -18), Layout = Layout.Horizontal, Spacing = 8, Padding = 6, ChildAlign = Align.Center, Fill = new Vector4(0f, 0f, 0f, 0.35f), BlocksPointer = false });
        dash.Add(new Label("Dash") { FontSize = 16, TextColor = Ui.Theme.TextDim });
        s_dashBar = dash.Add(new ProgressBar { Size = new Vector2(160, 14), Segments = 8, Smooth = true, FillColor = new Vector4(0.4f, 0.85f, 1f, 1f), Value = 1f, Tooltip = "Dash recharge" });

        s_flash = c.Add(new Panel { Anchor = Anchor.Stretch, Fill = new Vector4(0f, 0f, 0f, 0f), BlocksPointer = false, Order = 100 });

        s_fade = s_fadeTarget = 0f;   // a new stage never starts under the old cover
        s_flashLeft = 0f;

        if (Prefs.Touch) BuildTouch(c);
        s_heartCount = -1;
        s_canvas.Visible = true;
    }

    static void BuildTouch(Canvas c)
    {
        s_stick = c.Add(new Joystick { Anchor = Anchor.BottomLeft, Offset = new Vector2(30, -30), Size = new Vector2(150, 150) });
        var jump = c.Add(new Button("Jump") { Anchor = Anchor.BottomRight, Offset = new Vector2(-30, -30), Size = new Vector2(110, 110), FontSize = 22 });
        jump.OnPress = _ => { s_jump = true; TouchJumpHeld = true; };
        jump.OnRelease = _ => TouchJumpHeld = false;
        var dash = c.Add(new Button("Dash") { Anchor = Anchor.BottomRight, Offset = new Vector2(-160, -30), Size = new Vector2(90, 90), FontSize = 20 });
        dash.OnPress = _ => s_dash = true;
    }

    public static void Hide()
    {
        s_canvas?.Destroy();
        s_canvas = null;
        s_stick = null;
        TouchMove = 0f;
        TouchJumpHeld = false;
    }

    // Moves the black cover to `target` (0 or 1) over `seconds`; Fade(1, 0) cuts to black at once.
    public static void Fade(float target, float seconds)
    {
        s_fadeTarget = target;
        if (seconds <= 0f) { s_fade = target; s_fadeSpeed = 1f; }
        else s_fadeSpeed = MathF.Abs(target - s_fade) / seconds;
    }

    public static void Flash(Vector4 color, float seconds)
    {
        s_flashColor = color;
        s_flashLeft = s_flashTotal = seconds;
    }

    public static void Tick(Game game)
    {
        if (s_canvas is null) return;
        TouchMove = s_stick?.Value.X ?? 0f;

        if (s_heartCount != game.MaxHearts && s_hearts is not null)
        {
            s_hearts.Clear();
            for (int i = 0; i < game.MaxHearts; i++)
                s_hearts.Add(new Image { Cell = LevelBuilder.Cell.Player, Size = new Vector2(26, 26), Tooltip = "Hearts" });
            s_heartCount = game.MaxHearts;
        }
        if (s_hearts is not null)
        {
            for (int i = 0; i < s_hearts.Children.Count; i++)
                if (s_hearts.Children[i] is Image h)
                    h.Tint = i < game.Hearts ? new Vector4(1f, 0.3f, 0.4f, 1f) : new Vector4(0.25f, 0.2f, 0.25f, 0.8f);
        }

        if (s_coins is not null) s_coins.Text = $"{game.Coins}/{game.CoinsTotal}";
        if (s_key is not null) s_key.Visible = game.HasKey;
        if (s_time is not null) s_time.Text = game.StageTime.ToString("F1", CultureInfo.InvariantCulture) + "s";
        if (s_score is not null) s_score.Text = game.Score.ToString(CultureInfo.InvariantCulture);
        if (s_dashBar is not null) s_dashBar.Value = game.Player.GetScript<Player>()?.DashReady ?? 1f;

        if (s_flash is not null)
        {
            s_fade = Maths.MoveTowards(s_fade, s_fadeTarget, s_fadeSpeed * Clock.UnscaledDeltaTime);
            s_flashLeft = MathF.Max(0f, s_flashLeft - Clock.UnscaledDeltaTime);
            float a = s_flashTotal > 0f ? s_flashLeft / s_flashTotal * s_flashColor.W : 0f;
            s_flash.Fill = s_fade >= a
                ? new Vector4(0f, 0f, 0f, s_fade)
                : new Vector4(s_flashColor.X, s_flashColor.Y, s_flashColor.Z, a);
        }
    }
}
