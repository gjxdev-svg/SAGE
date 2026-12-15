using System.Numerics;
using Sage.Interop;

namespace Sage.UI;

/// <summary>How a canvas converts UI units to screen pixels.</summary>
public enum ScaleMode
{
    /// <summary>One UI unit is one point of the screen (pixel density is applied). Multiplied by <see cref="Canvas.Scale"/>.</summary>
    ConstantPoints,
    /// <summary>The canvas is always <see cref="Canvas.ReferenceHeight"/> units tall, whatever the screen size.</summary>
    ReferenceHeight
}

/// <summary>
/// The container for a screen of widgets. Create one from a script, find one by name, or load one from a .ui asset.
/// <code>var hud = Canvas.Create("Hud");
/// hud.Add(new Label("Score: 0") { Name = "score", Anchor = Anchor.TopLeft, Offset = new(16, 16) });
/// // later:
/// Canvas.Find("Hud")!.FindWidget&lt;Label&gt;("score")!.Text = "Score: 10";</code>
/// Canvases live until you call <see cref="Destroy"/> (or the game stops).
/// </summary>
public sealed class Canvas
{
    static readonly List<Canvas> s_all = [];
    static readonly Dictionary<string, Canvas> s_byName = new(StringComparer.OrdinalIgnoreCase);

    public string Name { get; }
    /// <summary>Canvases with a higher value are in front and get the pointer first.</summary>
    public int SortOrder { get; set; }
    public bool Visible { get; set; } = true;
    public float Opacity { get; set; } = 1f;
    public ScaleMode ScaleMode { get; set; } = ScaleMode.ConstantPoints;
    public float Scale { get; set; } = 1f;
    public float ReferenceHeight { get; set; } = 720f;
    /// <summary>The root of the widget tree. It always fills the screen.</summary>
    public Widget Root { get; }

    /// <summary>Width and height in UI units, valid after the first frame.</summary>
    public Vector2 Size { get; internal set; }
    internal float PixelScale = 1f;

    Canvas(string name)
    {
        Name = name;
        Root = new Widget { Name = "Root", Canvas = this };
        Root.AttachTo(this);
    }

    // ---- registry ----
    /// <summary>All live canvases, back to front.</summary>
    public static IReadOnlyList<Canvas> All => s_all;

    /// <summary>Makes a canvas. An existing canvas with the same name is replaced.</summary>
    public static Canvas Create(string name, int sortOrder = 0)
    {
        if (s_byName.TryGetValue(name, out var old)) old.Destroy();
        var c = new Canvas(name) { SortOrder = sortOrder };
        // Every canvas is an object in the Hierarchy while the game runs (that is what a UI Canvas object is). One made from
        // code gets its own; one made by a UI Canvas object already has it.
        if (s_owner != 0) c.Adopt(s_owner, false); else c.MakeObject();
        s_all.Add(c);
        s_byName[name] = c;
        s_all.Sort((a, b) => a.SortOrder.CompareTo(b.SortOrder));
        return c;
    }

    // ---- the object that stands for this canvas in the Hierarchy ----
    static readonly Dictionary<ulong, Canvas> s_byObject = [];
    static ulong s_owner;
    internal ulong ObjectId;
    bool _ownsObject;

    internal static Canvas? ForObject(ulong id) => s_byObject.GetValueOrDefault(id);

    void MakeObject()
    {
        ulong id = Native.CreateSprite(Name, default, new Vector2(1f, 1f), 0, 0);   // an object; its sprite is not wanted
        if (id == 0) return;
        Native.RemoveComponent(id, "Sprite");
        Native.AddScript(id, "UICanvas");
        Adopt(id, true);
    }

    void Adopt(ulong id, bool owns)
    {
        ObjectId = id; _ownsObject = owns;
        s_byObject[id] = this;
    }

    /// <summary>Loads a screen on behalf of an object that is already in the Hierarchy (no second object is made).</summary>
    internal static Canvas? LoadFor(ulong owner, string assetName, int sortOrder)
    {
        s_owner = owner;
        try { return Load(assetName, sortOrder); }
        finally { s_owner = 0; }
    }

