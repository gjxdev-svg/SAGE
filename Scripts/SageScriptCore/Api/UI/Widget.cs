using System.Numerics;

namespace Sage.UI;

/// <summary>Where a widget sits inside its parent.</summary>
public enum Anchor { TopLeft, Top, TopRight, Left, Center, Right, BottomLeft, Bottom, BottomRight, Stretch }

/// <summary>How a widget arranges its children.</summary>
public enum Layout
{
    /// <summary>Children place themselves with their own Anchor and Offset.</summary>
    None,
    /// <summary>Children stack from top to bottom.</summary>
    Vertical,
    /// <summary>Children line up from left to right.</summary>
    Horizontal,
    /// <summary>Children fill rows of <see cref="Widget.GridColumns"/> cells.</summary>
    Grid
}

/// <summary>Horizontal placement of text, or of children across a layout.</summary>
public enum Align { Start, Center, End }

/// <summary>A rectangle in UI units: (0, 0) is the top-left corner of the screen and y grows downward.</summary>
public readonly record struct Rect(float X, float Y, float W, float H)
{
    public float Right => X + W;
    public float Bottom => Y + H;
    public Vector2 Center => new(X + W * 0.5f, Y + H * 0.5f);
    public bool Contains(Vector2 p) => p.X >= X && p.X < X + W && p.Y >= Y && p.Y < Y + H;
    public Rect Inset(float amount) => new(X + amount, Y + amount, MathF.Max(0f, W - amount * 2f), MathF.Max(0f, H - amount * 2f));
}

/// <summary>
/// The base of everything on a <see cref="Canvas"/>. A widget has a place (anchor, offset, size), can hold children,
/// and can arrange them in a row, a column or a grid.
/// <code>var box = canvas.Add(new Panel { Anchor = Anchor.TopRight, Offset = new(-16, 16), Size = new(240, 0), Layout = Layout.Vertical, Spacing = 8, Padding = 12 });
/// box.Add(new Label("Score"));
/// box.Add(new Button("Pause", () =&gt; Pause()));</code>
/// A size of 0 on an axis means "fit the content" (or, in a layout, "use the natural size").
/// </summary>
public class Widget
{
    // ---- identity and tree ----
    public string Name { get; set; } = "";
    /// <summary>The class name of a <see cref="UiScript"/> to run on this widget (set in the UI editor; used when the canvas is loaded).</summary>
    public string Script { get; set; } = "";
    internal UiScript? ScriptInstance;
    public Widget? Parent { get; internal set; }
    public Canvas? Canvas { get; internal set; }
    readonly List<Widget> _children = [];
    public IReadOnlyList<Widget> Children => _children;
    /// <summary>Free slot for the owner of the widget, e.g. the object it represents.</summary>
    public object? Tag { get; set; }

    // ---- place ----
    public Anchor Anchor { get; set; } = Anchor.TopLeft;
    /// <summary>Distance from the anchor. With <see cref="UI.Anchor.Stretch"/> it is the gap to the parent's edges.</summary>
    public Vector2 Offset { get; set; }
    /// <summary>Width and height in UI units. 0 on an axis: fit the content.</summary>
    public Vector2 Size { get; set; }
    public Vector2 MinSize { get; set; }
    public Vector2 MaxSize { get; set; }

    // ---- arrangement of the children ----
    public Layout Layout { get; set; } = Layout.None;
    public float Spacing { get; set; } = 6f;
    public float Padding { get; set; }
    public int GridColumns { get; set; } = 2;
    /// <summary>How children line up across the layout direction.</summary>
    public Align ChildAlign { get; set; } = Align.Start;

    // ---- state ----
    public bool Visible { get; set; } = true;
    /// <summary>An interactable widget reacts to the pointer. Off: it draws dimmed and ignores clicks.</summary>
    public bool Enabled { get; set; } = true;
    /// <summary>0 invisible, 1 solid. Multiplies into the children.</summary>
    public float Opacity { get; set; } = 1f;
    /// <summary>Drawn above widgets with a lower value (inside the canvas).</summary>
    public int Order { get; set; }
    public string Tooltip { get; set; } = "";
    /// <summary>A panel normally stops the pointer from reaching the game behind it.</summary>
    public bool BlocksPointer { get; set; }

    // ---- computed each frame ----
    /// <summary>Where the widget is on screen this frame, in UI units.</summary>
    public Rect Bounds { get; internal set; }
    public bool IsHovered => Ui.Hovered == this;
    public bool IsPressed => Ui.Pressed == this;
    public bool IsFocused => Ui.Focused == this;

