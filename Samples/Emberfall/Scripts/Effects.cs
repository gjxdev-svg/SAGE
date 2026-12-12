// Sparks, rings, afterimages and floating text. Sparks are plain sprites with a Mover and a Lifetime, no script needed.
public static class Effects
{
    sealed class FloatText
    {
        public string Text = "";
        public Vector2 At;
        public Color Tint;
        public float Age;
    }

    static readonly List<FloatText> s_popups = [];

    public static void Burst(Vector2 at, Color color, int count)
    {
        int n = Math.Max(1, (int)(count * Prefs.ParticleScale));
        for (int i = 0; i < n; i++)
        {
            Entity spark = Spawn("Spark", at.X, at.Y, 0.16f, 0.16f, 1, 8);
            spark.SetColor(color);
            Vector2 d = RandomDirection();
            spark.MoveBy(d.X * RandomNumber(1.5f, 5f), d.Y * RandomNumber(1f, 6f) + 1f, spin: RandomNumber(-360f, 360f));
            spark.DestroyAfter(RandomNumber(0.3f, 0.7f));
        }
    }

    public static void Dust(Vector2 at)
    {
        int n = Math.Max(1, (int)(4 * Prefs.ParticleScale));
        for (int i = 0; i < n; i++)
        {
            Entity puff = Spawn("Spark", at.X + RandomNumber(-0.3f, 0.3f), at.Y, 0.2f, 0.2f, 1, 7);
            puff.SetColor(0.7f, 0.65f, 0.6f, 0.6f);
            puff.MoveBy(RandomNumber(-1.5f, 1.5f), RandomNumber(0.2f, 1f));
            puff.DestroyAfter(0.3f);
        }
    }

    public static void Ring(Vector2 at, Color color)
    {
        int n = Math.Max(4, (int)(10 * Prefs.ParticleScale));
        for (int i = 0; i < n; i++)
        {
            Vector2 dir = Vector2.FromAngle(i * 360f / n);
            Entity spark = Spawn("Spark", at.X, at.Y, 0.14f, 0.14f, 1, 8);
            spark.SetColor(color);
            spark.MoveBy(dir.X * 3.5f, dir.Y * 1.2f);
            spark.DestroyAfter(0.25f);
        }
    }

    public static void Rise(Vector2 at)
    {
        if (Prefs.Particles == 0) return;
        Entity mote = Spawn("Spark", at.X, at.Y, 0.12f, 0.12f, 1, 6);
        mote.SetColor(0.6f, 0.9f, 1f, 0.7f);
        mote.MoveBy(RandomNumber(-0.3f, 0.3f), RandomNumber(4f, 7f));
        mote.DestroyAfter(0.9f);
    }

    public static void Ghost(Entity source)
    {
        Vector2 p = source.Position();
        Entity g = Spawn("Ghost", p.X, p.Y, 0.9f, 0.9f, LevelBuilder.Cell.Player, 4);
        g.SetColor(0.5f, 0.8f, 1f, 0.6f);
        g.AddScript("Fader");
    }

    public static void Popup(Vector2 at, string text, Color color) =>
        s_popups.Add(new FloatText { Text = text, At = at, Tint = color });

    public static void Clear() => s_popups.Clear();

    public static void Tick(float dt)
    {
        for (int i = s_popups.Count - 1; i >= 0; i--)
        {
            s_popups[i].Age += dt;
            if (s_popups[i].Age > 1.2f) s_popups.RemoveAt(i);
        }
    }

    public static void DrawPopups(Game game)
    {
        float size = 24f * ScreenDensity();
        foreach (FloatText p in s_popups)
        {
            Vector2 s = game.WorldToScreen(p.At + new Vector2(0f, p.Age * 1.4f));
            float a = 1f - Maths.InverseLerp(0.6f, 1.2f, p.Age);
            Vector2 m = MeasureText(p.Text, size);
            DrawText(p.Text, s.X - m.X * 0.5f + 2f, s.Y - 2f, size, new Vector4(0f, 0f, 0f, 0.6f * a), 14);
            DrawText(p.Text, s.X - m.X * 0.5f, s.Y, size, p.Tint.WithAlpha(a), 15);
        }
    }
}
