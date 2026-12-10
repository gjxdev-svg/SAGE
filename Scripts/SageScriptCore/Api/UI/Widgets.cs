using System.Numerics;
using Sage.Interop;

namespace Sage.UI;

static class Metrics
{
    public static float Font(float size) => size > 0f ? size : Ui.Theme.FontSize;
    public static Vector2 Measure(Canvas? canvas, string text, float size)
    {
        float scale = canvas?.PixelScale ?? 1f;
        if (string.IsNullOrEmpty(text)) return new Vector2(0f, size);
        return Native.MeasureText(text, size * scale) / scale;
    }
    public static List<string> Wrap(Canvas? canvas, string text, float size, float width)
    {
        var lines = new List<string>();
        foreach (string para in text.Split('\n'))
        {
            if (width <= 0f) { lines.Add(para); continue; }
            string line = "";
            foreach (string word in para.Split(' '))
            {
                string trial = line.Length == 0 ? word : line + " " + word;
                if (line.Length > 0 && Measure(canvas, trial, size).X > width) { lines.Add(line); line = word; }
                else line = trial;
            }
            lines.Add(line);
        }
        return lines;
    }
    public static Vector4 Mul(Vector4 c, float k) => new(c.X * k, c.Y * k, c.Z * k, c.W);
}

/// <summary>A rectangle that groups other widgets. Fill, border and a background picture are optional.</summary>
public class Panel : Widget
{
    public Vector4? Fill { get; set; }
    public Vector4 BorderColor { get; set; }
    public float BorderThickness { get; set; } = 1f;
    /// <summary>Optional background image (an asset name such as "Frame.png").</summary>
    public string Picture { get; set; } = "";
    public Panel() { BlocksPointer = true; }
    protected internal override void Render(Painter p)
    {
        var fill = Fill ?? p.Theme.Panel;
        if (fill.W > 0f) p.Box(Bounds, fill);
        if (Picture.Length > 0) p.Picture(Picture, 0, Bounds, Vector4.One);
        if (BorderColor.W > 0f) p.Border(Bounds, BorderColor, BorderThickness);
    }
}

/// <summary>Text. Set <see cref="WrapWidth"/> to break long text into lines.</summary>
public class Label : Widget
{
    public string Text { get; set; } = "";
    /// <summary>0 uses the theme's font size.</summary>
    public float FontSize { get; set; }
    public Vector4? TextColor { get; set; }
    /// <summary>Maximum line width in UI units; 0 keeps one line per paragraph.</summary>
    public float WrapWidth { get; set; }
    public Align HAlign { get; set; } = Align.Start;
    public Label() { }
    public Label(string text) { Text = text; }
    protected override Vector2 ContentSize()
    {
        float f = Metrics.Font(FontSize);
        var lines = Metrics.Wrap(Canvas, Text, f, WrapWidth);
        float w = 0f;
        foreach (var l in lines) w = MathF.Max(w, Metrics.Measure(Canvas, l, f).X);
        return new Vector2(w, lines.Count * f * 1.2f);
    }
    protected internal override void Render(Painter p)
    {
        float f = Metrics.Font(FontSize);
        var color = TextColor ?? p.Theme.Text;
        if (!Enabled) color = Metrics.Mul(color, 0.6f);
        float width = Size.X > 0f ? Bounds.W : WrapWidth > 0f ? WrapWidth : Bounds.W;
        var lines = Metrics.Wrap(Canvas, Text, f, WrapWidth > 0f ? WrapWidth : 0f);
        for (int i = 0; i < lines.Count; i++)
        {
            Vector2 m = Metrics.Measure(Canvas, lines[i], f);
            float x = HAlign == Align.Start ? Bounds.X : HAlign == Align.Center ? Bounds.X + (width - m.X) * 0.5f : Bounds.X + width - m.X;
            p.Text(lines[i], x, Bounds.Y + i * f * 1.2f, f, color);
        }
    }
}

