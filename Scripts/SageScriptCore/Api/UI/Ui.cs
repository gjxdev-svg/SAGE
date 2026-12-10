using System.Numerics;
using Sage.Interop;

namespace Sage.UI;

/// <summary>
/// The UI system: styling, pointer and keyboard state, and quick helpers for messages and dialogs.
/// The engine calls <see cref="Update"/> and <see cref="Draw"/> every frame; scripts only read the state.
/// <code>if (Input.Pressed("Fire") &amp;&amp; !Ui.PointerOverUi) Shoot();</code>
/// </summary>
public static class Ui
{
    public static Theme Theme { get; set; } = new();

    public static Widget? Hovered { get; private set; }
    public static Widget? Pressed { get; private set; }
    public static Widget? Focused { get; internal set; }

    /// <summary>True when the pointer is over a widget that takes clicks. Check this before using a click for the game.</summary>
    public static bool PointerOverUi { get; private set; }
    /// <summary>True while a text field has focus: keep game keys (WASD…) quiet.</summary>
    public static bool WantsKeyboard => Focused is { Visible: true } && Focused.Focusable;
    /// <summary>Pointer position in points, top-left origin, y down.</summary>
    public static Vector2 Pointer { get; private set; }

    static readonly Painter s_painter = new();
    static float s_hoverTime;
    static Widget? s_lastHover;
    static Vector2 s_mouse, s_screen;
    static bool s_inside;

    /// <summary>Pointer position in a canvas's own units (top-left origin), from the latest frame.</summary>
    internal static Vector2 CanvasPointer(Canvas c) => new(s_mouse.X / c.PixelScale, (s_screen.Y - s_mouse.Y) / c.PixelScale);
    internal static bool PointerInside => s_inside;
    static string s_tipText = "";
    static Vector2 s_tipPos;

    internal static void Reset()
    {
        Canvas.DestroyAll();
        Hovered = Pressed = Focused = null;
        PointerOverUi = false;
        s_lastHover = null;
        Theme = new Theme();
        s_toastCanvas = null;
    }

    /// <summary>Gives keyboard focus to a widget, or takes it away with null.</summary>
    public static void Focus(Widget? widget)
    {
        if (Focused == widget) return;
        var old = Focused;
        Focused = widget;
        old?.FocusChanged(false);
        widget?.FocusChanged(true);
    }

    internal static void Update(float dt)
    {
        if (Canvas.All.Count == 0) { Hovered = null; PointerOverUi = false; return; }
        Native.GetScreen(out Vector2 screen, out float density);
        Native.GetMouse(out Vector2 mouse, out float wheel, out bool inside);
        s_mouse = mouse; s_screen = screen; s_inside = inside;

        foreach (var c in Canvas.All.ToArray()) c.Update(screen.X, screen.Y, density, dt);

        // Pointer position per canvas: engine pixels are bottom-left, UI units top-left.
        Vector2 In(Canvas c) => new(mouse.X / c.PixelScale, (screen.Y - mouse.Y) / c.PixelScale);

        Widget? hit = null;
        if (inside)
        {
            for (int i = Canvas.All.Count - 1; i >= 0 && hit == null; i--)
            {
                var c = Canvas.All[i];
                if (!c.Visible || c.Opacity <= 0.001f) continue;
                Vector2 p = In(c);
                hit = FindOverlayHit(c.Root, p) ?? c.Root.HitTest(p, true);
            }
        }

        if (hit != Hovered)
        {
            Hovered?.OnHoverExit?.Invoke(Hovered);
            Hovered = hit;
            Hovered?.OnHoverEnter?.Invoke(Hovered);
        }
        PointerOverUi = Hovered != null || Pressed != null;
        if (Hovered?.Canvas != null) Pointer = In(Hovered.Canvas) * (Hovered.Canvas.PixelScale / MathF.Max(0.01f, density));
        else Pointer = new Vector2(mouse.X / density, (screen.Y - mouse.Y) / density);

        // Press, drag, release.
        if (Native.MouseState(1, 1) && inside)
        {
            if (Hovered != null && Hovered.Interactive && Hovered.Enabled)
            {
                Pressed = Hovered;
                if (Hovered.Focusable) Focus(Hovered); else Focus(null);
                Pressed.PointerDown(In(Pressed.Canvas!));
                Pressed.OnPress?.Invoke(Pressed);
            }
            else Focus(null);
        }
        if (Pressed != null)
        {
            if (Pressed.Canvas == null) Pressed = null;
            else
            {
                Vector2 p = In(Pressed.Canvas);
                if (Native.MouseState(1, 0)) Pressed.PointerDrag(p);
                if (Native.MouseState(1, 2) || !Native.MouseState(1, 0))
                {
                    var w = Pressed;
                    Pressed = null;
                    w.PointerUp(p, w.Bounds.Contains(p));
                    w.OnRelease?.Invoke(w);
                }
            }
        }

        // Wheel goes to the first widget under the pointer (or its parents) that scrolls.
        if (wheel != 0f)
            for (var w = Hovered; w != null; w = w.Parent)
                if (w.Scroll(wheel)) break;

        // Keyboard for a focused text widget.
        if (Focused != null)
        {
            if (!Focused.Visible || Focused.Canvas == null) Focus(null);
            else
            {
                var keys = new KeyPresses(
                    Repeating("Backspace", dt), Repeating("Delete", dt), Native.KeyState("Return", 1) > 0,
                    Native.KeyState("Escape", 1) > 0, Repeating("Left", dt), Repeating("Right", dt),
                    Native.KeyState("Home", 1) > 0, Native.KeyState("End", 1) > 0, Native.KeyState("Tab", 1) > 0);
                Focused.TextInput(Native.TypedText(), keys);
            }
        }

        // Tooltip after the pointer rests on a widget for a moment.
        if (Hovered != s_lastHover) { s_lastHover = Hovered; s_hoverTime = 0f; }
        else s_hoverTime += dt;
        s_tipText = Hovered != null && s_hoverTime > 0.5f && !string.IsNullOrEmpty(Hovered.Tooltip) ? Hovered.Tooltip : "";
        s_tipPos = Pointer;
    }

