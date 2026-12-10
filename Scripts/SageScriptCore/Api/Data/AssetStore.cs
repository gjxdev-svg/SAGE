using System.Text.Json;

namespace Sage.Interop;

internal static class AssetStore
{
    sealed record Cached(DataAsset Asset, DateTime Written);
    static readonly Dictionary<string, Cached> s_cache = [];

    public static void Reset() => s_cache.Clear();

    static string Normalize(string path)
    {
        path = path.Replace('\\', '/').TrimStart('/');
        if (path.StartsWith("Assets/", StringComparison.OrdinalIgnoreCase)) path = path[7..];
        if (!path.EndsWith(".asset", StringComparison.OrdinalIgnoreCase)) path += ".asset";
        return path;
    }

    public static DataAsset? Load(Type wanted, string path)
    {
        if (string.IsNullOrWhiteSpace(path)) return null;
        string relative = Normalize(path);
        try
        {
            string root = Native.GetAssetRoot();
            string file = Path.GetFullPath(Path.Combine(root, relative));
            if (!file.StartsWith(Path.GetFullPath(root), StringComparison.OrdinalIgnoreCase))
            {
                Api.PrintWarning($"Data asset '{path}' is outside the Assets folder");
                return null;
            }
            if (!File.Exists(file)) { Api.PrintWarning($"Data asset '{relative}' does not exist"); return null; }

            DateTime written = File.GetLastWriteTimeUtc(file);
            if (s_cache.TryGetValue(relative, out Cached? hit) && hit.Written == written)
                return wanted.IsInstanceOfType(hit.Asset) ? hit.Asset : WrongType(relative, wanted, hit.Asset.GetType());

            using JsonDocument doc = JsonDocument.Parse(File.ReadAllText(file));
            string typeName = doc.RootElement.TryGetProperty("type", out JsonElement t) ? t.GetString() ?? "" : "";
            if (!ScriptRuntime.DataTypes.TryGetValue(typeName, out Type? type))
            {
                Api.PrintWarning($"Data asset '{relative}' is of type '{typeName}', which no script defines (build the scripts?)");
                return null;
            }
            if (!wanted.IsAssignableFrom(type)) return WrongType(relative, wanted, type);

            var asset = (DataAsset)Activator.CreateInstance(type)!;
            asset.AssetPath = relative;
            s_cache[relative] = new Cached(asset, written);   // before the fields: two assets that point at each other do not loop
            string fields = doc.RootElement.TryGetProperty("fields", out JsonElement f) ? f.GetRawText() : "{}";
            ScriptFields.Apply(asset, fields);
            return asset;
        }
        catch (Exception e)
        {
            Api.PrintWarning($"Data asset '{relative}' could not be loaded: {e.Message}");
            return null;
        }
    }

    public static string? ReadText(string path)
    {
        try
        {
            string root = Path.GetFullPath(Native.GetAssetRoot());
            string file = Path.GetFullPath(Path.Combine(root, path.Replace('\\', '/').TrimStart('/')));
            if (!file.StartsWith(root, StringComparison.OrdinalIgnoreCase)) { Api.PrintWarning($"'{path}' is outside the Assets folder"); return null; }
            if (!File.Exists(file)) { Api.PrintWarning($"Text file '{path}' does not exist in Assets"); return null; }
            return File.ReadAllText(file);
        }
        catch (Exception e) { Api.PrintWarning($"'{path}' could not be read: {e.Message}"); return null; }
    }

    public static bool WriteText(string path, string text)
    {
        try
        {
            string root = Path.GetFullPath(Native.GetAssetRoot());
            string file = Path.GetFullPath(Path.Combine(root, path.Replace('\\', '/').TrimStart('/')));
            if (!file.StartsWith(root, StringComparison.OrdinalIgnoreCase)) { Api.PrintWarning($"'{path}' is outside the Assets folder"); return false; }
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllText(file, text);
            return true;
        }
        catch (Exception e) { Api.PrintWarning($"'{path}' could not be written: {e.Message}"); return false; }
    }

    static DataAsset? WrongType(string path, Type wanted, Type actual)
    {
        Api.PrintWarning($"Data asset '{path}' is a {actual.Name}, not a {wanted.Name}");
        return null;
    }
}
