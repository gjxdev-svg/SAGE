namespace Sage.UI;

/// <summary>
/// A script that belongs to one widget, set in the UI editor (Script field in the Inspector). It is created when the
/// canvas is loaded with <see cref="Canvas.Load"/>, and lives as long as the widget.
/// <code>public class PlayButton : UiScript
/// {
///     public override void OnStart()
///     {
///         if (Widget is Button b) b.OnClick = () => Print("Play pressed");
///     }
/// }</code>
/// </summary>
public abstract class UiScript
{
    /// <summary>The widget this script is attached to.</summary>
    public Widget Widget { get; internal set; } = null!;
    /// <summary>The canvas the widget is on.</summary>
    public Canvas Canvas => Widget.Canvas!;

    /// <summary>Once, after the whole canvas is built (every widget can be found by name).</summary>
    public virtual void OnStart() { }
    /// <summary>Every frame while the canvas exists.</summary>
    public virtual void OnUpdate(float dt) { }

    /// <summary>A widget anywhere on the same canvas, by name.</summary>
    protected T? Find<T>(string name) where T : Widget => Canvas.FindWidget<T>(name);
    protected Widget? Find(string name) => Canvas.FindWidget(name);

    // ---- creating them ----
    static Dictionary<string, Type>? s_types;
    internal static void ResetTypes() => s_types = null;

    static Type? FindType(string name)
    {
        if (s_types == null)
        {
            s_types = new(StringComparer.OrdinalIgnoreCase);
            foreach (var asm in AppDomain.CurrentDomain.GetAssemblies())
            {
                Type[] all;
                try { all = asm.GetTypes(); } catch (System.Reflection.ReflectionTypeLoadException e) { all = e.Types.Where(t => t != null).ToArray()!; }
                foreach (var t in all)
                    if (t.IsClass && !t.IsAbstract && typeof(UiScript).IsAssignableFrom(t) && t.GetConstructor(Type.EmptyTypes) != null)
                        s_types.TryAdd(t.Name, t);
            }
        }
        return s_types.GetValueOrDefault(name);
    }

    /// <summary>Creates the scripts of every widget under <paramref name="root"/> that names one, then starts them.</summary>
    internal static void Attach(Widget root)
    {
        var made = new List<UiScript>();
        Walk(root, made);
        foreach (var s in made)
        {
            try { s.OnStart(); }
            catch (Exception e) { Api.PrintError($"UI: {s.GetType().Name}.OnStart on '{s.Widget.Name}': {e.Message}"); }
        }
    }

    static void Walk(Widget w, List<UiScript> made)
    {
        if (!string.IsNullOrWhiteSpace(w.Script) && w.ScriptInstance == null)
        {
            var type = FindType(w.Script.Trim());
            if (type == null) Api.PrintWarning($"UI: widget '{w.Name}' names the script '{w.Script}', but no UiScript class has that name.");
            else
            {
                try
                {
                    var s = (UiScript)Activator.CreateInstance(type)!;
                    s.Widget = w;
                    w.ScriptInstance = s;
                    made.Add(s);
                }
                catch (Exception e) { Api.PrintError($"UI: could not create script '{w.Script}': {e.Message}"); }
            }
        }
        foreach (var c in w.Children) Walk(c, made);
    }
}