    // ---- events ----
    public Action<Widget>? OnHoverEnter { get; set; }
    public Action<Widget>? OnHoverExit { get; set; }
    public Action<Widget>? OnPress { get; set; }
    public Action<Widget>? OnRelease { get; set; }

    internal float FadeFrom, FadeTo, FadeTime, FadeDuration = -1f;

    // ---- building the tree ----
    public T Add<T>(T child) where T : Widget
    {
        child.Parent?._children.Remove(child);
        child.Parent = this;
        _children.Add(child);
        child.AttachTo(Canvas);
        return child;
    }

    public bool Remove(Widget child)
    {
        if (!_children.Remove(child)) return false;
        child.Parent = null;
        child.AttachTo(null);
        return true;
    }

    public void Clear()
    {
        foreach (var c in _children) { c.Parent = null; c.AttachTo(null); }
        _children.Clear();
    }

    /// <summary>Takes the widget off its parent and canvas.</summary>
    public void Destroy() => Parent?.Remove(this);

    internal void AttachTo(Canvas? canvas)
    {
        Canvas = canvas;
        foreach (var c in _children) c.AttachTo(canvas);
    }

    /// <summary>First widget with this name in this widget's subtree, or null.</summary>
    public Widget? Find(string name)
    {
        if (Name == name) return this;
        foreach (var c in _children) { var f = c.Find(name); if (f != null) return f; }
        return null;
    }

    public T? Find<T>(string name) where T : Widget => Find(name) as T;

    public IEnumerable<T> FindAll<T>() where T : Widget
    {
        if (this is T self) yield return self;
        foreach (var c in _children)
            foreach (var f in c.FindAll<T>()) yield return f;
    }

    // ---- fluent helpers, so a widget can be set up in one line ----
    public T At<T>(Anchor anchor, float x = 0f, float y = 0f) where T : Widget { Anchor = anchor; Offset = new Vector2(x, y); return (T)this; }
    public T Sized<T>(float w, float h) where T : Widget { Size = new Vector2(w, h); return (T)this; }
    public T Named<T>(string name) where T : Widget { Name = name; return (T)this; }

    /// <summary>Fades the widget to a new opacity over some seconds.</summary>
    public void FadeToOpacity(float target, float seconds)
    {
        FadeFrom = Opacity; FadeTo = target; FadeTime = 0f; FadeDuration = MathF.Max(0.0001f, seconds);
    }

    // ---- what a widget does: overridden by the concrete widgets ----
    /// <summary>Natural size for layouts and for sizes left at 0.</summary>
    protected virtual Vector2 ContentSize() => Vector2.Zero;
    /// <summary>Draws the widget itself (children are drawn afterwards).</summary>
    protected internal virtual void Render(Painter p) { }
    /// <summary>Per-frame behavior, called before drawing.</summary>
    protected internal virtual void Tick(float dt) { }
    /// <summary>True when the pointer should interact with this widget (buttons, sliders...).</summary>
    protected internal virtual bool Interactive => false;
    /// <summary>Draws things that must be above everything (open dropdown lists).</summary>
    protected internal virtual void RenderOverlay(Painter p) { }
    /// <summary>Lets an open popup take the pointer from widgets below it.</summary>
    protected internal virtual bool HitOverlay(Vector2 pointer) => false;

    // ---- pointer and keyboard input: overridden by widgets that react ----
    protected internal virtual void PointerDown(Vector2 pointer) { }
    protected internal virtual void PointerDrag(Vector2 pointer) { }
    protected internal virtual void PointerUp(Vector2 pointer, bool inside) { }
    /// <summary>Mouse wheel over the widget. Return true when it was used.</summary>
    protected internal virtual bool Scroll(float wheel) => false;
    protected internal virtual void FocusChanged(bool focused) { }
    /// <summary>Typed characters and editing keys while the widget has focus.</summary>
    protected internal virtual void TextInput(string typed, KeyPresses keys) { }
    /// <summary>True for widgets that can take keyboard focus.</summary>
    protected internal virtual bool Focusable => false;