/// <summary>A push button. Set <see cref="OnClick"/>, or pass the action to the constructor.</summary>
public class Button : Widget
{
    public string Text { get; set; } = "";
    public float FontSize { get; set; }
    /// <summary>Optional image drawn on the button (an asset name).</summary>
    public string Picture { get; set; } = "";
    public Vector4? Color { get; set; }
    public Vector4? TextColor { get; set; }
    public Action<Button>? OnClickButton { get; set; }
    public Action? OnClick { get; set; }
    public Button() { }
    public Button(string text, Action? onClick = null) { Text = text; OnClick = onClick; }
    protected internal override bool Interactive => true;
    protected override Vector2 ContentSize()
    {
        float f = Metrics.Font(FontSize);
        Vector2 m = Metrics.Measure(Canvas, Text, f);
        return new Vector2(m.X + 24f, MathF.Max(Ui.Theme.Row, m.Y + 10f));
    }
    /// <summary>Presses the button from code.</summary>
    public void Click() { if (Enabled) { OnClick?.Invoke(); OnClickButton?.Invoke(this); } }
    protected internal override void PointerUp(Vector2 pointer, bool inside) { if (inside) Click(); }
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        var baseColor = Color ?? t.Button;
        var c = !Enabled ? Metrics.Mul(baseColor, 0.6f) : IsPressed ? (Color.HasValue ? Metrics.Mul(baseColor, 0.75f) : t.ButtonPressed) : IsHovered ? (Color.HasValue ? Metrics.Mul(baseColor, 1.2f) : t.ButtonHover) : baseColor;
        p.Box(Bounds, c);
        p.Border(Bounds, IsFocused ? t.Accent : t.Border);
        if (Picture.Length > 0) p.Picture(Picture, 0, Bounds.Inset(4f), Vector4.One);
        p.TextIn(Bounds, Text, Metrics.Font(FontSize), Enabled ? (TextColor ?? t.Text) : t.TextDim);
    }
}

/// <summary>An image from the project's assets. An empty <see cref="Source"/> draws a cell of the built-in sprite sheet.</summary>
public class Image : Widget
{
    public string Source { get; set; } = "";
    public int Cell { get; set; }
    public Vector4 Tint { get; set; } = Vector4.One;
    public bool FlipX { get; set; }
    /// <summary>0 to 1: darkens the image from the top down, like a cooldown that is running out.</summary>
    public float Cooldown { get; set; }
    public Image() { }
    public Image(string source) { Source = source; }
    protected override Vector2 ContentSize() => new(64f, 64f);
    protected internal override void Render(Painter p)
    {
        p.Picture(Source, Cell, Bounds, Tint, FlipX);
        if (Cooldown > 0f)
        {
            float h = Bounds.H * Math.Clamp(Cooldown, 0f, 1f);
            p.Box(new Rect(Bounds.X, Bounds.Y, Bounds.W, h), new Vector4(0, 0, 0, 0.6f));
        }
    }
}

/// <summary>A bar that shows progress, health, loading and so on.</summary>
public class ProgressBar : Widget
{
    public float Value { get; set; }
    public float Min { get; set; }
    public float Max { get; set; } = 1f;
    public Vector4? FillColor { get; set; }
    public Vector4? BackColor { get; set; }
    /// <summary>Draws the value over the bar: a percentage for 0 to 1 ranges, the plain number otherwise.</summary>
    public bool ShowText { get; set; }
    /// <summary>Cut the bar into this many blocks (0 = solid).</summary>
    public int Segments { get; set; }
    /// <summary>Move toward new values smoothly instead of jumping.</summary>
    public bool Smooth { get; set; }
    public bool Vertical { get; set; }
    float _shown = float.NaN;
    /// <summary>0 to 1.</summary>
    public float Fraction => Max > Min ? Math.Clamp((Value - Min) / (Max - Min), 0f, 1f) : 0f;
    protected override Vector2 ContentSize() => Vertical ? new Vector2(20f, 160f) : new Vector2(200f, 20f);
    protected internal override void Tick(float dt)
    {
        float target = Fraction;
        if (!Smooth || float.IsNaN(_shown)) _shown = target;
        else _shown += (target - _shown) * MathF.Min(1f, dt * 10f);
    }
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        p.Box(Bounds, BackColor ?? t.PanelAlt);
        float f = float.IsNaN(_shown) ? Fraction : _shown;
        var r = Bounds.Inset(2f);
        var fill = FillColor ?? t.Accent;
        if (Segments > 1)
        {
            int on = (int)MathF.Ceiling(f * Segments - 0.001f);
            float gap = 2f;
            for (int i = 0; i < on; i++)
            {
                if (Vertical)
                {
                    float h = (r.H - gap * (Segments - 1)) / Segments;
                    p.Box(new Rect(r.X, r.Bottom - (i + 1) * h - i * gap, r.W, h), fill);
                }
                else
                {
                    float w = (r.W - gap * (Segments - 1)) / Segments;
                    p.Box(new Rect(r.X + i * (w + gap), r.Y, w, r.H), fill);
                }
            }
        }
        else if (Vertical) p.Box(new Rect(r.X, r.Bottom - r.H * f, r.W, r.H * f), fill);
        else p.Box(new Rect(r.X, r.Y, r.W * f, r.H), fill);
        p.Border(Bounds, t.Border);
        if (ShowText) p.TextIn(Bounds, Max == 1f && Min == 0f ? $"{(int)MathF.Round(Fraction * 100f)}%" : $"{Value:0.#}", Math.Min(Bounds.H - 4f, t.FontSize), t.Text);
    }
}

