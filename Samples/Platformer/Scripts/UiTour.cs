/// <summary>
/// Every UI widget in one window, built from code. Press F6 in the game to open or close it.
/// Read it as a cookbook: each block makes one widget and hooks up what it does.
/// </summary>
public static class UiTour
{
    public static void Toggle()
    {
        var existing = Canvas.Find("Tour");
        if (existing != null) { existing.Destroy(); return; }
        Build();
    }

    static void Build()
    {
        var canvas = Canvas.Create("Tour", sortOrder: 10);
        var window = canvas.Add(new Panel
        {
            Anchor = Anchor.Center, Size = new Vector2(520, 0), BorderColor = Ui.Theme.Border, Padding = 12, Layout = Layout.Vertical, Spacing = 8
        });
        window.Add(new Label("UI tour  (F6 closes)") { FontSize = 22 });
        window.Add(new Separator());

        var tabs = window.Add(new TabView { Size = new Vector2(496, 370) });

        // ---- page 1: buttons and toggles ----
        var basics = tabs.AddTab("Basics");
        var status = basics.Add(new Label("Nothing pressed yet") { TextColor = Ui.Theme.TextDim });
        basics.Add(new Button("Play a sound", () => { Sound.Play("coin"); status.Text = "Button pressed"; }) { Tooltip = "Plays Assets/Audio/coin.wav" });
        basics.Add(new Toggle("Checkbox", true, on => status.Text = $"Checkbox: {on}"));
        basics.Add(new Toggle("Switch", false, on => status.Text = $"Switch: {on}") { Style = ToggleStyle.Switch });
        var radios = basics.Add(new Panel { Layout = Layout.Horizontal, Spacing = 16, Fill = new Vector4(0, 0, 0, 0), BlocksPointer = false });
        foreach (string choice in new[] { "Easy", "Normal", "Hard" })
            radios.Add(new Toggle(choice, choice == "Normal", on => { if (on) status.Text = $"Difficulty: {choice}"; }) { Style = ToggleStyle.Radio, Group = "difficulty" });

        // ---- page 2: values ----
        var values = tabs.AddTab("Values");
        var bar = values.Add(new ProgressBar { Value = 0.65f, ShowText = true, Smooth = true });
        values.Add(new Slider { Min = 0, Max = 1, Value = 0.65f, ShowValue = true, OnChanged = v => bar.Value = v });
        values.Add(new ProgressBar { Value = 0.7f, Segments = 10, FillColor = Ui.Theme.Good });
        values.Add(new Stepper { Min = 0, Max = 10, Value = 3, OnChanged = v => Sound.Play("jump", 0.4f, 0.8f + v * 0.05f) });
        values.Add(new Label("Master volume"));
        values.Add(new Slider { Min = 0, Max = 1, Value = Mixer.Master, OnChanged = v => Mixer.Master = v });

        // ---- page 3: text and choices ----
        var text = tabs.AddTab("Text");
        var echo = text.Add(new Label("(type below, press Enter)") { TextColor = Ui.Theme.TextDim });
        text.Add(new InputField { Placeholder = "Your name", OnSubmit = s => echo.Text = $"Hello, {s}!" });
        text.Add(new InputField { Placeholder = "Password", Password = true });
        text.Add(new Dropdown { Options = ["Warrior", "Mage", "Rogue"], OnChanged = (i, s) => echo.Text = $"Class: {s}" });

        // ---- page 4: lists ----
        var lists = tabs.AddTab("Lists");
        lists.Layout = Layout.Horizontal;
        lists.Add(new ListBox { Items = Enumerable.Range(1, 20).Select(i => $"Item {i}").ToList(), Size = new Vector2(200, 200), OnSelected = (i, s) => Toast($"Picked {s}") });
        var scroll = lists.Add(new ScrollView { Size = new Vector2(240, 200), Fill = Ui.Theme.PanelAlt, Padding = 6 });
        for (int i = 1; i <= 12; i++) scroll.Add(new Button($"Scroll button {i}", () => Toast($"Button {i}")));

        window.Add(new Button("Show a dialog", () => Ui.Confirm("Quit?", "Dialogs are modal: the game behind ignores clicks until you answer.", () => Toast("You said yes"), () => Toast("You said no"))));
    }

    static void Toast(string s) => Ui.Toast(s);
}
