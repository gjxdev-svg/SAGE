// Sits on the wall and watches. Takes a moment to wind up before every shot, so you can duck out of sight.
public sealed class Turret : Script
{
    float _range = 15f, _boltSpeed = 9f, _cooldown, _hurtTimer;
    int _health = 3;
    bool _seen;
    Color _tint = new(1f, 0.45f, 0.35f);

    void Start()
    {
        AddPhysics(BodyType.Static);
        AddCollider(0.9f, 0.9f);
        EnemyStats? s = Game.Current?.Settings.Turret;
        if (s is not null)
        {
            _range = s.Range; _boltSpeed = s.Speed; _health = s.Health;
            _tint = new Color(s.Tint.X, s.Tint.Y, s.Tint.Z);
            ThisObject.SetColor(_tint);
        }
        // five looks a second is plenty, rays are not free
        InvokeRepeating(nameof(Think), 0.4f, 0.2f);
    }

    void OnDisable() => CancelInvoke();
    void OnDestroy() => CancelInvoke();

    void Update()
    {
        _cooldown -= DeltaTime();
        _hurtTimer -= DeltaTime();
    }

    void Think()
    {
        Game? game = Game.Current;
        if (game is null || game.State != Game.Mode.Playing || !game.Player.Exists) return;
        Vector2 me = Position(), to = game.Player.Position() - me;
        _seen = false;
        if (to.magnitude < _range)
        {
            RaycastHit2D hit = Probe.Raycast(me, to, to.magnitude + 0.5f, ThisObject);
            _seen = hit.hit && hit.entity.Id == game.Player.Id;
        }
        Flip(to.X < 0f);
        if (_seen && _cooldown <= 0f && !IsInvoking(nameof(Fire)))
        {
            SetColor(1f, 1f, 0.5f);     // wind-up flash
            Invoke(nameof(Fire), 0.4f);
        }
    }

    void Fire()
    {
        Game? game = Game.Current;
        ThisObject.SetColor(_tint);
        if (game is null || !game.Player.Exists || game.State != Game.Mode.Playing) return;
        _cooldown = 1.4f;

        Vector2 me = Position();
        Vector2 dir = (game.Player.Position() - me).normalized;
        Entity bolt = Spawn("Bolt", me.X + dir.X * 0.7f, me.Y + dir.Y * 0.7f, 0.3f, 0.3f, LevelBuilder.Cell.Coin, 6);
        bolt.SetColor(1f, 0.4f, 0.3f);
        bolt.AddPhysics(BodyType.Dynamic, gravity: 0f, fixedRotation: true);
        bolt.AddCircleCollider(0.14f);
        bolt.SetVelocity(dir.X * _boltSpeed, dir.Y * _boltSpeed);
        bolt.AddScript("Bolt");
        bolt.DestroyAfter(4f);

        float pan = Maths.Clamp((me.X - CameraPosition().X) / CameraHalfSize().X, -1f, 1f);
        Sound.Play("shoot", 0.6f, 1f, pan);
    }

    public void Damage(int amount)
    {
        if (_hurtTimer > 0f) return;
        _hurtTimer = 0.3f;
        _health -= amount;
        Effects.Burst(Position(), _tint, 10);
        Sound.PlayAt("smash", Position());
        if (_health > 0) return;
        Game.Current?.AddScore(400, Position());
        Destroy();
    }
}
