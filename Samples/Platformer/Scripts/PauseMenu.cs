/// <summary>
/// A menu that is not built in code: the layout lives in Assets/UI/PauseMenu.ui and the script only finds the widgets
/// by name and gives them behavior. Press F7 to open or close it.
/// </summary>
public static class PauseMenu
{
    public static void Toggle()
    {
        var open = Canvas.Find("PauseMenu");
        if (open != null) { open.Destroy(); Clock.Scale = 1f; return; }

        var menu = Canvas.Load("PauseMenu");
        if (menu == null) return;
        Clock.Scale = 0f;
        menu.FindWidget<Button>("resume")!.OnClick = Toggle;
        menu.FindWidget<Button>("restart")!.OnClick = () => { Toggle(); Game.Current?.Restart(); };
        var music = menu.FindWidget<Slider>("music")!;
        music.Value = Mixer.Music;
        music.OnChanged = v => Mixer.Music = v;
        var hints = menu.FindWidget<Toggle>("hints")!;
        hints.Checked = Game.Current?.ShowHints ?? true;
        hints.OnChanged = on => { if (Game.Current != null) Game.Current.ShowHints = on; };
    }
}
