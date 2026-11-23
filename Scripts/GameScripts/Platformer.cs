using System.Globalization;
using System.Numerics;
using Sage;

/// <summary>
/// The platformer's game rules. The engine creates one entity with a Script component whose className is
/// "Platformer"; this class spawns the level, runs the player, coins, goal, deaths, camera and the HUD.
/// </summary>
public sealed class Platformer : ScriptBehaviour
{
    const float MoveSpeed = 7f;
    const float JumpSpeed = 12f;

    /// <summary>Cells of the placeholder atlas (same numbering as PlaceholderArt::Cell in C++).</summary>
    static class Cell
    {
        public const int Spike = 4, Coin = 5, Player = 6, Flag = 7, Crate = 8;
    }

    readonly record struct CoinInfo(Entity Body, float BaseY, float Phase);

    readonly List<CoinInfo> _coins = [];
    readonly HashSet<ulong> _hazards = [];
    readonly Random _rng = new(1234);

    Entity _player, _goal;
    Vector2 _playerStart;
    Vector2 _levelSize;

    int _coinsCollected, _coinsTotal, _deaths;
    float _time, _clock;
    float _jumpBuffer, _coyote;
    bool _won, _facingLeft, _flipApplied, _firstCameraFrame = true;

    // ---- level ------------------------------------------------------------------------------------------------------
    public override void OnStart()
    {
        _levelSize = Level.Size;

        int count = Level.SpawnCount;
        for (int i = 0; i < count; i++)
        {
            if (!Level.TryGetSpawn(i, out char symbol, out Vector2 p)) continue;

            switch (symbol)
            {
                case 'P':
                    if (_player.Id != 0) break;   // first start wins
                    _playerStart = p;
                    _player = World.CreateSprite("Player", p, new Vector2(1f, 1f), Cell.Player, 5);
                    _player.AddRigidBody(BodyType.Dynamic, 1f, true, 0f);
                    _player.AddBoxCollider(new Vector2(0.6f, 0.9f), new Vector2(0f, -0.05f), 1f, 0f, 0f);
                    break;

                case 'o':
                    Entity coin = World.CreateSprite("Coin", p, new Vector2(0.8f, 0.8f), Cell.Coin, 2);
                    _coins.Add(new CoinInfo(coin, p.Y, _coins.Count * 0.7f));
                    _coinsTotal++;
                    break;

                case '^':
                    Entity spike = World.CreateSprite("Spike", p, new Vector2(1f, 1f), Cell.Spike, 1);
                    spike.AddRigidBody(BodyType.Static, 1f, false, 0f);
                    spike.AddBoxCollider(new Vector2(0.8f, 0.5f), new Vector2(0f, -0.25f), 1f, 0.6f, 0f);
                    _hazards.Add(spike.Id);
                    break;

                case 'c':
                    SpawnCrate(p, 1f);
                    break;

                case 'F':
                    _goal = World.CreateSprite("Goal", p, new Vector2(1f, 1f), Cell.Flag, 1);
                    break;
            }
        }

        Host.SetStats(_coinsCollected, _coinsTotal, _deaths, _time);
        Log.Info($"Platformer started: {_coinsTotal} coins, level {_levelSize.X}x{_levelSize.Y}");
    }

    void SpawnCrate(Vector2 position, float size)
    {
        Entity crate = World.CreateSprite("Crate", position, new Vector2(size, size), Cell.Crate, 3);
        crate.AddRigidBody(BodyType.Dynamic, 1f, false, 0.1f);
        crate.AddBoxCollider(new Vector2(size * 0.96f, size * 0.96f), Vector2.Zero, 1f, 0.6f, 0.05f);
    }

    void SpawnCrateRain(int count)
    {
        if (World.BodyCount > 3000) return;
        float minX = 3f;
        float maxX = MathF.Max(4f, _levelSize.X - 3f);
        float top = _levelSize.Y + 2f;
        for (int i = 0; i < count; i++)
        {
            var position = new Vector2(Range(minX, maxX), top + Range(0f, 14f));
            SpawnCrate(position, Range(0.35f, 0.7f));
        }
    }

    float Range(float min, float max) => min + (max - min) * _rng.NextSingle();

    // ---- per frame --------------------------------------------------------------------------------------------------
    public override void OnUpdate(float dt)
    {
        if (Input.WasPressed("Game.Jump")) _jumpBuffer = 0.12f;
        if (Input.WasPressed("Game.Restart")) Host.RequestRestart();
        if (Input.WasPressed("Game.Debug")) Host.ToggleDebugDraw();
        if (Input.WasPressed("Game.Crates") || Host.ConsumeCrateRain()) SpawnCrateRain(100);

        _clock += dt;
        UpdateCoinsAndGoal();
        UpdateCamera(dt);

        if (_player.IsValid && _flipApplied != _facingLeft)   // face the direction we run
        {
            _player.SetSpriteFlipX(_facingLeft);
            _flipApplied = _facingLeft;
        }

        Host.SetStats(_coinsCollected, _coinsTotal, _deaths, _time);
    }