    static readonly Dictionary<string, float> s_heldFor = new();

    // True on the press, then again at a steady rate while the key stays down.
    static bool Repeating(string key, float dt)
    {
        if (Native.KeyState(key, 1) > 0) { s_heldFor[key] = 0f; return true; }
        if (Native.KeyState(key, 0) <= 0) { s_heldFor.Remove(key); return false; }
        if (!s_heldFor.TryGetValue(key, out float t)) return false;
        const float delay = 0.4f, interval = 0.04f;
        float before = t;
        t += dt;
        s_heldFor[key] = t;
        if (t < delay) return false;
        return before < delay || (int)((t - delay) / interval) > (int)((before - delay) / interval);
    }

    static Widget? FindOverlayHit(Widget w, Vector2 p)
    {
        if (!w.Visible) return null;
        for (int i = w.Children.Count - 1; i >= 0; i--)
        {
            var hit = FindOverlayHit(w.Children[i], p);
            if (hit != null) return hit;
        }
        return w.HitOverlay(p) ? w : null;
    }

    internal static void Draw()
    {
        if (Canvas.All.Count == 0) return;
        Native.GetScreen(out Vector2 screen, out float density);
        var p = s_painter;
        int layer = 1000;
        foreach (var c in Canvas.All)
        {
            if (!c.Visible || c.Opacity <= 0.001f) continue;
            c.Draw(p, screen.Y, layer);
            layer += 2000;
        }
        if (s_tipText.Length > 0)
        {
            p.Scale = density; p.ScreenH = screen.Y; p.Layer = layer; p.Opacity = 1f; p.ResetClip();
            Vector2 m = p.Measure(s_tipText, 15f);
            var r = new Rect(MathF.Min(s_tipPos.X + 14f, screen.X / density - m.X - 12f), s_tipPos.Y + 18f, m.X + 12f, m.Y + 8f);
            p.Box(r, new Vector4(0.05f, 0.05f, 0.07f, 0.95f));
            p.Border(r, Theme.Border);
            p.TextIn(r, s_tipText, 15f, Theme.Text);
        }
    }

    // ---- quick helpers ----
    static Canvas? s_toastCanvas;
    static Panel? s_toastStack;

    /// <summary>Shows a short message at the bottom of the screen that fades away.</summary>
    public static void Toast(string text, float seconds = 2.5f)
    {
        if (s_toastCanvas == null || Canvas.Find("(toasts)") != s_toastCanvas)
        {
            s_toastCanvas = Canvas.Create("(toasts)", 10000);
            s_toastStack = s_toastCanvas.Add(new Panel
            {
                Anchor = Anchor.Bottom, Offset = new Vector2(0, -40), Layout = Layout.Vertical,
                Spacing = 6, ChildAlign = Align.Center, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false
            });
        }
        s_toastStack!.Add(new ToastItem(text, seconds));
    }

    /// <summary>Opens a modal question with Yes and No buttons.</summary>
    public static Canvas Confirm(string title, string message, Action? onYes = null, Action? onNo = null, string yes = "Yes", string no = "No")
        => Dialog(title, message, [(yes, onYes), (no, onNo)]);

    /// <summary>Opens a modal message with one button.</summary>
    public static Canvas Message(string title, string message, Action? onClose = null, string button = "OK")
        => Dialog(title, message, [(button, onClose)]);

    /// <summary>Opens a modal box with any number of buttons. The box closes when a button is pressed.</summary>
    public static Canvas Dialog(string title, string message, params (string Text, Action? OnPress)[] buttons)
    {
        string name = "(dialog)" + Guid.NewGuid().ToString("N")[..6];
        var canvas = Canvas.Create(name, 5000);
        canvas.Add(new Panel { Anchor = Anchor.Stretch, Fill = new Vector4(0, 0, 0, 0.55f), BlocksPointer = true });
        var box = canvas.Add(new Panel
        {
            Anchor = Anchor.Center, Layout = Layout.Vertical, Padding = 18, Spacing = 12, MinSize = new Vector2(320, 0),
            BorderColor = Theme.Border, ChildAlign = Align.Start, BlocksPointer = true
        });
        box.Add(new Label(title) { FontSize = 22, TextColor = Theme.Text });
        box.Add(new Separator());
        box.Add(new Label(message) { WrapWidth = 360, TextColor = Theme.TextDim });
        var row = box.Add(new Panel { Layout = Layout.Horizontal, Spacing = 8, ChildAlign = Align.Center, Fill = new Vector4(0, 0, 0, 0) });
        foreach (var (text, action) in buttons)
        {
            var handler = action;
            row.Add(new Button(text, () => { canvas.Destroy(); handler?.Invoke(); }) { MinSize = new Vector2(90, 0) });
        }
        return canvas;
    }
}

/// <summary>A message that fades out by itself (see <see cref="Ui.Toast"/>).</summary>
sealed class ToastItem : Panel
{
    float _left;
    public ToastItem(string text, float seconds)
    {
        _left = seconds;
        Padding = 10;
        Fill = Ui.Theme.PanelAlt;
        BorderColor = Ui.Theme.Border;
        Add(new Label(text));
    }
    protected internal override void Tick(float dt)
    {
        _left -= dt;
        Opacity = Math.Clamp(_left / 0.4f, 0f, 1f);
        if (_left <= 0f) Destroy();
    }
}
