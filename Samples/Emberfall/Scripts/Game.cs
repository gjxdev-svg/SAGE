using System.Collections;
using System.Globalization;

// The director. One object in the scene carries it; everything else finds it through Game.Current.
public sealed class Game : Script
{
    public enum Mode { Title, Playing, Paused, Dying, Complete }

    public readonly record struct RunResult(float Time, float Par, int Coins, int CoinsTotal, int Deaths, int Stars, int Score, bool NewBest);

    public static Game? Current { get; private set; }

    [Header("Setup")]
    public GameConfig? Config;
    [Tooltip("How long the stage title stays up"), Min(0)] public float BannerSeconds = 2.2f;
    [Range(0f, 1f)] public float MusicVolume = 0.7f;
    [Expose, Tooltip("Skip the title menu and start stage one, handy when testing")] bool skipTitle;
    [Expose, Tooltip("Runs GameTour once on start and logs what it finds")] bool runTour;
    [HideInInspector] public int Launches;

    public GameConfig Settings => Config ?? s_fallback;
    static readonly GameConfig s_fallback = new();

    public Mode State { get; private set; } = Mode.Title;
    public StageInfo? Stage { get; private set; }
    public LevelBuilder.Result? Level { get; private set; }
    public Entity Player { get; private set; }
    public int Hearts { get; private set; }
    public int Coins { get; private set; }
    public int CoinsTotal { get; private set; }
    public int Deaths { get; private set; }
    public int Score { get; private set; }
    public bool HasKey { get; private set; }
    public float StageTime { get; private set; }
    public Vector2 Checkpoint { get; private set; }

    public int MaxHearts => Math.Max(1, Settings.MaxHearts + Prefs.HeartBonus);
    public float InvulnerableTime => Settings.InvulnerableTime * (Prefs.Difficulty == 0 ? 1.5f : 1f);
    public float CurrentGravity => Stage?.Gravity ?? -32f;

    Voice? _music;
    Routine? _hitStop;
    readonly Dictionary<ulong, string> _signs = new();
    Vector2 _cam;
    float _camVx, _camVy, _camHeight, _zoomVel, _zoomBias, _shake;
    bool _firstCamFrame = true;
    float _comboTimer;
    int _combo;

    void Awake() => Current = this;   // set early so scripts that start in the same frame can find us

    void OnEnable() => Log("game", "director on");
    void OnDisable() => Log("game", "director off");

    void Start()
    {
        Current = this;
        Launches++;
        SaveData.SetInt("launches", SaveData.GetInt("launches") + 1);
        Log("game", "launch number", SaveData.GetInt("launches"));
        if (Config is null) PrintWarning("Game has no Config: pick Assets/Config/Game in the Inspector. Using built-in defaults.");

        StyleUi();
        Prefs.Apply();
        Sound.StopAll();
        SetGravity(0f, -32f);
        _camHeight = Settings.CameraHeight;

        if (runTour) Spawn("Tour").AddScript("GameTour");
        if (skipTitle) BeginStage(Settings.FirstStage); else ShowTitle();
    }

    void OnDestroy()
    {
        SaveData.Save();
        if (Current == this) Current = null;
    }

    static void StyleUi()
    {
        var t = Ui.Theme;
        t.Accent = new Vector4(1f, 0.58f, 0.2f, 1f);
        t.Panel = new Vector4(0.09f, 0.075f, 0.11f, 0.95f);
        t.PanelAlt = new Vector4(0.15f, 0.12f, 0.17f, 0.97f);
        t.Border = new Vector4(0.42f, 0.3f, 0.22f, 1f);
        t.Button = new Vector4(0.2f, 0.16f, 0.2f, 1f);
        t.ButtonHover = new Vector4(0.34f, 0.22f, 0.2f, 1f);
        t.ButtonPressed = new Vector4(0.14f, 0.1f, 0.13f, 1f);
        t.FontSize = 19f;
    }

    // ---- flow -------------------------------------------------------------------------------------------------