/// <summary>A draggable value between <see cref="Min"/> and <see cref="Max"/>.</summary>
public class Slider : Widget
{
    float _value;
    public float Min { get; set; }
    public float Max { get; set; } = 1f;
    public float Value { get => _value; set => SetValue(value, false); }
    /// <summary>Round to multiples of this (0 = free).</summary>
    public float Step { get; set; }
    public bool ShowValue { get; set; }
    public Vector4? FillColor { get; set; }
    public Action<float>? OnChanged { get; set; }
    protected internal override bool Interactive => true;
    protected override Vector2 ContentSize() => new(200f, 24f);
    void SetValue(float v, bool notify)
    {
        if (Step > 0f) v = MathF.Round((v - Min) / Step) * Step + Min;
        v = Math.Clamp(v, MathF.Min(Min, Max), MathF.Max(Min, Max));
        if (v == _value) return;
        _value = v;
        if (notify) OnChanged?.Invoke(v);
    }
    void FromPointer(Vector2 pt)
    {
        float t = Math.Clamp((pt.X - Bounds.X - 8f) / MathF.Max(1f, Bounds.W - 16f), 0f, 1f);
        SetValue(Min + (Max - Min) * t, true);
    }
    protected internal override void PointerDown(Vector2 pointer) => FromPointer(pointer);
    protected internal override void PointerDrag(Vector2 pointer) => FromPointer(pointer);
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        float frac = Max > Min ? (_value - Min) / (Max - Min) : 0f;
        var track = new Rect(Bounds.X + 8f, Bounds.Center.Y - 3f, Bounds.W - 16f, 6f);
        p.Box(track, t.PanelAlt);
        p.Box(new Rect(track.X, track.Y, track.W * frac, track.H), FillColor ?? t.Accent);
        var knob = new Rect(track.X + track.W * frac - 8f, Bounds.Center.Y - 10f, 16f, 20f);
        p.Box(knob, IsPressed ? t.ButtonPressed : IsHovered ? t.ButtonHover : t.Button);
        p.Border(knob, t.Border);
        if (ShowValue) p.TextIn(Bounds, $"{_value:0.##}", MathF.Min(14f, t.FontSize), t.Text, Align.End, Align.Start);
    }
}

public enum ToggleStyle { Checkbox, Radio, Switch }

