using System.Numerics;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Sage.UI;

/// <summary>Reads and writes canvases as JSON. Every public, settable property of a widget is saved when it differs from a fresh widget.</summary>
internal static class UiJson
{
    static Dictionary<string, Type>? s_types;

    static Dictionary<string, Type> Types()
    {
        if (s_types != null) return s_types;
        s_types = new(StringComparer.OrdinalIgnoreCase);
        foreach (var asm in AppDomain.CurrentDomain.GetAssemblies())
        {
            Type[] all;
            try { all = asm.GetTypes(); } catch (ReflectionTypeLoadException e) { all = e.Types.Where(t => t != null).ToArray()!; }
            foreach (var t in all)
                if (t.IsClass && !t.IsAbstract && typeof(Widget).IsAssignableFrom(t) && t.IsPublic && t.GetConstructor(Type.EmptyTypes) != null)
                    s_types.TryAdd(t.Name, t);
        }
        return s_types;
    }

    /// <summary>Forget the type table (the game assembly was reloaded).</summary>
    public static void Reset() { s_types = null; UiScript.ResetTypes(); }

    static IEnumerable<PropertyInfo> Props(Type t) =>
        t.GetProperties(BindingFlags.Public | BindingFlags.Instance)
         .Where(p => p.GetSetMethod(false) != null && p.GetGetMethod(false) != null && p.GetIndexParameters().Length == 0 && Supported(p.PropertyType)
                     && p.Name != "Tag" && !typeof(Delegate).IsAssignableFrom(p.PropertyType));

    static bool Supported(Type t)
    {
        t = Nullable.GetUnderlyingType(t) ?? t;
        return t == typeof(string) || t == typeof(bool) || t == typeof(int) || t == typeof(float) || t == typeof(Vector2) || t == typeof(Vector4)
            || t.IsEnum || t == typeof(List<string>);
    }

    static JsonNode? ToNode(object? v) => v switch
    {
        null => null,
        string s => JsonValue.Create(s),
        bool b => JsonValue.Create(b),
        int i => JsonValue.Create(i),
        float f => JsonValue.Create(f),
        Vector2 a => new JsonArray(a.X, a.Y),
        Vector4 a => new JsonArray(a.X, a.Y, a.Z, a.W),
        List<string> l => new JsonArray(l.Select(x => (JsonNode?)JsonValue.Create(x)).ToArray()),
        Enum e => JsonValue.Create(e.ToString()),
        _ => null
    };

    static object? FromNode(JsonNode node, Type t)
    {
        t = Nullable.GetUnderlyingType(t) ?? t;
        if (t == typeof(string)) return node.GetValue<string>();
        if (t == typeof(bool)) return node.GetValue<bool>();
        if (t == typeof(int)) return (int)node.GetValue<double>();
        if (t == typeof(float)) return (float)node.GetValue<double>();
        if (t == typeof(Vector2)) { var a = node.AsArray(); return new Vector2(a[0]!.GetValue<float>(), a[1]!.GetValue<float>()); }
        if (t == typeof(Vector4)) { var a = node.AsArray(); return new Vector4(a[0]!.GetValue<float>(), a[1]!.GetValue<float>(), a[2]!.GetValue<float>(), a[3]!.GetValue<float>()); }
        if (t == typeof(List<string>)) return node.AsArray().Select(x => x!.GetValue<string>()).ToList();
        if (t.IsEnum) return Enum.Parse(t, node.GetValue<string>(), true);
        return null;
    }

    static bool Same(object? a, object? b)
    {
        if (a is List<string> la && b is List<string> lb) return la.SequenceEqual(lb);
        return Equals(a, b);
    }

    static JsonObject WriteWidget(Widget w)
    {
        var fresh = (Widget)Activator.CreateInstance(w.GetType())!;
        var props = new JsonObject();
        foreach (var p in Props(w.GetType()))
        {
            object? v = p.GetValue(w), d = p.GetValue(fresh);
            if (Same(v, d)) continue;
            var node = ToNode(v);
            if (node != null) props[p.Name] = node;
        }
        var o = new JsonObject { ["type"] = w.GetType().Name };
        if (props.Count > 0) o["props"] = props;
        if (w.SaveChildren && w.Children.Count > 0)
            o["children"] = new JsonArray(w.Children.Select(c => (JsonNode?)WriteWidget(c)).ToArray());
        return o;
    }

    public static string Write(Canvas c)
    {
        var root = new JsonObject
        {
            ["name"] = c.Name, ["sortOrder"] = c.SortOrder, ["visible"] = c.Visible, ["opacity"] = c.Opacity,
            ["scaleMode"] = c.ScaleMode.ToString(), ["scale"] = c.Scale, ["referenceHeight"] = c.ReferenceHeight,
            ["widgets"] = new JsonArray(c.Root.Children.Select(w => (JsonNode?)WriteWidget(w)).ToArray())
        };
        return root.ToJsonString(new JsonSerializerOptions { WriteIndented = true });
    }

    static Widget ReadWidget(JsonObject o)
    {
        string type = o["type"]?.GetValue<string>() ?? "Panel";
        if (!Types().TryGetValue(type, out var t)) throw new InvalidDataException($"unknown widget type '{type}'");
        var w = (Widget)Activator.CreateInstance(t)!;
        if (o["props"] is JsonObject props)
        {
            var map = Props(t).ToDictionary(p => p.Name, StringComparer.OrdinalIgnoreCase);
            foreach (var (key, node) in props)
            {
                if (node == null || !map.TryGetValue(key, out var p)) continue;
                try { p.SetValue(w, FromNode(node, p.PropertyType)); }
                catch (Exception e) { Api.PrintWarning($"UI: {type}.{key}: {e.Message}"); }
            }
        }
        if (o["children"] is JsonArray kids)
            foreach (var k in kids) if (k is JsonObject ko) w.Add(ReadWidget(ko));
        return w;
    }

    public static Canvas Read(string json, int sortOrder)
    {
        var o = JsonNode.Parse(json)?.AsObject() ?? throw new InvalidDataException("empty file");
        var c = Canvas.Create(o["name"]?.GetValue<string>() ?? "Canvas", o["sortOrder"] is { } so ? (int)so.GetValue<double>() : sortOrder);
        if (o["visible"] is { } v) c.Visible = v.GetValue<bool>();
        if (o["opacity"] is { } op) c.Opacity = (float)op.GetValue<double>();
        if (o["scaleMode"] is { } sm) c.ScaleMode = Enum.Parse<ScaleMode>(sm.GetValue<string>(), true);
        if (o["scale"] is { } sc) c.Scale = (float)sc.GetValue<double>();
        if (o["referenceHeight"] is { } rh) c.ReferenceHeight = (float)rh.GetValue<double>();
        if (o["widgets"] is JsonArray ws)
            foreach (var w in ws) if (w is JsonObject wo) c.Add(ReadWidget(wo));
        UiScript.Attach(c.Root);   // widgets that name a script get it now that the whole canvas exists
        return c;
    }
}