    public void ShowTitle()
    {
        StopAllRoutines();
        ClearStage();
        State = Mode.Title;
        Clock.Scale = 1f;
        Hud.Hide();
        Menus.CloseAll();

        // the first map doubles as a backdrop for the menu
        string? map = Assets.ReadText("Maps/world1.txt");
        StageInfo? first = Settings.FirstStage;
        if (map is not null && first is not null) Level = LevelBuilder.Build(map, first, Settings, backdrop: true);
        _firstCamFrame = true;

        PlayMusic("theme_menu", MusicVolume * 0.8f);
        Menus.ShowTitle(this);
    }

    public void BeginStage(StageInfo? stage)
    {
        if (stage is null) { PrintError("BeginStage: no stage given, check FirstStage in the config"); return; }
        StopAllRoutines();
        Menus.CloseAll();
        ClearStage();

        string? map = Assets.ReadText(stage.MapFile);
        if (map is null) { Ui.Message("Missing map", $"Could not read {stage.MapFile}."); ShowTitle(); return; }

        Stage = stage;
        SaveData.SetString("last", stage.AssetPath);
        SaveData.Save();
        SetGravity(0f, stage.Gravity);

        Level = LevelBuilder.Build(map, stage, Settings);
        if (Level is null) { ShowTitle(); return; }

        Coins = 0; Deaths = 0; Score = 0; StageTime = 0f; HasKey = false;
        CoinsTotal = Level.Coins;
        Hearts = MaxHearts;
        Checkpoint = Level.PlayerStart;
        _firstCamFrame = true;
        _combo = 0;

        SpawnPlayer(Level.PlayerStart);
        Entity embers = Find("Embers");
        if (embers.Exists) embers.SetPosition(Level.PlayerStart.X, Level.PlayerStart.Y);

        Hud.Show(this);
        PlayMusic(stage.Music, MusicVolume);
        State = Mode.Playing;
        Clock.Scale = 1f;
        StartRoutine(Banner(stage));
        Log("game", "stage", stage.Title, "size", Level.Size, "coins", CoinsTotal, "bodies", BodyCount());
    }

    public void Restart() => BeginStage(Stage);

    void SpawnPlayer(Vector2 at)
    {
        Player = Spawn("Player", at.X, at.Y, 0.9f, 0.9f, LevelBuilder.Cell.Player, 5);
        Player.AddPhysics(fixedRotation: true);
        Player.AddCollider(0.6f, 0.9f, offsetY: -0.05f, friction: 0f);
        Player.AddScript("Player");
    }

    void ClearStage()
    {
        Entity preview = Find("Level Preview");   // the editor's stand-in for the level
        if (preview.Exists) preview.Destroy();
        if (Level is not null) foreach (Entity e in Level.Spawned) if (e.Exists) e.Destroy();
        if (Player.Exists) Player.Destroy();
        foreach (string leftover in new[] { "Bolt", "Spark", "Ghost", "BeaconLamp", "Hearth" })
            foreach (Entity e in FindAll(leftover)) e.Destroy();
        Level = null;
        Stage = null;
        Player = default;
        _signs.Clear();
        Effects.Clear();
    }

    public void Pause()
    {
        if (State != Mode.Playing) return;
        State = Mode.Paused;
        Clock.Scale = 0f;
        _music?.Pause();
        Sound.Play("click");
        Menus.ShowPause(this);
    }

    public void Resume()
    {
        if (State != Mode.Paused) return;
        Menus.ClosePause();
        State = Mode.Playing;
        Clock.Scale = 1f;
        _music?.Resume();
        Sound.Play("click");
    }

    // ---- gameplay hooks -----------------------------------------------------------------------------------------

    public void AddCoin(Vector2 at)
    {
        Coins++;
        Score += 100;
        // quick pickups climb the scale
        _combo = _comboTimer > 0f ? Math.Min(_combo + 1, 10) : 0;
        _comboTimer = 0.9f;
        Sound.Play("coin", 0.6f, 1f + _combo * 0.06f);
        Effects.Burst(at, new Color(1f, 0.85f, 0.2f), 4);
    }

    public void AddScore(int points, Vector2 at)
    {
        Score += points;
        Effects.Popup(at + new Vector2(0f, 0.6f), "+" + points, new Color(1f, 0.9f, 0.5f));
    }

