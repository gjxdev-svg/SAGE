// A custom widget: a thin strip showing the whole stage with the player, beacons and the goal on it.
public class MiniMap : Widget
{
    protected override Vector2 ContentSize() => new(240f, 30f);

    protected override void Render(Painter p)
    {
        Game? game = Game.Current;
        if (game?.Level is null) return;

        var theme = p.Theme;
        p.Box(Bounds, new Vector4(0f, 0f, 0f, 0.45f));
        p.Border(Bounds, theme.Border);

        Rect inner = Bounds.Inset(4f);
        Vector2 size = game.Level.Size;
        Vector2 Map(Vector2 w) => new(inner.X + w.X / size.X * inner.W, inner.Bottom - w.Y / size.Y * inner.H);
        void Dot(Vector2 w, float s, Vector4 c)
        {
            Vector2 m = Map(w);
            p.Box(new Rect(m.X - s * 0.5f, m.Y - s * 0.5f, s, s), c);
        }

        p.PushClip(inner);
        foreach (Vector2 b in game.Level.Beacons) Dot(b, 4f, theme.Warn);
        Dot(game.Level.Goal, 6f, theme.Good);
        if (game.Player.Exists) Dot(game.Player.Position(), 5f, theme.Accent);
        p.PopClip();
    }
}
