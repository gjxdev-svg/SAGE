// A column of air above it. Anything with a body gets pushed up, the player gets a speed cap so they hover rather than rocket.
public sealed class Fan : Script
{
    Voice? _hum;
    float _spin;

    void Start()
    {
        AddPhysics(BodyType.Static);
        AddTriggerBox(1.6f, 11f, 0f, 5f);
        // the ember crackle pitched way down makes a decent rumble
        _hum = Sound.PlayAt("embers", Position(), 0.5f, 2f, 14f, 0.55f);
        _hum.Loop = true;
        InvokeRepeating(() => Effects.Rise(Position() + new Vector2(RandomNumber(-0.6f, 0.6f), 0.3f)), 0.2f, 0.16f);
    }

    void Update()
    {
        _spin += DeltaTime();
        SetSize(1f + 0.2f * MathF.Sin(_spin * 12f), 0.6f);
    }

    void OnTriggerStay2D(Entity other)
    {
        if (other.Id == 0) return;
        float mass = other.Mass();
        if (mass <= 0f) return;                    // kinematic things have no mass, leave them alone
        float g = MathF.Abs(Game.Current?.CurrentGravity ?? -32f);
        other.AddForce(new Vector2(0f, mass * (g + 20f)));
        Vector2 v = other.Velocity();
        if (v.Y > 9f) other.SetVelocity(v.X, 9f);
    }

    void OnDestroy() => _hum?.Stop();
}
