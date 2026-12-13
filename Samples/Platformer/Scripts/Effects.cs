/// <summary>Small sparks. Each one is a tiny sprite with a Mover component (drifts, spins) and a Lifetime (disappears).</summary>
public static class Effects
{
    public static void Burst(Vector2 at, float r, float g, float b, int count)
    {
        for (int i = 0; i < count; i++)
        {
            Entity spark = Spawn("Spark", at.X, at.Y, 0.18f, 0.18f, 1, 8);
            spark.SetColor(r, g, b);
            spark.MoveBy(RandomNumber(-4f, 4f), RandomNumber(1f, 6f), spin: RandomNumber(-360f, 360f));
            spark.DestroyAfter(RandomNumber(0.3f, 0.7f));
        }
    }
}
