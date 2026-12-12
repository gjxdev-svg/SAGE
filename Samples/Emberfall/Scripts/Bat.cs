// Hangs around its start point. Wakes up when the player is close and in plain view, chases, and gives up if it loses them.
public sealed class Bat : Script
{
    enum Mode { Idle, Chase, Return }

    Mode _mode;
    Vector2 _home, _vel;
    float _speed = 3.2f, _sight = 7.5f, _leash = 9f, _lostTimer, _hurtTimer, _phase;
    int _health = 2;
    bool _dying;
    Color _tint = Color.white;

    void Start()
    {
        _home = Position();
        _phase = _home.X;
        AddPhysics(BodyType.Dynamic, gravity: 0f, fixedRotation: true, damping: 1f);
        AddCircleCollider(0.35f);

        EnemyStats? s = Game.Current?.Settings.Bat;
        if (s is null) return;
        _speed = s.Speed; _sight = s.Sight; _leash = s.Range + 2f; _health = s.Health;
        _tint = new Color(s.Tint.X, s.Tint.Y, s.Tint.Z);
        ThisObject.SetColor(_tint);
    }

    void Update() => _hurtTimer -= DeltaTime();

    void FixedUpdate()
    {
        Game? game = Game.Current;
        if (_dying || game is null || !game.Player.Exists || game.State != Game.Mode.Playing) return;

        float dt = DeltaTime();
        Vector2 me = Position(), you = game.Player.Position();
        bool sees = Distance(me, you) < _sight && ClearView(me, you, game.Player);

        switch (_mode)
        {
            case Mode.Idle:
                SetVelocity(0f, MathF.Sin(Clock.FixedElapsed * 2f + _phase) * 0.6f);
                if (sees)
                {
                    _mode = Mode.Chase;
                    Sound.PlayAt("flap", me, 0.6f, 2f, 14f, 0.7f);
                }
                break;

            case Mode.Chase:
                _lostTimer = sees ? 0f : _lostTimer + dt;
                _vel = Vector2.MoveTowards(_vel, (you - me).normalized * _speed, 14f * dt);
                SetVelocity(_vel.X, _vel.Y);
                if (_lostTimer > 2f || Distance(me, _home) > _leash) _mode = Mode.Return;
                break;

            case Mode.Return:
                _vel = Vector2.MoveTowards(_vel, (_home - me).normalized * _speed, 14f * dt);
                SetVelocity(_vel.X, _vel.Y);
                if (sees) _mode = Mode.Chase;
                else if (Distance(me, _home) < 0.3f) { _mode = Mode.Idle; _vel = Vector2.zero; }
                break;
        }
        Flip(Velocity().X < -0.1f);
    }

    // nothing solid between us and the player
    bool ClearView(Vector2 from, Vector2 to, Entity player)
    {
        Vector2 d = to - from;
        RaycastHit2D hit = Probe.Raycast(from, d, d.magnitude, ThisObject);
        return !hit.hit || hit.entity.Id == player.Id;
    }

    public void Damage(int amount)
    {
        if (_dying || _hurtTimer > 0f) return;
        _hurtTimer = 0.3f;
        _health -= amount;
        Effects.Burst(Position(), _tint, 10);
        Sound.PlayAt("stomp", Position(), 0.8f, 2f, 14f, 1.3f);
        if (_health > 0) { _mode = Mode.Chase; return; }
        _dying = true;
        Game.Current?.AddScore(300, Position());
        Destroy();
    }
}
