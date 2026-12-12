using System.Globalization;

// Every menu screen. Title and Pause are laid out in Assets/UI/*.ui and only wired up here; the rest is built in code.
public static class Menus
{
    static readonly string[] s_canvases = { "Title", "Pause", "Settings", "Stages", "Board", "Complete" };

    public static void CloseAll()
    {
        foreach (string name in s_canvases) Canvas.Find(name)?.Destroy();
    }

    public static void ClosePause()
    {
        Canvas.Find("Settings")?.Destroy();
        Canvas.Find("Pause")?.Destroy();
    }

    // ---- stages ---------------------------------------------------------------------------------------------------

    public static List<StageInfo> AllStages(Game game)
    {
        var list = new List<StageInfo>();
        for (StageInfo? s = game.Settings.FirstStage; s is not null && list.Count < 32; s = s.Next)
        {
            if (list.Contains(s)) break;   // a loop in the Next chain
            list.Add(s);
        }
        return list;
    }

    public static int IndexOf(Game game, StageInfo? stage) => stage is null ? -1 : AllStages(game).FindIndex(s => s.AssetPath == stage.AssetPath);

    static int TotalStars(Game game) => AllStages(game).Sum(s => SaveData.GetInt("stars." + Game.StageKey(s)));

    // ---- shared pieces ----------------------------------------------------------------------------------------------

    static Panel Window(Canvas canvas, string title, float minWidth)
    {
        canvas.Add(new Panel { Anchor = Anchor.Stretch, Fill = new Vector4(0f, 0f, 0f, 0.6f), BlocksPointer = true });
        var box = canvas.Add(new Panel
        {
            Anchor = Anchor.Center, Layout = Layout.Vertical, Spacing = 10, Padding = 22, ChildAlign = Align.Center,
            MinSize = new Vector2(minWidth, 0), BorderColor = Ui.Theme.Border
        });
        box.Add(new Label(title) { FontSize = 30, TextColor = new Vector4(1f, 0.7f, 0.35f, 1f) });
        box.Add(new Separator());
        box.Add(new Spacer(0f, 2f));
        return box;
    }

    static Button Wide(string text, Action onClick, float width = 240f) =>
        new(text, () => { Sound.Play("click", 0.5f); onClick(); }) { MinSize = new Vector2(width, 0) };

    // ---- title ------------------------------------------------------------------------------------------------------

    public static void ShowTitle(Game game)
    {
        Canvas? c = Canvas.Load("Title");
        if (c is null) { game.BeginStage(game.Settings.FirstStage); return; }
        c.ScaleMode = ScaleMode.ReferenceHeight;

        c.FindWidget<Button>("play")!.OnClick = () => { Sound.Play("click", 0.5f); game.BeginStage(game.Settings.FirstStage); };

        var cont = c.FindWidget<Button>("continue")!;
        string last = SaveData.GetString("last");
        cont.Enabled = last.Length > 0;
        cont.Tooltip = last.Length > 0 ? "Pick up at the stage you were last on" : "Nothing to continue yet";
        cont.OnClick = () => game.BeginStage(Assets.Load<StageInfo>(last) ?? game.Settings.FirstStage);

        c.FindWidget<Button>("stages")!.OnClick = () => ShowStages(game);
        c.FindWidget<Button>("settings")!.OnClick = () => ShowSettings(game);
        c.FindWidget<Button>("board")!.OnClick = () => ShowLeaderboard(game);
        c.FindWidget<Button>("about")!.OnClick = () => Ui.Message("Emberfall",
            $"Runs started: {SaveData.GetInt("launches")}\nStars: {TotalStars(game)}/{AllStages(game).Count * 3}\n\nMade with the SAGE engine.");

        var best = c.FindWidget<Label>("best")!;
        best.Text = $"stars {TotalStars(game)}/{AllStages(game).Count * 3}";

        // hover feedback on every button: a text-only tooltip is not enough for a menu
        foreach (Button b in c.FindAll<Button>())
        {
            b.OnHoverEnter = _ => Sound.Play("click", 0.15f, 1.5f);
        }
    }

    // ---- stage select -----------------------------------------------------------------------------------------------