    void UpdateCoinsAndGoal()
    {
        if (!_player.IsValid) return;
        Vector3 p = _player.Position;

        for (int i = 0; i < _coins.Count;)
        {
            CoinInfo coin = _coins[i];
            Entity body = coin.Body;   // Entity is a readonly struct handle: work on a local copy (fixes CS1612)

            if (!body.IsValid) { _coins.RemoveAt(i); continue; }

            Vector3 cp = body.Position;
            if (MathF.Abs(cp.X - p.X) < 0.65f && MathF.Abs(cp.Y - p.Y) < 0.75f)
            {
                body.Destroy();
                _coinsCollected++;
                _coins.RemoveAt(i);
                continue;
            }

            // bob and spin
            body.Position = new Vector3(cp.X, coin.BaseY + 0.08f * MathF.Sin(_clock * 4f + coin.Phase), cp.Z);
            float width = 0.8f * MathF.Abs(MathF.Cos(_clock * 3f + coin.Phase)) + 0.06f;
            body.SetSpriteSize(new Vector2(width, 0.8f));
            i++;
        }

        if (!_won && _goal.IsValid)
        {
            Vector3 gp = _goal.Position;
            if (MathF.Abs(gp.X - p.X) < 0.8f && MathF.Abs(gp.Y - p.Y) < 1f) _won = true;
        }
    }

    void UpdateCamera(float dt)
    {
        Camera.SetOrthoHeight(12f);
        Vector2 half = Camera.HalfExtents;

        Vector2 target = Camera.Position;
        if (_player.IsValid)
        {
            Vector3 p = _player.Position;
            target = new Vector2(p.X, p.Y + 1f);
        }

        target.X = ClampAxis(target.X, half.X, _levelSize.X);
        target.Y = ClampAxis(target.Y, half.Y, _levelSize.Y);

        Camera.Follow(target, dt, 8f, snap: _firstCameraFrame);
        _firstCameraFrame = false;
    }

    static float ClampAxis(float value, float halfView, float levelSize) =>
        levelSize <= 2f * halfView ? levelSize * 0.5f : Math.Clamp(value, halfView, levelSize - halfView);

    // ---- fixed 60 Hz: runs right after the physics step ----------------------------------------------------------------
    public override void OnFixedUpdate(float dt)
    {
        if (_player.IsValid)
        {
            Vector2 v = _player.Velocity;
            float move = _won ? 0f : Input.GetAxis("Game.Move");
            bool grounded = _player.IsGrounded;

            _coyote = grounded ? 0.1f : _coyote - dt;   // can still jump just after running off a ledge
            _jumpBuffer -= dt;                          // a jump pressed just before landing still counts

            v.X = Approach(v.X, move * MoveSpeed, (grounded ? 70f : 40f) * dt);
            if (_jumpBuffer > 0f && _coyote > 0f && !_won)
            {
                v.Y = JumpSpeed;
                _jumpBuffer = 0f;
                _coyote = 0f;
            }
            if (v.Y > 0f && !Input.IsDown("Game.Jump")) v.Y *= 0.85f;   // release early = shorter jump
            _player.Velocity = v;
            if (MathF.Abs(move) > 0.1f) _facingLeft = move < 0f;

            CheckHazards();
            if (_player.Position.Y < -6f) Die();   // fell into a pit
        }

        if (!_won) _time += dt;
    }

    void CheckHazards()
    {
        Span<ulong> pairs = stackalloc ulong[128];   // 64 contact pairs
        int n = World.GetContacts(pairs);
        for (int i = 0; i < n; i++)
        {
            ulong a = pairs[2 * i], b = pairs[2 * i + 1];
            if (a != _player.Id && b != _player.Id) continue;

            ulong other = a == _player.Id ? b : a;
            if (other != 0 && _hazards.Contains(other) && new Entity(other).IsValid)
            {
                Die();
                return;
            }
        }
    }

    void Die()
    {
        _deaths++;
        _player.Teleport(_playerStart);
        _coyote = 0f;
    }

    static float Approach(float value, float target, float maxDelta) =>
        value < target ? MathF.Min(value + maxDelta, target) : MathF.Max(value - maxDelta, target);

    // ---- HUD, drawn in pixels between Renderer2D Begin/End -------------------------------------------------------------
    public override void OnRender()
    {
        Vector2 screen = Screen.Size;
        float density = Screen.Density;
        float w = screen.X, h = screen.Y;
        float size = 26f * density;
        float pad = 16f * density;
        var white = new Vector4(1f, 1f, 1f, 1f);
        var shadow = new Vector4(0f, 0f, 0f, 0.55f);

        string time = _time.ToString("F1", CultureInfo.InvariantCulture);
        string line = $"Coins {_coinsCollected}/{_coinsTotal}     Time {time}     Deaths {_deaths}";
        Hud.DrawText(line, new Vector2(pad + 2f, h - pad - 2f), size, shadow, 9);
        Hud.DrawText(line, new Vector2(pad, h - pad), size, white, 10);

        const string hint = "A/D move    Space jump    R restart    F1 colliders    F2 crate rain    F3 stats";
        Hud.DrawText(hint, new Vector2(pad + 1f, pad + size * 0.6f - 1f), size * 0.6f, shadow, 9);
        Hud.DrawText(hint, new Vector2(pad, pad + size * 0.6f), size * 0.6f, new Vector4(1f, 1f, 1f, 0.85f), 10);

        if (_won)
        {
            const string title = "LEVEL COMPLETE!";
            float big = size * 2.2f;
            Vector2 sz = Hud.MeasureText(title, big);
            float y = h * 0.5f + sz.Y * 0.5f + 40f * density;
            Hud.DrawText(title, new Vector2((w - sz.X) * 0.5f + 3f, y - 3f), big, shadow, 19);
            Hud.DrawText(title, new Vector2((w - sz.X) * 0.5f, y), big, new Vector4(1f, 0.92f, 0.3f, 1f), 20);

            const string sub = "Press R to play again";
            Vector2 ss = Hud.MeasureText(sub, size);
            Hud.DrawText(sub, new Vector2((w - ss.X) * 0.5f, h * 0.5f - 20f * density), size, white, 20);
        }
    }
}