    public void AddHeart(Vector2 at)
    {
        Sound.Play("heart");
        if (Hearts < MaxHearts) { Hearts++; Effects.Popup(at, "+1 heart", new Color(1f, 0.4f, 0.5f)); }
        else AddScore(150, at);
    }

    public void GiveKey(Vector2 at)
    {
        HasKey = true;
        Sound.Play("key");
        Effects.Popup(at, "key!", new Color(0.5f, 0.95f, 1f));
        Ui.Toast("Key found. Something heavy just unlocked.");
        Invoke(OpenDoors, 0.6f);
    }

    void OpenDoors()
    {
        Entity[] doors = FindAll("Door");
        if (doors.Length == 0) return;
        Sound.Play("door");
        Shake(0.3f);
        foreach (Entity d in doors) d.SendMessage("Open");
    }

    public void SetCheckpoint(Vector2 at)
    {
        if (Vector2.Distance(at, Checkpoint) < 0.5f) return;
        Checkpoint = at;
        Hearts = MaxHearts;
        Ui.Toast("Beacon lit. Your hearts are full again.");
    }

    // a crate or an enemy dropped something extra, so the stage total has to grow with it
    public void RegisterBonusCoin(Entity coin)
    {
        CoinsTotal++;
        Level?.Spawned.Add(coin);
    }

    public void LoseHearts(int amount)
    {
        if (State != Mode.Playing) return;
        Hearts = Math.Max(0, Hearts - amount);
        Shake(0.35f);
        HitStop(0.07f);
        if (Hearts <= 0) KillPlayer("out of hearts");
    }

    public void KillPlayer(string cause)
    {
        if (State != Mode.Playing) return;
        State = Mode.Dying;
        Deaths++;
        Log("game", "died:", cause, "| deaths", Deaths, "| time", StageTime.ToString("F1", CultureInfo.InvariantCulture));
        StartRoutine(DeathSequence());
    }

    IEnumerator DeathSequence()
    {
        Sound.Play("hurt", 0.9f);
        Rumble(0.9f, 0.3f);
        Shake(0.7f);
        Effects.Burst(Player.Position(), new Color(1f, 0.35f, 0.25f), 20);
        Player.SetActive(false);

        Clock.Scale = 0.25f;
        yield return new WaitRealtime(0.45f);
        Clock.Scale = 1f;

        // one smooth cut: fade to black, move everything while it is black, fade back in
        Hud.Fade(1f, 0.3f);
        yield return new WaitRealtime(0.4f);

        Player.SetActive(true);
        Player.Teleport(Checkpoint.X, Checkpoint.Y);
        _firstCamFrame = true;
        yield return new WaitStep();   // the body is created on the first step after SetActive
        Player.Teleport(Checkpoint.X, Checkpoint.Y);   // again, now that it exists: also clears the fall speed
        Hearts = MaxHearts;
        Player.GetScript<Player>()?.Respawned();
        State = Mode.Playing;
        yield return new WaitRealtime(0.15f);   // the camera snaps to the player while the screen is still black
        Hud.Fade(0f, 0.35f);
    }

    public void Win()
    {
        if (State != Mode.Playing) return;
        State = Mode.Complete;
        Clock.Scale = 1f;   // a hit-stop may still be running; it only restores time while the state is Playing
        StartRoutine(WinSequence());
    }

    IEnumerator WinSequence()
    {
        Sound.Play("win");
        if (_music is not null) _music.Volume = MusicVolume * 0.3f;
        Rumble(0.5f, 0.5f);
        Routine fireworks = StartRoutine(Fireworks());
        yield return fireworks;                  // waiting on another routine
        yield return new WaitSeconds(0.5f);
        yield return new WaitUntil(() => Clock.Scale > 0f);
        RunResult result = Tally();
        Menus.ShowComplete(this, result);
    }

    IEnumerator Fireworks()
    {
        for (int i = 0; i < 5; i++)
        {
            Vector2 at = Player.Position() + RandomDirection() * RandomNumber(0.5f, 2.2f);
            Effects.Burst(at, Color.HSVToRGB(RandomNumber(0f, 1f), 0.65f, 1f), 12);
            yield return new WaitSeconds(0.16f);
        }
    }

