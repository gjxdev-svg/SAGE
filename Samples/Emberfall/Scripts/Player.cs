// Run, jump (coyote time, jump buffer, one air jump), dash, stomp, take damage.
public sealed class Player : Script
{
    float _coyote, _jumpBuffer, _jumpHold, _launchTime, _dashLeft, _dashCooldown, _dashRequest;
    float _squash, _invuln, _blink, _ghostTimer, _platformTimer, _facing = 1f;
    int _airJumps, _stompChain;
    bool _wasGrounded, _inWind, _pushing;
    Vector2 _dashDir, _platformVel;

    public float Facing => _facing;
    public bool Dashing => _dashLeft > 0f;
    public bool Invulnerable => _invuln > 0f;

    // 0 while the dash is cooling down, 1 when it is ready again. The HUD bar reads this.
    public float DashReady
    {
        get
        {
            float total = Game.Current?.Settings.DashCooldown ?? 0.55f;
            return 1f - Maths.Clamp01(_dashCooldown / MathF.Max(0.01f, total));
        }
    }

    void OnEnable()
    {
        _jumpBuffer = _dashRequest = _dashLeft = _launchTime = 0f;
        _stompChain = 0;
    }

    public void Respawned()
    {
        _invuln = 1.2f;
        _airJumps = Game.Current?.Settings.AirJumps ?? 1;
        Self.SetColor(Color.white);   // called from Game, so ThisObject would be the wrong object
    }

    void Update()
    {
        Game? game = Game.Current;
        if (game is null) return;
        float dt = DeltaTime();

        if (game.State == Game.Mode.Playing && !Ui.WantsKeyboard)
        {
            if (Actions.Jump.Pressed || Hud.TakeTouchJump()) _jumpBuffer = game.Settings.JumpBuffer;
            if (Actions.Dash.Pressed || Hud.TakeTouchDash()) _dashRequest = 0.12f;   // forgiving: a dash pressed slightly early still fires
        }
        _dashRequest -= dt;

        ThisObject.Flip(_facing < 0f);

        // squash and stretch, eases back to 1
        _squash *= MathF.Max(0f, 1f - 12f * dt);
        ThisObject.SetSize(0.9f * (1f + _squash), 0.9f * (1f - _squash));

        if (_invuln > 0f)
        {
            _invuln -= dt;
            _blink += dt * 18f;
            ThisObject.SetColor(Color.white.WithAlpha(0.35f + 0.65f * (0.5f + 0.5f * MathF.Sin(_blink))));
            if (_invuln <= 0f) ThisObject.SetColor(Color.white);
        }
        else if (Dashing) ThisObject.SetColor(Color.Lerp(Color.white, Color.cyan, 0.7f));
        else ThisObject.SetColor(Color.white);
    }

    void FixedUpdate()
    {
        Game? game = Game.Current;
        if (game is null) return;
        GameConfig cfg = game.Settings;
        float dt = DeltaTime();
        bool live = game.State == Game.Mode.Playing;

        Vector2 v = Velocity();
        bool grounded = ThisObject.OnGround();
        float move = live ? Maths.Clamp(Actions.Move.Value + Hud.TouchMove, -1f, 1f) : 0f;
        if (MathF.Abs(move) > 0.1f) _facing = move < 0f ? -1f : 1f;

        _coyote = grounded ? cfg.CoyoteTime : _coyote - dt;
        _jumpBuffer -= dt;
        _jumpHold -= dt;
        _launchTime -= dt;
        _dashLeft -= dt;
        _dashCooldown -= dt;
        _platformTimer -= dt;
        if (grounded) _airJumps = cfg.AirJumps;
        if (grounded && !_wasGrounded)
        {
            _squash = 0.25f;
            _stompChain = 0;
            Sound.Play("land", 0.35f);
            Effects.Dust(Position() + new Vector2(0f, -0.45f));
        }
        _wasGrounded = grounded;

        if (live && _dashRequest > 0f && _dashCooldown <= 0f) StartDash(cfg);

        if (_dashLeft > 0f)
        {
            v = _dashDir * cfg.DashSpeed;
            _ghostTimer -= dt;
            if (_ghostTimer <= 0f) { Effects.Ghost(ThisObject); _ghostTimer = 0.03f; }
            SmashAhead();
        }
        else
        {
            float carry = _platformTimer > 0f ? _platformVel.X : 0f;
            float accel = grounded ? cfg.GroundAcceleration : cfg.AirAcceleration;
            v.X = Approach(v.X, move * cfg.MoveSpeed + carry, accel * dt);

            bool wantJump = live && _jumpBuffer > 0f;
            if (wantJump && _coyote > 0f) Jump(cfg, ref v, 1f);
            else if (wantJump && _airJumps > 0)
            {
                _airJumps--;
                Jump(cfg, ref v, 0.88f);
                Sound.Play("flap", 0.5f);
                Effects.Ring(Position() + new Vector2(0f, -0.4f), new Color(0.8f, 0.9f, 1f));
            }

            // let go of jump (or run out of hold time) and the rise gets cut; falling pulls harder
            bool cut = !Actions.Jump.Held && !Hud.TouchJumpHeld || _jumpHold <= 0f;
            if (v.Y > 0f && cut && _launchTime <= 0f && !_inWind) v.Y *= 0.85f;
            else if (v.Y < 0f) v.Y += game.CurrentGravity * (cfg.FallMultiplier - 1f) * dt;
        }

        if (v.Y < -28f) v.Y = -28f;
        SetVelocity(v.X, v.Y);

        if (_pushing && grounded && RandomChance(0.1f)) Effects.Dust(Position() + new Vector2(0.3f * _facing, -0.45f));
        _pushing = false;

        if (Position().Y < -6f) game.KillPlayer("fell into a pit");
    }