/// <summary>A checkbox, radio button or switch. Toggles that share a <see cref="Group"/> behave like radio buttons.</summary>
public class Toggle : Widget
{
    bool _checked;
    public string Text { get; set; } = "";
    public float FontSize { get; set; }
    public ToggleStyle Style { get; set; } = ToggleStyle.Checkbox;
    /// <summary>Toggles on the same canvas with the same group name: turning one on turns the others off.</summary>
    public string Group { get; set; } = "";
    public bool Checked { get => _checked; set => Set(value, false); }
    public Action<bool>? OnChanged { get; set; }
    public Toggle() { }
    public Toggle(string text, bool isOn = false, Action<bool>? onChanged = null) { Text = text; _checked = isOn; OnChanged = onChanged; }
    protected internal override bool Interactive => true;
    protected override Vector2 ContentSize()
    {
        float f = Metrics.Font(FontSize);
        Vector2 m = Metrics.Measure(Canvas, Text, f);
        float box = Style == ToggleStyle.Switch ? 40f : 20f;
        return new Vector2(box + (Text.Length > 0 ? 8f + m.X : 0f), MathF.Max(22f, m.Y));
    }
    void Set(bool v, bool notify)
    {
        if (Group.Length > 0 && !v && _checked && notify) return;   // a radio group always keeps one choice
        if (v == _checked) return;
        _checked = v;
        if (v && Group.Length > 0 && Canvas != null)
            foreach (var other in Canvas.FindAll<Toggle>())
                if (other != this && other.Group == Group && other._checked) { other._checked = false; other.OnChanged?.Invoke(false); }
        if (notify) OnChanged?.Invoke(v);
    }
    protected internal override void PointerUp(Vector2 pointer, bool inside) { if (inside) Set(Group.Length > 0 ? true : !_checked, true); }
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        float f = Metrics.Font(FontSize);
        Vector4 on = Enabled ? t.Accent : Metrics.Mul(t.Accent, 0.5f);
        Vector4 off = IsHovered ? t.ButtonHover : t.Button;
        float cy = Bounds.Center.Y;
        float used;
        if (Style == ToggleStyle.Switch)
        {
            var track = new Rect(Bounds.X, cy - 10f, 40f, 20f);
            p.Box(track, _checked ? on : off);
            p.Border(track, t.Border);
            p.Box(new Rect(_checked ? track.Right - 18f : track.X + 2f, cy - 8f, 16f, 16f), t.Text);
            used = 40f;
        }
        else
        {
            var box = new Rect(Bounds.X, cy - 10f, 20f, 20f);
            p.Box(box, off);
            p.Border(box, IsFocused ? t.Accent : t.Border);
            if (_checked) p.Box(box.Inset(Style == ToggleStyle.Radio ? 6f : 4f), on);
            used = 20f;
        }
        p.Text(Text, Bounds.X + used + 8f, cy - Metrics.Measure(Canvas, Text, f).Y * 0.5f, f, Enabled ? t.Text : t.TextDim);
    }
}

/// <summary>A line of editable text. Click it to type; Enter submits, Escape leaves.</summary>
public class InputField : Widget
{
    string _text = "";
    int _caret;
    float _blink;
    public string Placeholder { get; set; } = "";
    public float FontSize { get; set; }
    public int MaxLength { get; set; } = 64;
    /// <summary>Show dots instead of the characters.</summary>
    public bool Password { get; set; }
    /// <summary>Accept only digits, '-' and '.'.</summary>
    public bool NumbersOnly { get; set; }
    public string Text
    {
        get => _text;
        set { _text = value ?? ""; _caret = Math.Min(_caret, _text.Length); }
    }
    public Action<string>? OnChanged { get; set; }
    public Action<string>? OnSubmit { get; set; }
    protected internal override bool Interactive => true;
    protected internal override bool Focusable => true;
    protected override Vector2 ContentSize() => new(220f, Ui.Theme.Row);
    protected internal override void PointerDown(Vector2 pointer)
    {
        // put the caret where it was clicked
        float f = Metrics.Font(FontSize);
        string shown = Shown();
        float x = pointer.X - Bounds.X - 8f;
        int best = shown.Length;
        for (int i = 0; i <= shown.Length; i++)
            if (Metrics.Measure(Canvas, shown[..i], f).X >= x) { best = i; break; }
        _caret = best;
        _blink = 0f;
    }
    string Shown() => Password ? new string('•', _text.Length) : _text;
    protected internal override void Tick(float dt) { _blink += dt; }
    protected internal override void TextInput(string typed, KeyPresses k)
    {
        bool changed = false;
        foreach (char ch in typed)
        {
            if (char.IsControl(ch) || _text.Length >= MaxLength) continue;
            if (NumbersOnly && !(char.IsDigit(ch) || ch == '-' || ch == '.')) continue;
            _text = _text.Insert(_caret++, ch.ToString());
            changed = true;
        }
        if (k.Backspace && _caret > 0) { _text = _text.Remove(--_caret, 1); changed = true; }
        if (k.Delete && _caret < _text.Length) { _text = _text.Remove(_caret, 1); changed = true; }
        if (k.Left && _caret > 0) _caret--;
        if (k.Right && _caret < _text.Length) _caret++;
        if (k.Home) _caret = 0;
        if (k.End) _caret = _text.Length;
        if (typed.Length > 0 || k.Backspace || k.Left || k.Right || k.Delete) _blink = 0f;
        if (changed) OnChanged?.Invoke(_text);
        if (k.Enter) OnSubmit?.Invoke(_text);
        if (k.Escape) Ui.Focus(null);
    }
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        float f = Metrics.Font(FontSize);
        p.Box(Bounds, t.PanelAlt);
        p.Border(Bounds, IsFocused ? t.Accent : t.Border);
        var inner = Bounds.Inset(1f);
        p.PushClip(inner);
        string shown = Shown();
        float h = Metrics.Measure(Canvas, "Ag", f).Y;
        float y = Bounds.Center.Y - h * 0.5f;
        float scroll = 0f;
        float caretX = Metrics.Measure(Canvas, shown[..Math.Min(_caret, shown.Length)], f).X;
        float room = Bounds.W - 16f;
        if (caretX > room) scroll = caretX - room;
        if (shown.Length == 0 && !IsFocused) p.Text(Placeholder, Bounds.X + 8f, y, f, t.TextDim);
        else p.Text(shown, Bounds.X + 8f - scroll, y, f, Enabled ? t.Text : t.TextDim);
        if (IsFocused && ((int)(_blink * 2f) % 2 == 0))
            p.Box(new Rect(Bounds.X + 8f + caretX - scroll, y, 1.5f, h), t.Text);
        p.PopClip();
    }
}

