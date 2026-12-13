using System.Globalization;

/// <summary>
/// The game director: builds the level from the text map, owns the score, runs the camera and draws the HUD.
/// Put it on one object (the scene has "Game"); pick the GameConfig asset in the Inspector.
/// </summary>
public sealed class Game : Script
{
    public GameConfig? Config;       // assign in the Inspector: Assets/Config/Game
    public bool ShowHints = true;

    public static Game? Current { get; private set; }

    public GameConfig Settings => Config ?? _fallback;
    static readonly GameConfig _fallback = new();

    public Entity Player { get; private set; }
    public Vector2 LevelSize { get; private set; }
    public int Coins { get; private set; }
    public int CoinsTotal { get; private set; }
    public int Deaths { get; private set; }
    public bool Won { get; private set; }
    /// <summary>The world's vertical gravity right now (changes with the low-gravity toggle).</summary>
    public float CurrentGravity => _lowGravity ? Settings.Gravity * Settings.LowGravityScale : Settings.Gravity;

    LevelBuilder.Result? _level;
    Entity _pet;
    float _time, _clock;
    bool _lowGravity, _firstCameraFrame = true;

    void Start()
    {
        Current = this;
        if (Config is null) PrintWarning("Game has no Config: pick Assets/Config/Game in the Inspector. Using defaults.");
        Bind("Dash", "Shift", "Pad:East");   // an input made in code instead of controls.input
        SetGravity(0f, Settings.Gravity);
        Restart();
    }

    void End() { if (Current == this) Current = null; }

    /// <summary>Throws the level away and builds it again from the map file (so edits to the map show up).</summary>
    public void Restart()
    {
        Entity preview = Find("Level Preview");   // the editor's stand-in for the level, replaced by the live one
        if (preview.Exists) preview.Destroy();
        if (_level is not null) foreach (Entity e in _level.Spawned) if (e.Exists) e.Destroy();
        if (Player.Exists) Player.Destroy();
        if (_pet.Exists) _pet.Destroy();

        string? map = Assets.ReadText(Settings.MapFile);
        _level = map is null ? null : LevelBuilder.Build(map, Settings);
        if (_level is null) return;

        LevelSize = _level.Size;
        CoinsTotal = _level.Coins;
        Coins = 0; Deaths = 0; _time = 0f; Won = false; _firstCameraFrame = true;

        Player = Spawn("Player", _level.PlayerStart.X, _level.PlayerStart.Y, 0.9f, 0.9f, LevelBuilder.Cell.Player, 5);
        Player.AddPhysics(fixedRotation: true);
        Player.AddCollider(0.6f, 0.9f, offsetY: -0.05f, friction: 0f);
        Player.AddScript("Player");

        // A little friend that trails the player. Follow is a ready-made component: no code needed to move it.
        _pet = Spawn("Pet", _level.PlayerStart.X - 1f, _level.PlayerStart.Y + 0.5f, 0.45f, 0.45f, LevelBuilder.Cell.Player, 4);
        _pet.SetColor(1f, 0.7f, 0.3f);
        _pet.Follow("Player", -1.1f, 0.5f, 4f);

        Print($"Level built: {LevelSize.X}x{LevelSize.Y}, {CoinsTotal} coins, {_level.Spawned.Count} objects, {BodyCount()} physics bodies");
    }

    public void AddCoin() { Coins++; Sound.Play("coin", 0.7f); Effects.Burst(Player.Position(), 1f, 0.85f, 0.2f, 6); }

    public void Die()
    {
        if (Won) return;
        Deaths++;
        Sound.Play("hurt", 0.8f);
        Effects.Burst(Player.Position(), 1f, 0.3f, 0.25f, 16);
        Rumble(0.8f, 0.25f);
        Player.Teleport(_level!.PlayerStart.X, _level.PlayerStart.Y);
    }

    public void Win() { if (Won) return; Won = true; Sound.Play("win"); Effects.Burst(Player.Position(), 1f, 0.95f, 0.3f, 30); Rumble(0.5f, 0.5f); }

