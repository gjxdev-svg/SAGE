/// <summary>A coin: bobs, spins (by changing its width) and is collected when the player touches it.</summary>
public sealed class Coin : Script
{
    float _baseY, _phase;

    void Start() { _baseY = Position().Y; _phase = Position().X * 0.7f; }

    void Update()
    {
        float t = GameTime();
        Vector2 p = Position();
        SetPosition(p.X, _baseY + 0.08f * MathF.Sin(t * 4f + _phase));
        SetSize(0.8f * MathF.Abs(MathF.Cos(t * 3f + _phase)) + 0.06f, 0.8f);

        Game? game = Game.Current;
        if (game is null || !game.Player.Exists) return;
        Vector2 q = game.Player.Position();
        if (MathF.Abs(p.X - q.X) < 0.65f && MathF.Abs(p.Y - q.Y) < 0.75f)
        {
            game.AddCoin();
            Destroy();
        }
    }
}