    RunResult Tally()
    {
        StageInfo stage = Stage!;
        int stars = 1;
        if (StageTime <= stage.ParTime) stars++;
        if (Deaths == 0 && Coins >= CoinsTotal) stars++;
        int score = Math.Max(0, Score + (int)Math.Max(0f, stage.ParTime - StageTime) * 10 - Deaths * 150);

        string key = StageKey(stage);
        float best = SaveData.GetFloat("best." + key, 9999f);
        bool newBest = StageTime < best;
        if (newBest) SaveData.SetFloat("best." + key, StageTime);
        SaveData.SetInt("stars." + key, Math.Max(stars, SaveData.GetInt("stars." + key)));
        SaveData.SetInt("unlocked", Math.Max(SaveData.GetInt("unlocked"), Menus.IndexOf(this, stage.Next)));
        SaveData.Save();
        return new RunResult(StageTime, stage.ParTime, Coins, CoinsTotal, Deaths, stars, score, newBest);
    }

    public static string StageKey(StageInfo stage) => Path.GetFileNameWithoutExtension(stage.MapFile);

    public void Shake(float amount) => _shake = Math.Max(_shake, amount);

    public void HitStop(float seconds)
    {
        if (State != Mode.Playing || _hitStop is { IsDone: false }) return;
        _hitStop = StartRoutine(HitStopRoutine(seconds));
    }

    IEnumerator HitStopRoutine(float seconds)
    {
        Clock.Scale = 0.05f;
        yield return new WaitRealtime(seconds);
        if (State == Mode.Playing) Clock.Scale = 1f;
    }

    IEnumerator Banner(StageInfo stage)
    {
        Canvas banner = Canvas.Create("Banner", 8);
        banner.Root.Opacity = 0f;   // Canvas.FadeTo fades the root; a canvas Opacity of 0 would never come back
        var box = banner.Add(new Panel { Anchor = Anchor.Top, Offset = new Vector2(0, 90), Layout = Layout.Vertical, ChildAlign = Align.Center, Spacing = 4, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false });
        box.Add(new Label(stage.Title) { FontSize = 46, TextColor = new Vector4(1f, 0.75f, 0.35f, 1f) });
        int stars = SaveData.GetInt("stars." + StageKey(stage));
        box.Add(new Label($"par {stage.ParTime:0}s    best stars {stars}/3") { FontSize = 18, TextColor = Ui.Theme.TextDim });
        banner.FadeTo(1f, 0.4f);
        yield return new WaitSeconds(BannerSeconds);
        banner.FadeTo(0f, 0.6f);
        yield return new WaitSeconds(0.7f);
        banner.Destroy();
    }

    // ---- music --------------------------------------------------------------------------------------------------

    void PlayMusic(string clip, float volume)
    {
        if (_music is { Alive: true }) StartRoutine(FadeOut(_music));
        if (string.IsNullOrEmpty(clip)) { _music = null; return; }
        _music = Sound.PlayMusic(clip, 0f);
        StartRoutine(FadeIn(_music, volume));
        Log("audio", clip, "length", Sound.Length(clip).ToString("F1", CultureInfo.InvariantCulture) + "s");
    }

    static IEnumerator FadeIn(Voice v, float to)
    {
        for (float t = 0f; t < 1f; t += Clock.UnscaledDeltaTime)
        {
            v.Volume = Maths.Lerp(0f, to, t);
            yield return null;
        }
        v.Volume = to;
    }

    static IEnumerator FadeOut(Voice v)
    {
        for (float t = 0f; t < 0.6f; t += Clock.UnscaledDeltaTime)
        {
            v.Volume = Maths.Lerp(1f, 0f, t / 0.6f);
            yield return null;
        }
        v.Stop();
    }

    public string MusicInfo()
    {
        if (_music is null || !_music.Valid) return "no music";
        string state = _music.IsPaused ? "paused" : _music.IsPlaying ? "playing" : "stopped";
        return $"music {state}  {_music.Time:0}s / {_music.Length:0}s";
    }

    // ---- per frame ------------------------------------------------------------------------------------------------

    void Update()
    {
        _comboTimer -= Clock.UnscaledDeltaTime;
        if (!Ui.WantsKeyboard) Hotkeys();
        Effects.Tick(Clock.UnscaledDeltaTime);
        Hud.Tick(this);
        SetStats(Coins, CoinsTotal, Deaths, StageTime);
        if (ConsumeCrateRain()) DevTools.CrateRain(this, 60);
    }

