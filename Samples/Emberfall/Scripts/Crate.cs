// Pushable box. A dash (or Smash() sent from anywhere) breaks it and drops a few coins.
public sealed class Crate : Script
{
    bool _smashed;

    void Start()
    {
        AddPhysics(BodyType.Dynamic, damping: 0.1f);
        AddCollider(0.96f, 0.96f, bounce: 0.05f);
    }

    void Hit(Entity other)
    {
        if (Velocity().magnitude > 8f) Sound.PlayAt("land", Position(), 0.7f);
    }

    void Smash()
    {
        if (_smashed) return;
        _smashed = true;
        Vector2 p = Position();
        Sound.PlayAt("smash", p);
        Effects.Burst(p, new Color(0.65f, 0.45f, 0.25f), 12);
        Game.Current?.Shake(0.15f);
        for (int i = RandomInt(1, 4); i > 0; i--)
        {
            Entity coin = Spawn("Coin", p.X + RandomNumber(-0.5f, 0.5f), p.Y + RandomNumber(0f, 0.6f), 0.7f, 0.7f, LevelBuilder.Cell.Coin, 2);
            coin.AddScript("Pickup");
            Game.Current?.RegisterBonusCoin(coin);
        }
        Destroy();
    }
}
