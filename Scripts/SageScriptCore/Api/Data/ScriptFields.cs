using System.Numerics;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Sage.Interop;

/// <summary>
/// Script fields: the public fields and properties of a script class that the editor shows in the Inspector and saves
/// with the object . Supported types: float, double, int, bool, string, Vector2, Vector3.
/// </summary>
internal static class ScriptFields
{
    sealed record Member(string Name, Type Type, Func<object, object?> Get, Action<object, object?> Set, MemberInfo Info);

    static bool IsSupported(Type t) => Supported.Contains(t) || typeof(DataAsset).IsAssignableFrom(t);

    static readonly Type[] Supported = [typeof(float), typeof(double), typeof(int), typeof(bool), typeof(string), typeof(Vector2), typeof(Vector3)];

    static string TypeName(Type t) =>
        typeof(DataAsset).IsAssignableFrom(t) ? "asset" : t == typeof(float) ? "float" : t == typeof(double) ? "double" : t == typeof(int) ? "int" : t == typeof(bool) ? "bool"
        : t == typeof(string) ? "string" : t == typeof(Vector2) ? "vector2" : "vector3";

    static IEnumerable<Member> Members(Type type)
    {
        const BindingFlags flags = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.DeclaredOnly;
        var seen = new HashSet<string>();
        for (Type? t = type; t is not null && t != typeof(Script) && t != typeof(object); t = t.BaseType)
        {
            foreach (FieldInfo f in t.GetFields(flags))
            {
                bool shown = f.IsPublic ? f.GetCustomAttribute<HideInInspectorAttribute>() is null : f.GetCustomAttribute<ExposeAttribute>() is not null;
                if (!shown || f.IsInitOnly || f.IsLiteral || !IsSupported(f.FieldType) || !seen.Add(f.Name)) continue;
                FieldInfo field = f;
                yield return new Member(f.Name, f.FieldType, o => field.GetValue(o), (o, v) => field.SetValue(o, Limit(field, v)), f);
            }
            foreach (PropertyInfo p in t.GetProperties(flags))
            {
                if (p.GetCustomAttribute<HideInInspectorAttribute>() is not null ||
                    p.GetMethod is not { IsPublic: true } || p.SetMethod is not { IsPublic: true } ||
                    p.GetIndexParameters().Length != 0 || !IsSupported(p.PropertyType) || !seen.Add(p.Name)) continue;
                PropertyInfo prop = p;
                yield return new Member(p.Name, p.PropertyType, o => prop.GetValue(o), (o, v) => prop.SetValue(o, Limit(prop, v)), p);
            }
        }
    }

    // [Range] and [Min] keep a loaded number inside its limits.
    static object? Limit(MemberInfo info, object? v)
    {
        if (v is not (float or double or int)) return v;
        double d = Convert.ToDouble(v);
        if (info.GetCustomAttribute<RangeAttribute>() is { } r) d = Math.Clamp(d, r.Min, r.Max);
        if (info.GetCustomAttribute<MinAttribute>() is { } m) d = Math.Max(d, m.Value);
        return v switch { int => (object)(int)Math.Round(d), float => (float)d, _ => d };
    }

    static JsonNode? ToJson(Type t, object? v)
    {
        if (v is null) return null;
        return v switch
        {
            float f => JsonValue.Create(float.IsFinite(f) ? f : 0f),
            double d => JsonValue.Create(double.IsFinite(d) ? d : 0.0),
            int i => JsonValue.Create(i),
            bool b => JsonValue.Create(b),
            string s => JsonValue.Create(s),
            Vector2 a => new JsonArray(a.X, a.Y),
            Vector3 a => new JsonArray(a.X, a.Y, a.Z),
            DataAsset d => JsonValue.Create(d.AssetPath),
            _ => null,
        };
    }

    static object? FromJson(Type t, JsonElement e)
    {
        if (t == typeof(float)) return e.GetSingle();
        if (t == typeof(double)) return e.GetDouble();
        if (t == typeof(int)) return e.ValueKind == JsonValueKind.Number && e.TryGetInt32(out int i) ? i : (int)e.GetDouble();
        if (t == typeof(bool)) return e.GetBoolean();
        if (t == typeof(string)) return e.GetString() ?? "";
        if (t == typeof(Vector2)) return new Vector2(e[0].GetSingle(), e[1].GetSingle());
        if (t == typeof(Vector3)) return new Vector3(e[0].GetSingle(), e[1].GetSingle(), e[2].GetSingle());
        if (typeof(DataAsset).IsAssignableFrom(t)) return AssetStore.Load(t, e.GetString() ?? "");
        return null;
    }

    /// <summary>[{"name","type","value"}] with the values a fresh instance starts with.</summary>
    public static string Describe(Type type)
    {
        object? probe = null;
        try { probe = Activator.CreateInstance(type); }
        catch { /* a constructor that needs the engine: show the type's zero values */ }

        var list = new JsonArray();
        foreach (Member m in Members(type))
        {
            object? value = null;
            try { if (probe is not null) value = m.Get(probe); } catch { }
            bool isAsset = typeof(DataAsset).IsAssignableFrom(m.Type);
            value ??= m.Type == typeof(string) ? "" : isAsset ? "" : m.Type.IsValueType ? Activator.CreateInstance(m.Type) : null;
            var entry = new JsonObject { ["name"] = m.Name, ["type"] = TypeName(m.Type), ["value"] = ToJson(m.Type, value) };
            if (m.Info.GetCustomAttribute<RangeAttribute>() is { } rg) { entry["min"] = rg.Min; entry["max"] = rg.Max; }
            else if (m.Info.GetCustomAttribute<MinAttribute>() is { } mn) entry["min"] = mn.Value;
            if (m.Info.GetCustomAttribute<TooltipAttribute>() is { } tt) entry["tooltip"] = tt.Text;
            if (m.Info.GetCustomAttribute<HeaderAttribute>() is { } hd) entry["header"] = hd.Text;
            if (m.Info.GetCustomAttribute<AssetFileAttribute>() is { } af) { entry["assetFolder"] = af.Folder; entry["assetExt"] = af.Extension; }
            if (isAsset)   // which saved assets the field accepts: its own type and every data asset class derived from it
            {
                var accepts = new JsonArray();
                foreach (var (name, t) in ScriptRuntime.DataTypes) if (m.Type.IsAssignableFrom(t)) accepts.Add(name);
                entry["accepts"] = accepts;
            }
            list.Add(entry);
        }
        return list.ToJsonString();
    }

    /// <summary>Sets the saved values on a new script instance, before its Start runs. Unknown or bad entries are skipped.</summary>
    public static void Apply(object script, string? json)
    {
        if (string.IsNullOrWhiteSpace(json) || json == "{}") return;
        try
        {
            using JsonDocument doc = JsonDocument.Parse(json);
            if (doc.RootElement.ValueKind != JsonValueKind.Object) return;
            foreach (Member m in Members(script.GetType()))
            {
                if (!doc.RootElement.TryGetProperty(m.Name, out JsonElement value)) continue;
                try { m.Set(script, FromJson(m.Type, value)); }
                catch (Exception e) { Api.PrintWarning($"Script field {script.GetType().Name}.{m.Name}: the saved value does not fit ({e.Message})"); }
            }
        }
        catch (Exception e) { Api.PrintWarning($"Script fields of {script.GetType().Name} could not be read: {e.Message}"); }
    }
}