    /// <summary>The area the children are laid out in; scroll views and tab views change it.</summary>
    protected internal virtual Rect ChildArea(Rect inner) => inner;
    /// <summary>When true, children outside the widget's bounds neither draw nor take the pointer.</summary>
    protected internal virtual bool ClipsChildren => false;
    protected internal virtual void BeginChildren(Painter p) { }
    protected internal virtual void EndChildren(Painter p) { }
    /// <summary>False for widgets that build their own children (so saving does not duplicate them).</summary>
    protected internal virtual bool SaveChildren => true;
    /// <summary>Size of the laid-out children, used by scroll views.</summary>
    internal Vector2 ContentExtent() => Layout == Layout.None ? FreeChildrenExtent() : ChildrenExtent();

    // ---- layout ----
    /// <summary>The size the widget wants, with children and layout taken into account.</summary>
    public Vector2 Preferred()
    {
        Vector2 size = Size;
        if (size.X <= 0f || size.Y <= 0f)
        {
            Vector2 content = ContentSize();
            if (_children.Count > 0 && Layout != Layout.None) content = Vector2.Max(content, ChildrenExtent());
            else if (_children.Count > 0) content = Vector2.Max(content, FreeChildrenExtent());
            if (size.X <= 0f) size.X = content.X + (Layout != Layout.None || _children.Count > 0 ? Padding * 2f : 0f);
            if (size.Y <= 0f) size.Y = content.Y + (Layout != Layout.None || _children.Count > 0 ? Padding * 2f : 0f);
        }
        if (MinSize.X > 0f) size.X = MathF.Max(size.X, MinSize.X);
        if (MinSize.Y > 0f) size.Y = MathF.Max(size.Y, MinSize.Y);
        if (MaxSize.X > 0f) size.X = MathF.Min(size.X, MaxSize.X);
        if (MaxSize.Y > 0f) size.Y = MathF.Min(size.Y, MaxSize.Y);
        return size;
    }

    Vector2 FreeChildrenExtent()
    {
        Vector2 extent = Vector2.Zero;
        foreach (var c in _children)
        {
            if (!c.Visible || c.Anchor == Anchor.Stretch) continue;
            Vector2 s = c.Preferred();
            extent = Vector2.Max(extent, new Vector2(MathF.Max(0f, c.Offset.X) + s.X, MathF.Max(0f, c.Offset.Y) + s.Y));
        }
        return extent;
    }

    Vector2 ChildrenExtent()
    {
        float w = 0f, h = 0f; int count = 0;
        if (Layout == Layout.Grid)
        {
            int cols = Math.Max(1, GridColumns);
            var (cw, ch) = GridCell();
            int visible = _children.Count(c => c.Visible);
            int rows = (visible + cols - 1) / cols;
            return new Vector2(cols * cw + Math.Max(0, cols - 1) * Spacing, rows * ch + Math.Max(0, rows - 1) * Spacing);
        }
        foreach (var c in _children)
        {
            if (!c.Visible) continue;
            Vector2 s = c.Preferred();
            if (Layout == Layout.Vertical) { w = MathF.Max(w, s.X); h += s.Y; }
            else { w += s.X; h = MathF.Max(h, s.Y); }
            count++;
        }
        float gaps = Math.Max(0, count - 1) * Spacing;
        return Layout == Layout.Vertical ? new Vector2(w, h + gaps) : new Vector2(w + gaps, h);
    }

    (float, float) GridCell()
    {
        float cw = 0f, ch = 0f;
        foreach (var c in _children) { if (!c.Visible) continue; var s = c.Preferred(); cw = MathF.Max(cw, s.X); ch = MathF.Max(ch, s.Y); }
        return (cw, ch);
    }

    /// <summary>Places this widget inside <paramref name="area"/> (used for children with no layout) and then its children.</summary>
    internal void Arrange(Rect area)
    {
        Bounds = area;
        Rect inner = ChildArea(area.Inset(Padding));
        if (_children.Count == 0) return;

        if (Layout == Layout.None)
        {
            foreach (var c in _children)
                if (c.Visible) c.Arrange(PlaceFree(c, inner));
            return;
        }

        float x = inner.X, y = inner.Y;
        if (Layout == Layout.Grid)
        {
            int cols = Math.Max(1, GridColumns);
            var (cw, ch) = GridCell();
            int i = 0;
            foreach (var c in _children)
            {
                if (!c.Visible) continue;
                float cx = inner.X + (i % cols) * (cw + Spacing);
                float cy = inner.Y + (i / cols) * (ch + Spacing);
                c.Arrange(new Rect(cx, cy, cw, ch));
                i++;
            }
            return;
        }

        foreach (var c in _children)
        {
            if (!c.Visible) continue;
            Vector2 s = c.Preferred();
            if (Layout == Layout.Vertical)
            {
                float w = c.Anchor == Anchor.Stretch ? inner.W : s.X;
                float cx = ChildAlign == Align.Center ? inner.X + (inner.W - w) * 0.5f : ChildAlign == Align.End ? inner.Right - w : inner.X;
                c.Arrange(new Rect(cx, y, w, s.Y));
                y += s.Y + Spacing;
            }
            else
            {
                float h = c.Anchor == Anchor.Stretch ? inner.H : s.Y;
                float cy = ChildAlign == Align.Center ? inner.Y + (inner.H - h) * 0.5f : ChildAlign == Align.End ? inner.Bottom - h : inner.Y;
                c.Arrange(new Rect(x, cy, s.X, h));
                x += s.X + Spacing;
            }
        }
    }

