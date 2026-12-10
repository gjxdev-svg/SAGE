/// <summary>The player: run, jump (with coyote time and a jump buffer), dash, stomp enemies, die on spikes.</summary>
public sealed class Player : Script
{
    float _coyote, _jumpBuffer, _jumpHold, _dashTime, _facing = 1f, _squash;
    bool _wasGrounded;

    void Update()
    {
        if (Actions.Jump.Pressed) _jumpBuffer = Game.Current?.Settings.JumpBuffer ?? 0.12f;
        ThisObject.Flip(_facing < 0f);

        // squash and stretch: SetSize every frame, easing back to 1
        _squash = _squash * MathF.Max(0f, 1f - 10f * DeltaTime());
        ThisObject.SetSize(0.9f * (1f + _squash), 0.9f * (1f - _squash));
    }

    void FixedUpdate()
    {
        Game? game = Game.Current;
        if (game is null) return;
        GameConfig cfg = game.Settings;
        float dt = DeltaTime();

        Vector2 v = Velocity();
        float move = game.Won ? 0f : Actions.Move.Value;
        bool grounded = ThisObject.OnGround();

        _coyote = grounded ? cfg.CoyoteTime : _coyote - dt;
        _jumpBuffer -= dt;
        _dashTime -= dt;
        if (grounded && !_wasGrounded) _squash = 0.25f;   // landing squash
        _wasGrounded = grounded;

        if (Math.Abs(move) > 0.1f) _facing = move < 0f ? -1f : 1f;

        if (Held("Dash") && _dashTime < -0.4f && !game.Won) { _dashTime = 0.15f; Effects.Burst(Position(), 0.8f, 0.9f, 1f, 5); }
        if (_dashTime > 0f)
        {
            v.X = _facing * cfg.DashSpeed;
            v.Y = MathF.Max(v.Y, 0f);   // a dash flies straight
        }
        else
        {
            v.X = Approach(v.X, move * cfg.MoveSpeed, (grounded ? cfg.GroundAcceleration : cfg.AirAcceleration) * dt);
        }

        if (_jumpBuffer > 0f && _coyote > 0f && !game.Won)
        {
            v.Y = cfg.JumpSpeed;
            Sound.PlayVaried("jump", 0.6f);
            _jumpBuffer = 0f; _coyote = 0f; _jumpHold = cfg.JumpHoldTime;
            _squash = -0.2f;   // stretch tall
        }

        // Rising: release (or run out of hold time) and the jump is cut short. Falling: pull down harder.
        _jumpHold -= dt;
        if (v.Y > 0f && (!Actions.Jump.Held || _jumpHold <= 0f)) v.Y *= 0.85f;
        else if (v.Y < 0f) v.Y += game.CurrentGravity * (cfg.FallMultiplier - 1f) * dt;

        SetVelocity(v.X, v.Y);
        if (Position().Y < -6f) game.Die();   // fell into a pit
    }

    /// <summary>The flag is a trigger zone: walking into it finishes the level.</summary>
    void OnTriggerEnter2D(Entity other) { if (other.Is("Goal")) Game.Current?.Win(); }

    /// <summary>Called by the engine when this object starts touching another one.</summary>
    void Hit(Entity other)
    {
        Game? game = Game.Current;
        if (game is null) return;

        if (other.Is("Spike")) { game.Die(); return; }

        if (other.Is("Goal")) { game.Win(); return; }

        if (other.Is("Slime"))
        {
            bool stomp = Velocity().Y < 0.5f && Position().Y > other.Position().Y + 0.35f;
            if (stomp)
            {
                Effects.Burst(other.Position(), 0.45f, 0.95f, 0.5f, 10);
                other.Destroy();
                AddVelocity(y: game.Settings.StompBounce - Velocity().Y);   // bounce off its head
            }
            else game.Die();
        }
    }

    static float Approach(float value, float target, float maxDelta) =>
        value < target ? MathF.Min(value + maxDelta, target) : MathF.Max(value - maxDelta, target);
}
