// Shows its text above itself while the player is close. The text comes from a ";hint" line in the map.
public sealed class Signpost : Script
{
    string _text = "";
    float _alpha;

    void Start() => _text = Game.Current?.TextFor(ThisObject) ?? "";

    void Update()
    {
        Game? game = Game.Current;
        bool near = game is not null && game.Player.Exists && Prefs.Hints && ThisObject.DistanceTo(game.Player) < 4f;
        _alpha = Maths.MoveTowards(_alpha, near ? 1f : 0f, 5f * Clock.UnscaledDeltaTime);
    }

    void Draw()
    {
        Game? game = Game.Current;
        if (game is null || _alpha <= 0.01f || _text.Length == 0) return;
        Vector2 at = game.WorldToScreen(Position() + new Vector2(0f, 1.5f));
        float size = 21f * ScreenDensity();
        Vector2 m = MeasureText(_text, size);
        float x = Maths.Clamp(at.X - m.X * 0.5f, 12f, ScreenSize().X - m.X - 12f);
        DrawText(_text, x + 2f, at.Y - 2f, size, new Vector4(0f, 0f, 0f, 0.7f * _alpha), 11);
        DrawText(_text, x, at.Y, size, new Vector4(1f, 0.95f, 0.8f, _alpha), 12);
    }
}