/// <summary>A number with – and + buttons.</summary>
public class Stepper : Widget
{
    float _value;
    readonly Label _label = new() { HAlign = Align.Center };
    public float Min { get; set; }
    public float Max { get; set; } = 100f;
    public float Step { get; set; } = 1f;
    public string Format { get; set; } = "0.##";
    public float Value { get => _value; set => Set(value, false); }
    public Action<float>? OnChanged { get; set; }
    protected internal override bool SaveChildren => false;
    public Stepper()
    {
        Layout = Layout.Horizontal; Spacing = 4f; ChildAlign = Align.Center;
        Add(new Button("-", () => Set(_value - Step, true)) { MinSize = new Vector2(30, 0) });
        _label.Size = new Vector2(64, 0);
        Add(_label);
        Add(new Button("+", () => Set(_value + Step, true)) { MinSize = new Vector2(30, 0) });
        Refresh();
    }
    void Set(float v, bool notify)
    {
        v = Math.Clamp(v, MathF.Min(Min, Max), MathF.Max(Min, Max));
        if (v == _value) return;
        _value = v; Refresh();
        if (notify) OnChanged?.Invoke(v);
    }
    void Refresh() => _label.Text = _value.ToString(Format);
}

/// <summary>A drop-down list of choices.</summary>
public class Dropdown : Widget
{
    int _selected = -1;
    public List<string> Options { get; set; } = [];
    public string Placeholder { get; set; } = "Select...";
    public float FontSize { get; set; }
    public bool IsOpen { get; private set; }
    public int SelectedIndex
    {
        get => _selected;
        set { if (value != _selected && value >= -1 && value < Options.Count) { _selected = value; } }
    }
    public string? SelectedText => _selected >= 0 && _selected < Options.Count ? Options[_selected] : null;
    public Action<int, string>? OnChanged { get; set; }
    protected internal override bool Interactive => true;
    protected override Vector2 ContentSize() => new(200f, Ui.Theme.Row);
    float RowH => MathF.Max(24f, Metrics.Font(FontSize) + 10f);
    Rect List => new(Bounds.X, Bounds.Bottom, Bounds.W, Options.Count * RowH);
    protected internal override bool HitOverlay(Vector2 pointer) => IsOpen && List.Contains(pointer);
    protected internal override void Tick(float dt)
    {
        if (IsOpen && Canvas != null && Native.MouseState(1, 1))
        {
            Vector2 pt = Ui.CanvasPointer(Canvas);
            if (!List.Contains(pt) && !Bounds.Contains(pt)) IsOpen = false;
        }
    }
    protected internal override void PointerDown(Vector2 pointer)
    {
        if (IsOpen && List.Contains(pointer))
        {
            int i = (int)((pointer.Y - Bounds.Bottom) / RowH);
            if (i >= 0 && i < Options.Count) { _selected = i; OnChanged?.Invoke(i, Options[i]); }
            IsOpen = false;
        }
        else IsOpen = !IsOpen;
    }
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        p.Box(Bounds, IsHovered ? t.ButtonHover : t.Button);
        p.Border(Bounds, IsOpen ? t.Accent : t.Border);
        float f = Metrics.Font(FontSize);
        string text = SelectedText ?? Placeholder;
        p.TextIn(Bounds.Inset(0f) with { X = Bounds.X + 8f, W = Bounds.W - 28f }, text, f, SelectedText == null ? t.TextDim : t.Text, Align.Start);
        p.TextIn(new Rect(Bounds.Right - 24f, Bounds.Y, 20f, Bounds.H), IsOpen ? "^" : "v", f, t.TextDim);
    }
    protected internal override void RenderOverlay(Painter p)
    {
        if (!IsOpen) return;
        var t = p.Theme;
        p.Layer += 400;
        var list = List;
        p.Box(list, t.PanelAlt);
        float f = Metrics.Font(FontSize);
        Vector2 pt = Canvas != null ? Ui.CanvasPointer(Canvas) : Vector2.Zero;
        for (int i = 0; i < Options.Count; i++)
        {
            var row = new Rect(list.X, list.Y + i * RowH, list.W, RowH);
            if (row.Contains(pt)) p.Box(row, t.ButtonHover);
            else if (i == _selected) p.Box(row, Metrics.Mul(t.Accent, 0.5f));
            p.Layer += 2;
            p.TextIn(new Rect(row.X + 8f, row.Y, row.W - 12f, row.H), Options[i], f, t.Text, Align.Start);
        }
        p.Border(list, t.Border);
    }
}

