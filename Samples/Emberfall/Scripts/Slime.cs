using System.Collections;

// Walks back and forth, turns at ledges and walls. Numbers come from the EnemyStats asset.
public sealed class Slime : Script
{
    float _startX, _dir = 1f, _speed = 1.7f, _range = 3.5f, _hurtTimer;
    int _health = 1;
    bool _dying;
    Color _tint = Color.white;

    void Start()
    {
        _startX = Position().X;
        AddPhysics(fixedRotation: true);
        AddCollider(0.8f, 0.7f, offsetY: -0.1f, friction: 0f);

        EnemyStats? s = Game.Current?.Settings.Slime;
        if (s is null) return;
        _speed = s.Speed; _range = s.Range; _health = s.Health;
        _tint = new Color(s.Tint.X, s.Tint.Y, s.Tint.Z);
        ThisObject.SetColor(_tint);
    }

    void Update() => _hurtTimer -= DeltaTime();

    void FixedUpdate()
    {
        if (_dying) return;
        Vector2 p = Position();
        if (p.X > _startX + _range) _dir = -1f;
        if (p.X < _startX - _range) _dir = 1f;

        // two short rays: floor ahead, wall ahead
        RaycastHit2D floor = Probe.Raycast(p + new Vector2(_dir * 0.5f, 0f), new Vector2(0f, -1f), 0.9f, ThisObject);
        RaycastHit2D wall = Probe.Raycast(p, new Vector2(_dir, 0f), 0.6f, ThisObject);
        if ((!floor.hit && ThisObject.OnGround()) || wall.hit) _dir = -_dir;

        SetVelocity(_dir * _speed, Velocity().Y);
        Flip(_dir < 0f);
    }

    public void Damage(int amount)
    {
        if (_dying || _hurtTimer > 0f) return;
        _hurtTimer = 0.3f;
        _health -= amount;
        Effects.Burst(Position(), _tint, 10);
        Sound.PlayAt("stomp", Position(), 0.8f);
        if (_health > 0) return;
        _dying = true;
        Game.Current?.AddScore(200, Position());
        Destroy();
    }
}