    static void ShowStages(Game game)
    {
        Canvas.Find("Stages")?.Destroy();
        var c = Canvas.Create("Stages", 50);
        c.ScaleMode = ScaleMode.ReferenceHeight;
        var box = Window(c, "Stage select", 460);

        List<StageInfo> stages = AllStages(game);
        int unlocked = Math.Max(0, SaveData.GetInt("unlocked"));
        var items = new List<string>();
        for (int i = 0; i < stages.Count; i++)
        {
            string key = Game.StageKey(stages[i]);
            float best = SaveData.GetFloat("best." + key, -1f);
            string time = best > 0f ? best.ToString("F1", CultureInfo.InvariantCulture) + "s" : "--";
            items.Add(i > unlocked ? $"{i + 1}. {stages[i].Title}   (locked)" : $"{i + 1}. {stages[i].Title}   {SaveData.GetInt("stars." + key)}/3 stars   best {time}");
        }

        var list = box.Add(new ListBox { Items = items, Size = new Vector2(420, 130), FontSize = 20 });
        list.SelectedIndex = Math.Min(unlocked, stages.Count - 1);
        void Play()
        {
            int i = list.SelectedIndex;
            if (i < 0 || i >= stages.Count) return;
            if (i > unlocked) { Ui.Toast("Finish the stage before it first."); return; }
            game.BeginStage(stages[i]);
        }
        list.OnActivated = (_, _) => Play();
        box.Add(Wide("Play selected", Play));
        box.Add(Wide("Back", () => c.Destroy()));
    }

    // ---- settings ---------------------------------------------------------------------------------------------------

    public static void ShowSettings(Game game)
    {
        Canvas.Find("Settings")?.Destroy();
        var c = Canvas.Create("Settings", 60);
        c.ScaleMode = ScaleMode.ReferenceHeight;
        var box = Window(c, "Settings", 540);
        var tabs = box.Add(new TabView { Size = new Vector2(510, 330), FontSize = 18 });

        // audio
        var audio = tabs.AddTab("Audio");
        void Volume(string label, float value, Action<float> set)
        {
            audio.Add(new Label(label));
            audio.Add(new Slider { Min = 0f, Max = 1f, Value = value, Step = 0.05f, ShowValue = true, Size = new Vector2(440, 0), OnChanged = set });
        }
        Volume("Master", Prefs.Master, v => Prefs.Master = v);
        Volume("Music", Prefs.Music, v => Prefs.Music = v);
        Volume("Effects", Prefs.Sfx, v => { Prefs.Sfx = v; Sound.Play("coin", 0.5f); });

        // controls
        var controls = tabs.AddTab("Controls");
        controls.Add(new Label("Move  A D / arrows / left stick\nJump  Space   Dash  " + Prefs.DashKey + "   Aim the dash with W A S D\nPause  Esc   Restart  R   Zoom  Q E   Mute  M") { WrapWidth = 460, TextColor = Ui.Theme.TextDim });
        controls.Add(new Label("Dash key (a key name such as Shift, E, Space, F):"));
        var keyField = controls.Add(new InputField { Placeholder = Prefs.DashKey, Size = new Vector2(240, 0), MaxLength = 12 });
        keyField.OnSubmit = text =>
        {
            if (Prefs.TryRebindDash(text)) Ui.Toast("Dash is now " + Prefs.DashKey);
            Ui.Focus(null);
        };
        controls.Add(new Toggle("On-screen touch controls", Prefs.Touch, on => { Prefs.Touch = on; Ui.Toast("Applies from the next stage"); }) { Style = ToggleStyle.Switch });

        // game
        var play = tabs.AddTab("Game");
        play.Add(new Toggle("Show hints", Prefs.Hints, on => Prefs.Hints = on) { Style = ToggleStyle.Switch });
        play.Add(new Toggle("Screen shake", Prefs.Shake, on => Prefs.Shake = on) { Style = ToggleStyle.Switch });
        var diff = play.Add(new Panel { Layout = Layout.Horizontal, Spacing = 14, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false });
        diff.Add(new Label("Difficulty"));
        string[] names = { "Easy", "Normal", "Hard" };
        for (int i = 0; i < names.Length; i++)
        {
            int level = i;
            diff.Add(new Toggle(names[i], Prefs.Difficulty == i, on => { if (on) Prefs.Difficulty = level; })
            { Style = ToggleStyle.Radio, Group = "difficulty", Tooltip = "Easy has more hearts, Hard has fewer. Applies next stage." });
        }
        var zoom = play.Add(new Panel { Layout = Layout.Horizontal, Spacing = 10, ChildAlign = Align.Center, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false });
        zoom.Add(new Label("Camera zoom"));
        zoom.Add(new Stepper { Min = 0.7f, Max = 1.4f, Step = 0.1f, Value = Prefs.Zoom, Format = "0.0", OnChanged = v => Prefs.Zoom = v });
        var fx = play.Add(new Panel { Layout = Layout.Horizontal, Spacing = 10, ChildAlign = Align.Center, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false });
        fx.Add(new Label("Particles"));
        fx.Add(new Dropdown { Options = ["Low", "Normal", "High"], SelectedIndex = Prefs.Particles, Size = new Vector2(150, 0), OnChanged = (i, _) => Prefs.Particles = i });

        // help
        var help = tabs.AddTab("Help");
        var scroll = help.Add(new ScrollView { Size = new Vector2(470, 240), Fill = Ui.Theme.PanelAlt, Padding = 8 });
        string[] lines =
        {
            "Reach the flag at the end of each stage.",
            "Coins add to your score. Crates hold more.",
            "Stomp slimes and bats from above, or dash through them.",
            "Beacons save your place and refill your hearts.",
            "Keys open the purple door. Look up, look around.",
            "Turrets need a clear line to you. Stay out of it.",
            "Stars: finish, beat the par time, and no deaths with every coin.",
            "Press F3 for the developer overlay.",
        };
        foreach (string line in lines) scroll.Add(new Label(line) { WrapWidth = 430 });

        box.Add(Wide("Close", () => c.Destroy()));
    }

