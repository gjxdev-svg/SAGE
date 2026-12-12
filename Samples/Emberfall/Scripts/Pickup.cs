// Coins, hearts and the key. They bob in place; coins also fly toward the player when close.
public sealed class Pickup : Script
{
    enum Kind { Coin, Heart, Key }

    Kind _kind;
    float _baseY, _phase;
    bool _taken, _magnet;

    void Start()
    {
        _kind = ThisObject.Is("Heart") ? Kind.Heart : ThisObject.Is("Key") ? Kind.Key : Kind.Coin;
        Vector2 p = Position();
        _baseY = p.Y;
        _phase = p.X * 0.7f;
    }

    void Update()
    {
        Game? game = Game.Current;
        if (_taken || game is null) return;
        Vector2 p = Position();

        if (!_magnet)
        {
            float t = GameTime();
            SetPosition(p.X, _baseY + 0.08f * MathF.Sin(t * 4f + _phase));
            if (_kind == Kind.Coin) SetSize(0.7f * (0.1f + 0.9f * MathF.Abs(MathF.Cos(t * 3f + _phase))), 0.7f);
            else SetSize(0.65f + 0.05f * MathF.Sin(t * 6f), 0.65f + 0.05f * MathF.Sin(t * 6f));
        }

        if (!game.Player.Exists || game.State != Game.Mode.Playing) return;
        Vector2 q = game.Player.Position();
        float d = Distance(p, q);
        if (_kind == Kind.Coin && d < 3f)
        {
            _magnet = true;
            SetSize(0.7f, 0.7f);
            ThisObject.MoveTowards(q, (6f + (3f - d) * 6f) * DeltaTime());
        }
        if (d < 0.65f) Collect(game, p);
    }

    void Collect(Game game, Vector2 at)
    {
        _taken = true;
        switch (_kind)
        {
            case Kind.Coin: game.AddCoin(at); break;
            case Kind.Heart: game.AddHeart(at); break;
            case Kind.Key: game.GiveKey(at); break;
        }
        Destroy();
    }
}
