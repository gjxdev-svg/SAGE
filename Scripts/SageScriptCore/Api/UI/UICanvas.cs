namespace Sage.UI;

/// <summary>
/// Shows a UI screen (a .ui file made in the UI Editor) while the game runs.
/// Put an object with this script in the Hierarchy (Create > UI > Canvas) and pick the screen in the Inspector.
/// The screen is drawn while the object is active and is removed when the object is destroyed.
/// </summary>
public sealed class UICanvas : Script
{
    [AssetFile("UI", ".ui")] [Tooltip("The UI screen to show (made in the UI Editor)")]
    public string Canvas = "";

    [Tooltip("Untick to hide the screen without removing it")]
    public bool Visible = true;

    [Tooltip("Screens with a higher number are drawn in front")]
    public int SortOrder = 0;

    Sage.UI.Canvas? _canvas;
    bool _on;
    bool _fromCode;

    /// <summary>The loaded screen, so other scripts can reach its widgets: Self.GetScript&lt;UICanvas&gt;().Screen.</summary>
    public Sage.UI.Canvas? Screen => _canvas;

    void Start()
    {
        _on = true;
        // A canvas that code made has its own object (made by Canvas.Create): this script just stands for it.
        if (Sage.UI.Canvas.ForObject(Self.Id) is { } made) { _canvas = made; _fromCode = true; Visible = made.Visible; SortOrder = made.SortOrder; return; }
        if (string.IsNullOrWhiteSpace(Canvas)) { Api.PrintWarning("UI Canvas object has no screen chosen. Pick one in the Inspector."); return; }
        _canvas = Sage.UI.Canvas.LoadFor(Self.Id, Canvas, SortOrder);
    }

    void OnEnable() { _on = true; Apply(); }
    void OnDisable() { _on = false; Apply(); }
    void Update() => Apply();

    void Apply()
    {
        if (_canvas is null) return;
        if (_fromCode) { Visible = _canvas.Visible; SortOrder = _canvas.SortOrder; return; }   // code is in charge of this one; just show its state
        _canvas.Visible = _on && Visible;
        _canvas.SortOrder = SortOrder;
    }

    void End()
    {
        _canvas?.Destroy();
        _canvas = null;
    }
}