    static Rect PlaceFree(Widget c, Rect parent)
    {
        if (c.Anchor == Anchor.Stretch)
            return new Rect(parent.X + c.Offset.X, parent.Y + c.Offset.Y, MathF.Max(0f, parent.W - c.Offset.X * 2f), MathF.Max(0f, parent.H - c.Offset.Y * 2f));
        Vector2 s = c.Preferred();
        float ax = c.Anchor switch { Anchor.TopLeft or Anchor.Left or Anchor.BottomLeft => 0f, Anchor.Top or Anchor.Center or Anchor.Bottom => 0.5f, _ => 1f };
        float ay = c.Anchor switch { Anchor.TopLeft or Anchor.Top or Anchor.TopRight => 0f, Anchor.Left or Anchor.Center or Anchor.Right => 0.5f, _ => 1f };
        return new Rect(parent.X + parent.W * ax - s.X * ax + c.Offset.X, parent.Y + parent.H * ay - s.Y * ay + c.Offset.Y, s.X, s.Y);
    }

    // ---- walking the tree (used by the canvas) ----
    internal void TickAll(float dt)
    {
        if (FadeDuration > 0f)
        {
            FadeTime += dt;
            float t = MathF.Min(1f, FadeTime / FadeDuration);
            Opacity = FadeFrom + (FadeTo - FadeFrom) * t;
            if (t >= 1f) FadeDuration = -1f;
        }
        Tick(dt);
        if (ScriptInstance != null)
        {
            try { ScriptInstance.OnUpdate(dt); }
            catch (Exception e) { Api.PrintError($"UI: {ScriptInstance.GetType().Name}.OnUpdate on '{Name}': {e.Message}"); ScriptInstance = null; }
        }
        for (int i = 0; i < _children.Count; i++) _children[i].TickAll(dt);
    }

    internal void RenderAll(Painter p, float parentOpacity)
    {
        if (!Visible) return;
        float saved = p.Opacity;
        p.Opacity = parentOpacity * Opacity;
        if (p.Opacity > 0.001f)
        {
            p.Layer += 2;
            Render(p);
            BeginChildren(p);
            var kids = _children.Count > 1 && _children.Any(c => c.Order != 0) ? _children.OrderBy(c => c.Order).ToList() : null;
            foreach (var c in kids ?? (IEnumerable<Widget>)_children) c.RenderAll(p, p.Opacity);
            EndChildren(p);
        }
        p.Opacity = saved;
    }

    internal void RenderOverlays(Painter p, float parentOpacity)
    {
        if (!Visible) return;
        float saved = p.Opacity;
        p.Opacity = parentOpacity * Opacity;
        RenderOverlay(p);
        foreach (var c in _children) c.RenderOverlays(p, p.Opacity);
        p.Opacity = saved;
    }

    /// <summary>Finds the top-most interactive widget under the pointer (later children are on top).</summary>
    internal Widget? HitTest(Vector2 pointer, bool parentEnabled)
    {
        if (!Visible || Opacity <= 0.001f) return null;
        bool enabled = parentEnabled && Enabled;
        var kids = _children.Count > 1 && _children.Any(c => c.Order != 0) ? _children.OrderBy(c => c.Order).ToList() : _children;
        if (ClipsChildren && !Bounds.Contains(pointer)) kids = [];
        for (int i = kids.Count - 1; i >= 0; i--)
        {
            var hit = kids[i].HitTest(pointer, enabled);
            if (hit != null) return hit;
        }
        if (!Bounds.Contains(pointer)) return null;
        if (Interactive && enabled) return this;
        if (BlocksPointer) return this;
        return null;
    }
}