    public static Canvas? Find(string name) => s_byName.GetValueOrDefault(name);

    /// <summary>The canvas with this name, made first if it does not exist.</summary>
    public static Canvas GetOrCreate(string name, int sortOrder = 0) => Find(name) ?? Create(name, sortOrder);

    public static void DestroyAll()
    {
        foreach (var c in s_all.ToArray()) c.Destroy();
    }

    public void Destroy()
    {
        s_all.Remove(this);
        if (ObjectId != 0)
        {
            s_byObject.Remove(ObjectId);
            if (_ownsObject) Native.Destroy(ObjectId);
            ObjectId = 0;
        }
        if (s_byName.TryGetValue(Name, out var c) && c == this) s_byName.Remove(Name);
        Root.Clear();
        if (Ui.Focused?.Canvas == this) Ui.Focused = null;
    }

    // ---- building ----
    public T Add<T>(T widget) where T : Widget => Root.Add(widget);
    /// <summary>First widget with this name anywhere on the canvas.</summary>
    public Widget? FindWidget(string widgetName) => Root.Find(widgetName);
    public T? FindWidget<T>(string widgetName) where T : Widget => Root.Find<T>(widgetName);
    public IEnumerable<T> FindAll<T>() where T : Widget => Root.FindAll<T>();
    public void Clear() => Root.Clear();

    public void Show() => Visible = true;
    public void Hide() => Visible = false;

    /// <summary>Fades the whole canvas in or out.</summary>
    public void FadeTo(float opacity, float seconds) => Root.FadeToOpacity(opacity, seconds);

    // ---- frame ----
    internal void Update(float screenW, float screenH, float density, float dt)
    {
        PixelScale = ScaleMode == ScaleMode.ReferenceHeight ? screenH / MathF.Max(1f, ReferenceHeight) : density * Scale;
        PixelScale = MathF.Max(0.01f, PixelScale);
        Size = new Vector2(screenW / PixelScale, screenH / PixelScale);
        Root.TickAll(dt);
        Root.Arrange(new Rect(0, 0, Size.X, Size.Y));
    }

    internal void Draw(Painter p, float screenH, int layerBase)
    {
        p.Scale = PixelScale;
        p.ScreenH = screenH;
        p.Layer = layerBase;
        p.ResetClip();
        Root.RenderAll(p, Opacity);
        p.ResetClip();
        Root.RenderOverlays(p, Opacity);
    }

    // ---- saving and loading ----
    /// <summary>The canvas and all its widgets as JSON (what a .ui asset holds).</summary>
    public string ToJson() => UiJson.Write(this);

    /// <summary>Writes the canvas as a .ui asset in the project's Assets/UI folder.</summary>
    public bool Save(string assetName = "")
    {
        string name = string.IsNullOrEmpty(assetName) ? Name : assetName;
        return AssetStore.WriteText("UI/" + (name.EndsWith(".ui", StringComparison.OrdinalIgnoreCase) ? name : name + ".ui"), ToJson());
    }

    /// <summary>Builds a canvas from a .ui asset (Assets/UI/Name.ui). Returns null and logs when it is missing or broken.</summary>
    public static Canvas? Load(string assetName, int sortOrder = 0)
    {
        string file = "UI/" + (assetName.EndsWith(".ui", StringComparison.OrdinalIgnoreCase) ? assetName : assetName + ".ui");
        string? text = AssetStore.ReadText(file);
        if (text == null) { Api.PrintWarning($"UI: '{file}' was not found in the project assets."); return null; }
        return FromJson(text, sortOrder);
    }

    /// <summary>Builds a canvas from JSON text.</summary>
    public static Canvas? FromJson(string json, int sortOrder = 0)
    {
        try { return UiJson.Read(json, sortOrder); }
        catch (Exception e) { Api.PrintError($"UI: could not read canvas: {e.Message}"); return null; }
    }
}