    void Hotkeys()
    {
        if (Actions.Pause.Pressed)
        {
            if (State == Mode.Playing) Pause();
            else if (State == Mode.Paused) Resume();
        }
        if (Actions.Restart.Pressed && (State == Mode.Playing || State == Mode.Paused)) Restart();
        if (Actions.Mute.Pressed)
        {
            Mixer.Master = Mixer.Master > 0f ? 0f : Prefs.Master;
            Ui.Toast(Mixer.Master > 0f ? "Sound on" : "Muted");
        }
        DevTools.Tick(this);
    }

    void FixedUpdate()
    {
        if (State == Mode.Playing) StageTime += Clock.FixedDeltaTime;
    }

    void LateUpdate()
    {
        float dt = Clock.UnscaledDeltaTime;
        Vector2 half = CameraHalfSize();

        if (State == Mode.Title)
        {
            if (Level is null) return;
            // slow pan across the backdrop map
            float span = MathF.Max(0f, Level.Size.X - half.X * 2f);
            float x = half.X + Maths.PingPong(Clock.UnscaledElapsed * 1.4f, span);
            SetCameraHeight(Settings.CameraHeight);
            SetCamera(x, Math.Min(Level.Size.Y * 0.5f, half.Y + 1f));
            return;
        }
        if (Level is null) return;

        if (State == Mode.Dying) return;   // the camera holds still while the screen fades out
        if (!Player.Exists || Clock.Scale <= 0f) return;

        _zoomBias = Maths.Clamp(_zoomBias + Actions.Zoom.Value * 0.6f * dt, -0.4f, 0.6f);
        Vector2 vel = Player.Velocity();
        float wantHeight = Settings.CameraHeight * Prefs.Zoom * (1f + _zoomBias) + vel.magnitude * 0.05f;
        _camHeight = Maths.SmoothDamp(_camHeight, wantHeight, ref _zoomVel, 0.4f, float.PositiveInfinity, dt);
        SetCameraHeight(_camHeight);

        Vector2 target = Player.Position() + new Vector2(Maths.Clamp(vel.X * 0.25f, -2.5f, 2.5f), 1f);
        target.X = ClampAxis(target.X, half.X, Level.Size.X);
        target.Y = ClampAxis(target.Y, half.Y, Level.Size.Y);
        if (_firstCamFrame) { _cam = target; _camVx = _camVy = 0f; _firstCamFrame = false; }
        else
        {
            _cam.X = Maths.SmoothDamp(_cam.X, target.X, ref _camVx, 0.18f, float.PositiveInfinity, dt);
            _cam.Y = Maths.SmoothDamp(_cam.Y, target.Y, ref _camVy, 0.22f, float.PositiveInfinity, dt);
        }

        Vector2 offset = Vector2.zero;
        if (_shake > 0.001f)
        {
            if (Prefs.Shake) offset = RandomDirection() * _shake * 0.5f;
            _shake = Maths.MoveTowards(_shake, 0f, 2.5f * dt);
        }
        SetCamera(_cam.X + offset.X, _cam.Y + offset.Y);
    }

    static float ClampAxis(float value, float halfView, float levelSize) =>
        levelSize <= 2f * halfView ? levelSize * 0.5f : Math.Clamp(value, halfView, levelSize - halfView);

    void Draw()
    {
        Effects.DrawPopups(this);
        DevTools.Draw(this);
    }

    // ---- helpers for other scripts ----------------------------------------------------------------------------------

    public void SetSignText(Entity sign, string text) => _signs[sign.Id] = text;
    public string TextFor(Entity sign) => _signs.GetValueOrDefault(sign.Id, "");

    // screen pixels, origin bottom left, the same space DrawText uses
    public Vector2 WorldToScreen(Vector2 world)
    {
        Vector2 cam = CameraPosition(), half = CameraHalfSize(), screen = ScreenSize();
        return new Vector2((world.X - (cam.X - half.X)) / (2f * half.X) * screen.X,
                           (world.Y - (cam.Y - half.Y)) / (2f * half.Y) * screen.Y);
    }
}
