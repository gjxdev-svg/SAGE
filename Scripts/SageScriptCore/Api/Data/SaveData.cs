using System.Globalization;
using System.Text.Json;
using Sage.Interop;

namespace Sage;

/// <summary>
/// Small saved values that survive between runs, Stored in the project's Library/SaveData.json.
///   SaveData.SetInt("best", 12);   int best = SaveData.GetInt("best", 0);
/// Values are written to disk when you call Save(), and automatically when the scripts are unloaded.
/// </summary>
public static class SaveData
{
    static Dictionary<string, string>? s_data;
    static bool s_dirty;
    internal static string? PathOverride;   // tests

    static string FilePath
    {
        get
        {
            if (PathOverride is not null) return PathOverride;
            string assets = Native.GetAssetRoot();
            string root = string.IsNullOrEmpty(assets) ? AppContext.BaseDirectory : Path.GetDirectoryName(assets.TrimEnd('/', '\\')) ?? assets;
            return Path.Combine(root, "Library", "SaveData.json");
        }
    }

    static Dictionary<string, string> Data
    {
        get
        {
            if (s_data is not null) return s_data;
            s_data = new();
            try
            {
                if (File.Exists(FilePath))
                    s_data = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(FilePath)) ?? new();
            }
            catch (Exception e) { Api.PrintWarning("SaveData could not be read, starting empty: " + e.Message); }
            return s_data;
        }
    }

    public static bool HasKey(string key) => Data.ContainsKey(key);
    public static void DeleteKey(string key) { if (Data.Remove(key)) s_dirty = true; }
    public static void DeleteAll() { Data.Clear(); s_dirty = true; }

    public static void SetInt(string key, int value) => Set(key, value.ToString(CultureInfo.InvariantCulture));
    public static void SetFloat(string key, float value) => Set(key, value.ToString("R", CultureInfo.InvariantCulture));
    public static void SetString(string key, string value) => Set(key, value ?? "");

    public static int GetInt(string key, int defaultValue = 0) =>
        Data.TryGetValue(key, out var s) && int.TryParse(s, NumberStyles.Integer, CultureInfo.InvariantCulture, out int v) ? v : defaultValue;
    public static float GetFloat(string key, float defaultValue = 0f) =>
        Data.TryGetValue(key, out var s) && float.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out float v) ? v : defaultValue;
    public static string GetString(string key, string defaultValue = "") =>
        Data.TryGetValue(key, out var s) ? s : defaultValue;

    static void Set(string key, string value)
    {
        if (string.IsNullOrEmpty(key)) { Api.WarnOnce("SaveData: the key must not be empty."); return; }
        Data[key] = value;
        s_dirty = true;
    }

    /// <summary>Writes the values to disk now.</summary>
    public static void Save()
    {
        if (!s_dirty || s_data is null) return;
        try
        {
            string path = FilePath;
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            string tmp = path + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(s_data, new JsonSerializerOptions { WriteIndented = true }));
            File.Move(tmp, path, true);
            s_dirty = false;
        }
        catch (Exception e) { Api.PrintWarning("SaveData could not be saved: " + e.Message); }
    }

    internal static void Reset()
    {
        Save();
        s_data = null;
        s_dirty = false;
    }
}