    void Update()
    {
        _clock += DeltaTime();
        if (Pressed("F6") && !Ui.WantsKeyboard) UiTour.Toggle();
        if (Pressed("F7") && !Ui.WantsKeyboard) PauseMenu.Toggle();
        if (Actions.Restart.Pressed) Restart();
        if (Actions.ShowColliders.Pressed) ToggleDebugDraw();
        if (Actions.CrateRain.Pressed) CrateRain(60);

        if (Actions.TogglePet.Pressed && _pet.Exists) _pet.SetActive(!_pet.IsActive());   // hide / show the whole object
        if (Actions.LowGravity.Pressed)
        {
            _lowGravity = !_lowGravity;
            SetGravity(0f, CurrentGravity);
        }
        UpdateCamera();
    }

    void FixedUpdate() { if (!Won) _time += DeltaTime(); }

    void CrateRain(int count)
    {
        if (BodyCount() > 1500 || _level is null) return;
        for (int i = 0; i < count; i++)
        {
            float size = RandomNumber(0.35f, 0.7f);
            Entity crate = Spawn("Crate", RandomNumber(3f, LevelSize.X - 3f), LevelSize.Y + 2f + RandomNumber(0f, 14f), size, size, LevelBuilder.Cell.Crate, 3);
            crate.AddPhysics(damping: 0.1f);
            crate.AddCollider(size * 0.96f, size * 0.96f, bounce: 0.05f);
            crate.DestroyAfter(25f);   // a Lifetime component cleans them up
            _level.Spawned.Add(crate);
        }
    }

    void UpdateCamera()
    {
        if (!Player.Exists) return;
        SetCameraHeight(Settings.CameraHeight);
        Vector2 half = CameraHalfSize();
        Vector2 target = Player.Position() + new Vector2(0f, 1f);
        target.X = ClampAxis(target.X, half.X, LevelSize.X);
        target.Y = ClampAxis(target.Y, half.Y, LevelSize.Y);
        if (_firstCameraFrame) SetCamera(target.X, target.Y); else FollowCamera(target.X, target.Y, 8f);
        _firstCameraFrame = false;
    }

    static float ClampAxis(float value, float halfView, float levelSize) =>
        levelSize <= 2f * halfView ? levelSize * 0.5f : Math.Clamp(value, halfView, levelSize - halfView);

    void Draw()
    {
        Vector2 screen = ScreenSize();
        float density = ScreenDensity();
        float size = 26f * density, pad = 16f * density;
        var white = Vector4.One;
        var shadow = new Vector4(0f, 0f, 0f, 0.55f);

        string line = $"Coins {Coins}/{CoinsTotal}     Time {_time.ToString("F1", CultureInfo.InvariantCulture)}     Deaths {Deaths}";
        DrawText(line, pad + 2f, screen.Y - pad - 2f, size, shadow, 9);
        DrawText(line, pad, screen.Y - pad, size, white, 10);

        if (ShowHints)
        {
            const string hint = "A/D move   Space jump   Shift dash   R restart   F1 colliders   F2 crates   F4 pet   F5 low gravity   F6 UI tour   F7 menu";
            DrawText(hint, pad + 1f, pad + size * 0.6f - 1f, size * 0.6f, shadow, 9);
            DrawText(hint, pad, pad + size * 0.6f, size * 0.6f, new Vector4(1f, 1f, 1f, 0.85f), 10);
        }

        if (Won)
        {
            const string title = "LEVEL COMPLETE!";
            float big = size * 2.2f;
            Vector2 sz = MeasureText(title, big);
            float y = screen.Y * 0.5f + sz.Y * 0.5f + 40f * density;
            DrawText(title, (screen.X - sz.X) * 0.5f + 3f, y - 3f, big, shadow, 19);
            DrawText(title, (screen.X - sz.X) * 0.5f, y, big, new Vector4(1f, 0.92f, 0.3f, 1f), 20);
            const string sub = "Press R to play again";
            Vector2 ss = MeasureText(sub, size);
            DrawText(sub, (screen.X - ss.X) * 0.5f, screen.Y * 0.5f - 20f * density, size, white, 20);
        }
    }
}
