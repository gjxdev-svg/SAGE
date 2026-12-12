using System.Globalization;

// Debug keys and the F3 overlay. Handy while building levels, harmless in a shipped game.
public static class DevTools
{
    static bool s_overlay;
    static Entity s_crateTemplate;

    public static void Tick(Game game)
    {
        if (Actions.ShowColliders.Pressed) ToggleDebugDraw();
        if (Actions.CrateRain.Pressed) CrateRain(game, 40);
        if (Actions.DevOverlay.Pressed) s_overlay = !s_overlay;
        if (Actions.HardReset.Pressed)
        {
            LogWarning("game", "hard reset: the engine restarts the whole scene");
            RestartLevel();
        }

        // with the overlay up, a click drops a crate where the pointer is
        if (s_overlay && Pressed("LeftClick") && !Ui.PointerOverUi && game.Level is not null)
        {
            Vector2 cam = CameraPosition(), half = CameraHalfSize();
            Vector2 screen = ScreenSize() / ScreenDensity();
            Vector2 at = new(cam.X - half.X + Ui.Pointer.X / screen.X * half.X * 2f, cam.Y + half.Y - Ui.Pointer.Y / screen.Y * half.Y * 2f);
            SpawnCrate(game, at);
        }
    }

    static Entity SpawnCrate(Game game, Vector2 at)
    {
        Entity crate = Spawn("Crate", at.X, at.Y, 0.6f, 0.6f, LevelBuilder.Cell.Crate, 3);
        crate.AddScript("Crate");
        crate.DestroyAfter(30f);
        game.Level?.Spawned.Add(crate);
        return crate;
    }

    public static void CrateRain(Game game, int count)
    {
        if (game.Level is null || BodyCount() > 1200) return;
        Vector2 size = game.Level.Size;
        for (int i = 0; i < count; i++)
        {
            Vector2 at = new(RandomNumber(3f, size.X - 3f), size.Y + 2f + RandomNumber(0f, 10f));
            // the first crate is made by hand, the rest are copies of it
            Entity crate = s_crateTemplate.Exists ? Instantiate(s_crateTemplate, at) : SpawnCrate(game, at);
            if (!s_crateTemplate.Exists) s_crateTemplate = crate;
            else game.Level.Spawned.Add(crate);
        }
        Log("dev", "crate rain", count, "bodies now", BodyCount());
    }

    public static void Draw(Game game)
    {
        if (!s_overlay) return;

        Span<ulong> pairs = stackalloc ulong[512];
        int contacts = GetContacts(pairs);
        float fps = 1f / MathF.Max(0.0001f, Clock.UnscaledDeltaTime);
        Vector2 cam = CameraPosition();
        Vector2 screen = ScreenSize();

        string[] lines =
        {
            $"{fps:0} fps   frame {Clock.FrameCount}   scale {Clock.Scale:0.00}",
            $"game {Clock.Elapsed:0.0}s   real {Clock.UnscaledElapsed:0.0}s   physics {Clock.FixedElapsed:0.0}s",
            $"bodies {BodyCount()}   contacts this step {contacts}",
            $"slimes {FindScripts<Slime>().Length}  bats {FindScripts<Bat>().Length}  turrets {FindScripts<Turret>().Length}  crates {FindAll("Crate").Length}",
            $"camera {cam.X:0.0}, {cam.Y:0.0}   screen {screen.X:0}x{screen.Y:0} @{ScreenDensity():0.0}",
            $"pointer {Ui.Pointer.X:0},{Ui.Pointer.Y:0}   over ui {Ui.PointerOverUi}   hovered {Ui.Hovered?.GetType().Name ?? "none"}",
            $"mixer {Mixer.Master:0.00} / {Mixer.Music:0.00} / {Mixer.Effects:0.00}   {game.MusicInfo()}",
            $"player {(game.Player.Exists ? game.Player.Position().ToString() : "none")}   mass {game.Player.Mass():0.00}   state {game.State}",
            "F1 colliders   F2 crates   F6 hard reset   click: drop a crate",
        };

        float size = 18f * ScreenDensity();
        float y = screen.Y - 70f * ScreenDensity();
        foreach (string line in lines)
        {
            DrawText(line, 17f, y - 1f, size, new Vector4(0f, 0f, 0f, 0.8f), 19);
            DrawText(line, 16f, y, size, new Vector4(0.7f, 1f, 0.7f, 1f), 20);
            y -= size * 1.3f;
        }
    }
}