    // ---- pause ------------------------------------------------------------------------------------------------------

    public static void ShowPause(Game game)
    {
        Canvas? c = Canvas.Load("Pause");
        if (c is null) return;
        c.ScaleMode = ScaleMode.ReferenceHeight;
        var stats = c.FindWidget<Label>("stats")!;
        stats.Text = $"{game.Stage?.Title}   {game.StageTime.ToString("F1", CultureInfo.InvariantCulture)}s   deaths {game.Deaths}\n{game.MusicInfo()}";

        c.FindWidget<Button>("resume")!.OnClick = game.Resume;
        c.FindWidget<Button>("restart")!.OnClick = () => { ClosePause(); game.Restart(); };
        c.FindWidget<Button>("settings")!.OnClick = () => ShowSettings(game);
        c.FindWidget<Button>("title")!.OnClick = () => Ui.Dialog("Leave the stage?", "Your progress in this stage will be lost.",
            ("Leave", () => { ClosePause(); game.ShowTitle(); }),
            ("Restart it", () => { ClosePause(); game.Restart(); }),
            ("Stay", null));
    }

    // ---- stage complete -----------------------------------------------------------------------------------------------

    // Shown after every stage, the last one included. Continue (when there is a next stage), Replay, Leaderboard, Back Home.
    public static void ShowComplete(Game game, Game.RunResult r)
    {
        StageInfo? stage = game.Stage;
        StageInfo? next = stage?.Next;
        List<StageInfo> all = AllStages(game);
        int number = Math.Max(0, IndexOf(game, stage)) + 1;
        bool last = next is null;

        var c = Canvas.Create("Complete", 45);
        c.ScaleMode = ScaleMode.ReferenceHeight;
        // Canvas.FadeTo fades the root widget, so start the root at 0. Setting c.Opacity = 0 instead leaves the whole screen invisible.
        c.Root.Opacity = 0f;
        var box = Window(c, last ? "Level beat! All stages cleared" : "Level beat!", 520);

        string time = r.Time.ToString("F1", CultureInfo.InvariantCulture);
        var timeColor = r.Time <= r.Par ? Ui.Theme.Good : Ui.Theme.Text;
        box.Add(new Label($"Stage {number} of {all.Count}: {stage?.Title ?? ""}") { FontSize = 22, TextColor = Ui.Theme.TextDim });
        box.Add(new ProgressBar { Size = new Vector2(240, 22), Segments = 3, Value = r.Stars / 3f, Smooth = true, FillColor = Ui.Theme.Warn, Tooltip = $"{r.Stars} of 3 stars" });
        box.Add(new Label($"{r.Stars} of 3 stars") { FontSize = 18, TextColor = Ui.Theme.Warn });
        box.Add(new Label($"Time {time}s  (par {r.Par:0}s)") { FontSize = 22, TextColor = timeColor });
        box.Add(new Label($"Coins {r.Coins}/{r.CoinsTotal}     Deaths {r.Deaths}") { FontSize = 22 });
        box.Add(new Label($"Score {r.Score}") { FontSize = 26, TextColor = Ui.Theme.Warn });
        if (r.NewBest) box.Add(new Label("New best time!") { TextColor = Ui.Theme.Good });
        if (last) box.Add(new Label($"Total stars {TotalStars(game)}/{all.Count * 3}") { FontSize = 20, TextColor = Ui.Theme.Good });

        var save = new Panel { Layout = Layout.Horizontal, Spacing = 8, ChildAlign = Align.Center, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false };
        box.Add(save);
        var name = save.Add(new InputField { Placeholder = "Name for the leaderboard", MaxLength = 12, Size = new Vector2(300, 0) });
        Button? saveButton = null;
        saveButton = save.Add(new Button("Save score", () =>
        {
            Sound.Play("click", 0.5f);
            SubmitScore(name.Text, r.Score, stage?.Title ?? "");
            saveButton!.Enabled = false;
            Ui.Toast("Score saved");
        }) { MinSize = new Vector2(150, 0) });

        box.Add(new Spacer(0f, 4f));
        if (next is not null) box.Add(Wide("Continue To Next Level", () => game.BeginStage(next), 340));

        var row = new Panel { Layout = Layout.Horizontal, Spacing = 8, ChildAlign = Align.Center, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false };
        box.Add(row);
        row.Add(Wide("Replay", game.Restart, 150));
        row.Add(Wide("Go to Leaderboard", () => ShowLeaderboard(game), 190));
        row.Add(Wide("Back Home", game.ShowTitle, 150));

        c.FadeTo(1f, 0.5f);
        Log("game", "Level beat screen shown for", stage?.Title ?? "?", "| next:", next?.Title ?? "none");
    }