/// <summary>A scrolling list of rows; one can be selected.</summary>
public class ListBox : Widget
{
    float _scroll;
    int _selected = -1;
    public List<string> Items { get; set; } = [];
    public float FontSize { get; set; }
    public int SelectedIndex { get => _selected; set => _selected = Math.Clamp(value, -1, Items.Count - 1); }
    public string? SelectedText => _selected >= 0 && _selected < Items.Count ? Items[_selected] : null;
    public Action<int, string>? OnSelected { get; set; }
    public Action<int, string>? OnActivated { get; set; }
    double _lastClick; int _lastIndex = -1;
    protected internal override bool Interactive => true;
    protected override Vector2 ContentSize() => new(200f, 150f);
    float RowH => MathF.Max(24f, Metrics.Font(FontSize) + 10f);
    float MaxScroll => MathF.Max(0f, Items.Count * RowH - Bounds.H);
    protected internal override bool Scroll(float wheel)
    {
        if (MaxScroll <= 0f) return false;
        _scroll = Math.Clamp(_scroll - wheel * RowH * 2f, 0f, MaxScroll);
        return true;
    }
    protected internal override void PointerDown(Vector2 pointer)
    {
        int i = (int)((pointer.Y - Bounds.Y + _scroll) / RowH);
        if (i < 0 || i >= Items.Count) return;
        double now = Clock.UnscaledTotal;
        _selected = i;
        OnSelected?.Invoke(i, Items[i]);
        if (_lastIndex == i && now - _lastClick < 0.35) OnActivated?.Invoke(i, Items[i]);
        _lastIndex = i; _lastClick = now;
    }
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        p.Box(Bounds, t.PanelAlt);
        p.PushClip(Bounds);
        float f = Metrics.Font(FontSize);
        _scroll = Math.Clamp(_scroll, 0f, MaxScroll);
        Vector2 pt = Canvas != null ? Ui.CanvasPointer(Canvas) : Vector2.Zero;
        for (int i = 0; i < Items.Count; i++)
        {
            var row = new Rect(Bounds.X, Bounds.Y + i * RowH - _scroll, Bounds.W, RowH);
            if (row.Bottom < Bounds.Y || row.Y > Bounds.Bottom) continue;
            if (i == _selected) p.Box(row, Metrics.Mul(t.Accent, 0.7f));
            else if (IsHovered && row.Contains(pt)) p.Box(row, t.ButtonHover);
            p.TextIn(new Rect(row.X + 8f, row.Y, row.W - 12f, row.H), Items[i], f, t.Text, Align.Start);
        }
        if (MaxScroll > 0f)
        {
            float th = Bounds.H * Bounds.H / (Items.Count * RowH);
            p.Box(new Rect(Bounds.Right - 5f, Bounds.Y + (Bounds.H - th) * (_scroll / MaxScroll), 4f, th), t.Border);
        }
        p.PopClip();
        p.Border(Bounds, t.Border);
    }
}