    void Jump(GameConfig cfg, ref Vector2 v, float scale)
    {
        v.Y = cfg.JumpSpeed * scale;
        _jumpBuffer = 0f;
        _coyote = 0f;
        _jumpHold = cfg.JumpHoldTime;
        _squash = -0.2f;
        Sound.PlayVaried("jump", 0.55f);
    }

    void StartDash(GameConfig cfg)
    {
        Vector2 aim = Actions.Steer.Value;
        _dashDir = aim.magnitude < 0.3f ? new Vector2(_facing, 0f) : Vector2.ClampMagnitude(aim, 1f).normalized;
        _dashLeft = cfg.DashTime;
        _dashCooldown = cfg.DashCooldown;
        _dashRequest = 0f;
        Sound.Play("dash", 0.7f);
        Rumble(0.3f, 0.1f);
        Game.Current?.Shake(0.12f);
    }

    // anything breakable in front of a dash gets hit
    void SmashAhead()
    {
        Vector2 center = Position() + _dashDir * 0.6f;
        foreach (Entity e in Probe.OverlapBoxAll(center, new Vector2(1.5f, 1.3f)))
        {
            if (e.Id == 0 || e.Id == Self.Id) continue;
            if (e.Is("Crate")) e.SendMessage("Smash");
            else if (e.Is("Slime") || e.Is("Bat") || e.Is("Turret")) e.SendMessage("Damage", 2);
        }
    }

    // pad and stomp bounces: the variable-height cut is skipped while the launch lasts
    public void Launch(float speed)
    {
        // Self, not Velocity(): pads and the game call this from their own scripts
        Vector2 v = Self.Velocity();
        Self.SetVelocity(v.X, speed);
        _launchTime = speed / 32f;
        _squash = -0.25f;
    }

    public bool Hurt(int amount, Vector2 from)
    {
        Game? game = Game.Current;
        if (game is null || game.State != Game.Mode.Playing || _invuln > 0f || Dashing) return false;
        _invuln = game.InvulnerableTime;
        // bolts call this from their own script, so everything here goes through Self
        float dir = Self.Position().X >= from.X ? 1f : -1f;
        Self.SetVelocity(0f, 0f);
        Self.AddImpulse(new Vector2(dir * 5f, 9f) * Self.Mass());
        Sound.Play("hurt", 0.7f);
        Rumble(0.6f, 0.2f);
        Effects.Burst(Self.Position(), new Color(1f, 0.4f, 0.3f), 8);
        game.LoseHearts(amount);
        return true;
    }

    void Hit(Entity other)
    {
        Game? game = Game.Current;
        if (game is null || game.State != Game.Mode.Playing || other.Id == 0) return;

        if (other.Is("Spike") || other.Is("Saw")) { Hurt(1, other.Position()); return; }

        if (other.Is("Turret")) { Hurt(1, other.Position()); return; }

        if (other.Is("Slime") || other.Is("Bat"))
        {
            bool stomp = Velocity().Y < 0.5f && Position().Y > other.Position().Y + 0.35f;
            if (stomp)
            {
                other.SendMessage("Damage", 2);
                Launch(game.Settings.StompBounce);
                _stompChain++;
                Sound.Play("stomp", 0.8f, 1f + _stompChain * 0.1f);
                if (_stompChain > 1) game.AddScore(100 * _stompChain, other.Position());
            }
            else Hurt(1, other.Position());
        }
    }

    void OnCollisionStay2D(Entity other)
    {
        if (other.Is("LiftH") || other.Is("LiftV")) { _platformVel = other.Velocity(); _platformTimer = 0.1f; }
        else if (other.Is("Crate") && MathF.Abs(Velocity().X) > 1f) _pushing = true;
    }

    void OnCollisionExit2D(Entity other)
    {
        if (other.Is("LiftH")) _platformTimer = 0f;
    }

    void OnTriggerEnter2D(Entity other) { if (other.Is("Fan")) _inWind = true; }
    void OnTriggerExit2D(Entity other) { if (other.Is("Fan")) _inWind = false; }

    static float Approach(float value, float target, float maxDelta) =>
        value < target ? MathF.Min(value + maxDelta, target) : MathF.Max(value - maxDelta, target);
}