    // ---- leaderboard ------------------------------------------------------------------------------------------------

    record struct Entry(string Name, int Score, string Stage);

    static List<Entry> LoadScores()
    {
        var list = new List<Entry>();
        foreach (string row in SaveData.GetString("scores").Split(';', StringSplitOptions.RemoveEmptyEntries))
        {
            string[] p = row.Split('|');
            if (p.Length == 3 && int.TryParse(p[1], NumberStyles.Integer, CultureInfo.InvariantCulture, out int s)) list.Add(new Entry(p[0], s, p[2]));
        }
        return list;
    }

    static void SubmitScore(string name, int score, string stage)
    {
        name = new string(name.Where(ch => ch != '|' && ch != ';').ToArray()).Trim();
        if (name.Length == 0) name = "anon";
        var list = LoadScores();
        list.Add(new Entry(name, score, stage));
        var top = list.OrderByDescending(e => e.Score).Take(10).Select(e => $"{e.Name}|{e.Score.ToString(CultureInfo.InvariantCulture)}|{e.Stage}");
        SaveData.SetString("scores", string.Join(';', top));
        SaveData.Save();
    }

    static void ShowLeaderboard(Game game)
    {
        Canvas.Find("Board")?.Destroy();
        var c = Canvas.Create("Board", 50);
        c.ScaleMode = ScaleMode.ReferenceHeight;
        var box = Window(c, "Leaderboard", 440);

        List<Entry> scores = LoadScores();
        var rows = scores.Select((e, i) => $"{i + 1}. {e.Name}   {e.Score}   {e.Stage}").ToList();
        if (rows.Count == 0) rows.Add("No scores yet. Finish a stage.");
        box.Add(new ListBox { Items = rows, Size = new Vector2(400, 220), FontSize = 20 });
        box.Add(Wide("Clear scores", () => Ui.Confirm("Clear scores?", "This cannot be undone.", () =>
        {
            SaveData.DeleteKey("scores");
            ShowLeaderboard(game);
        })));
        box.Add(Wide("Back", () => c.Destroy()));
    }
}