/// <summary>A window onto content that is bigger than itself. Scrolls with the wheel or by dragging.</summary>
public class ScrollView : Widget
{
    float _scroll, _dragY, _dragStart;
    public Vector4? Fill { get; set; }
    public bool ShowBar { get; set; } = true;
    public float Scrolled { get => _scroll; set => _scroll = MathF.Max(0f, value); }
    public ScrollView() { Layout = Layout.Vertical; BlocksPointer = true; Size = new Vector2(300, 200); }
    protected internal override bool Interactive => true;
    protected internal override bool ClipsChildren => true;
    float Max => MathF.Max(0f, ContentExtent().Y - (Bounds.H - Padding * 2f));
    protected internal override Rect ChildArea(Rect inner)
    {
        float max = MathF.Max(0f, ContentExtent().Y - inner.H);
        _scroll = Math.Clamp(_scroll, 0f, max);
        return new Rect(inner.X, inner.Y - _scroll, max > 0f && ShowBar ? inner.W - 8f : inner.W, inner.H);
    }
    protected internal override bool Scroll(float wheel)
    {
        if (Max <= 0f) return false;
        _scroll = Math.Clamp(_scroll - wheel * 40f, 0f, Max);
        return true;
    }
    protected internal override void PointerDown(Vector2 pointer) { _dragY = pointer.Y; _dragStart = _scroll; }
    protected internal override void PointerDrag(Vector2 pointer) => _scroll = Math.Clamp(_dragStart - (pointer.Y - _dragY), 0f, Max);
    /// <summary>Scrolls so that a child is visible.</summary>
    public void ScrollTo(Widget child)
    {
        float top = child.Bounds.Y + _scroll - Bounds.Y - Padding, bottom = top + child.Bounds.H;
        if (top < _scroll) _scroll = top;
        else if (bottom > _scroll + Bounds.H - Padding * 2f) _scroll = bottom - (Bounds.H - Padding * 2f);
        _scroll = Math.Clamp(_scroll, 0f, Max);
    }
    protected internal override void Render(Painter p)
    {
        if (Fill is { W: > 0f } f) p.Box(Bounds, f);
    }
    protected internal override void BeginChildren(Painter p) => p.PushClip(Bounds);
    protected internal override void EndChildren(Painter p)
    {
        p.PopClip();
        if (ShowBar && Max > 0f)
        {
            float th = Bounds.H * Bounds.H / (Bounds.H + Max);
            p.Box(new Rect(Bounds.Right - 6f, Bounds.Y + (Bounds.H - th) * (_scroll / Max), 4f, th), p.Theme.Border);
        }
    }
}

