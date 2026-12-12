// Everything the player can change in Settings, kept in SaveData so it survives a restart.
public static class Prefs
{
    public static float Master  { get => SaveData.GetFloat("vol.master", 1f);  set { SaveData.SetFloat("vol.master", value); Mixer.Master = value; } }
    public static float Music   { get => SaveData.GetFloat("vol.music", 0.8f); set { SaveData.SetFloat("vol.music", value);  Mixer.Music = value; } }
    public static float Sfx     { get => SaveData.GetFloat("vol.fx", 1f);      set { SaveData.SetFloat("vol.fx", value);     Mixer.Effects = value; } }

    public static bool Shake   { get => SaveData.GetInt("shake", 1) == 1;  set => SaveData.SetInt("shake", value ? 1 : 0); }
    public static bool Hints   { get => SaveData.GetInt("hints", 1) == 1;  set => SaveData.SetInt("hints", value ? 1 : 0); }
    public static bool Touch   { get => SaveData.GetInt("touch", 0) == 1;  set => SaveData.SetInt("touch", value ? 1 : 0); }
    public static int Difficulty { get => Maths.Clamp(SaveData.GetInt("difficulty", 1), 0, 2); set => SaveData.SetInt("difficulty", value); }
    public static int Particles  { get => Maths.Clamp(SaveData.GetInt("particles", 1), 0, 2); set => SaveData.SetInt("particles", value); }
    public static float Zoom { get => Maths.Clamp(SaveData.GetFloat("zoom", 1f), 0.7f, 1.4f); set => SaveData.SetFloat("zoom", value); }
    public static string DashKey { get => SaveData.GetString("dashKey", "Shift"); set => SaveData.SetString("dashKey", value); }

    public static float ParticleScale => Particles == 0 ? 0.35f : Particles == 1 ? 1f : 1.8f;

    // extra hearts on easy, one less on hard
    public static int HeartBonus => Difficulty == 0 ? 2 : Difficulty == 2 ? -1 : 0;

    public static void Apply()
    {
        Mixer.Master = Master;
        Mixer.Music = Music;
        Mixer.Effects = Sfx;
        ApplyDashKey();
    }

    public static void ApplyDashKey()
    {
        Bind(Actions.Dash, DashKey, "Pad:East");
    }

    public static bool TryRebindDash(string key)
    {
        key = key.Trim();
        if (key.Length == 0) return false;
        // Bind warns in the console when the engine doesn't know the key name
        Prefs.DashKey = key;
        ApplyDashKey();
        return true;
    }
}