/// <summary>Pages with a row of tabs on top. Add pages with <see cref="AddTab"/>.</summary>
public class TabView : Widget
{
    int _selected;
    public List<string> Titles { get; set; } = [];
    public float FontSize { get; set; }
    public Action<int>? OnChanged { get; set; }
    public int SelectedIndex
    {
        get => _selected;
        set { _selected = Math.Clamp(value, 0, Math.Max(0, Children.Count - 1)); Apply(); }
    }
    public TabView() { BlocksPointer = true; Size = new Vector2(400, 260); }
    float HeaderH => MathF.Max(Ui.Theme.Row, Metrics.Font(FontSize) + 12f);
    protected internal override bool Interactive => true;
    protected internal override Rect ChildArea(Rect inner) => new(inner.X, inner.Y + HeaderH, inner.W, MathF.Max(0f, inner.H - HeaderH));
    /// <summary>Adds a page and returns it. Put widgets inside the page.</summary>
    public Panel AddTab(string title)
    {
        var page = new Panel { Anchor = Anchor.Stretch, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false, Padding = 8f, Layout = Layout.Vertical };
        Titles.Add(title);
        Add(page);
        Apply();
        return page;
    }
    void Apply()
    {
        for (int i = 0; i < Children.Count; i++) Children[i].Visible = i == _selected;
    }
    protected internal override void Tick(float dt) => Apply();
    float TabW(int i) => Metrics.Measure(Canvas, Titles[i], Metrics.Font(FontSize)).X + 28f;
    protected internal override void PointerUp(Vector2 pointer, bool inside)
    {
        if (!inside || pointer.Y > Bounds.Y + HeaderH) return;
        float x = Bounds.X;
        for (int i = 0; i < Titles.Count; i++)
        {
            float w = TabW(i);
            if (pointer.X >= x && pointer.X < x + w) { if (i != _selected) { SelectedIndex = i; OnChanged?.Invoke(i); } return; }
            x += w + 2f;
        }
    }
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        p.Box(new Rect(Bounds.X, Bounds.Y + HeaderH, Bounds.W, Bounds.H - HeaderH), t.Panel);
        float x = Bounds.X;
        Vector2 pt = Canvas != null ? Ui.CanvasPointer(Canvas) : Vector2.Zero;
        for (int i = 0; i < Titles.Count; i++)
        {
            float w = TabW(i);
            var r = new Rect(x, Bounds.Y, w, HeaderH);
            p.Box(r, i == _selected ? t.Panel : r.Contains(pt) && IsHovered ? t.ButtonHover : t.Button);
            if (i == _selected) p.Box(new Rect(r.X, r.Y, r.W, 3f), t.Accent);
            p.TextIn(r, Titles[i], Metrics.Font(FontSize), i == _selected ? t.Text : t.TextDim);
            x += w + 2f;
        }
        p.Border(new Rect(Bounds.X, Bounds.Y + HeaderH, Bounds.W, Bounds.H - HeaderH), t.Border);
    }
}

/// <summary>A thin line that divides a layout.</summary>
public class Separator : Widget
{
    public bool Vertical { get; set; }
    public float Thickness { get; set; } = 1f;
    public Vector4? Color { get; set; }
    public Separator() { Anchor = Anchor.Stretch; }
    protected override Vector2 ContentSize() => Vertical ? new Vector2(Thickness, 0f) : new Vector2(0f, Thickness);
    protected internal override void Render(Painter p) => p.Box(Bounds, Color ?? p.Theme.Border);
}

/// <summary>Empty room in a layout.</summary>
public class Spacer : Widget
{
    public Spacer() { }
    public Spacer(float w, float h) { Size = new Vector2(w, h); }
}

/// <summary>An on-screen stick for touch input. <see cref="Value"/> goes from -1 to 1 on each axis (y up).</summary>
public class Joystick : Widget
{
    Vector2 _stick;
    public Vector2 Value => _stick;
    public Action<Vector2>? OnChanged { get; set; }
    protected internal override bool Interactive => true;
    protected override Vector2 ContentSize() => new(140f, 140f);
    void FromPointer(Vector2 pt)
    {
        float radius = MathF.Min(Bounds.W, Bounds.H) * 0.5f;
        Vector2 d = (pt - Bounds.Center) / MathF.Max(1f, radius);
        d.Y = -d.Y;
        if (d.Length() > 1f) d = Vector2.Normalize(d);
        _stick = d;
        OnChanged?.Invoke(d);
    }
    protected internal override void PointerDown(Vector2 pointer) => FromPointer(pointer);
    protected internal override void PointerDrag(Vector2 pointer) => FromPointer(pointer);
    protected internal override void PointerUp(Vector2 pointer, bool inside) { _stick = Vector2.Zero; OnChanged?.Invoke(_stick); }
    protected internal override void Render(Painter p)
    {
        var t = p.Theme;
        float radius = MathF.Min(Bounds.W, Bounds.H) * 0.5f;
        Vector2 c = Bounds.Center;
        p.Box(new Rect(c.X - radius, c.Y - radius, radius * 2f, radius * 2f), Metrics.Mul(t.Panel, 1f));
        p.Border(new Rect(c.X - radius, c.Y - radius, radius * 2f, radius * 2f), t.Border);
        Vector2 k = c + new Vector2(_stick.X, -_stick.Y) * radius * 0.6f;
        float kr = radius * 0.35f;
        p.Box(new Rect(k.X - kr, k.Y - kr, kr * 2f, kr * 2f), IsPressed ? t.Accent : t.Button);
    }
}
