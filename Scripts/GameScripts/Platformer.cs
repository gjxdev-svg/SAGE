using System.Globalization;

/// <summary>
/// The platformer's game rules. The engine creates one entity with a Script component whose className is
/// "Platformer"; this class spawns the level, runs the player, coins, goal, deaths, camera and the HUD.
/// </summary>
public sealed class Platformer : Script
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

    Entity _player, _goal;
    Vector2 _playerStart;
    Vector2 _levelSize;

    int _coinsCollected, _coinsTotal, _deaths;
    float _time, _clock;
    float _jumpBuffer, _coyote;
    bool _won, _facingLeft, _flipApplied, _firstCameraFrame = true;

    // ---- level ------------------------------------------------------------------------------------------------------
    void Start()
    {
        _levelSize = LevelSize();

        int count = SpawnCount();
        for (int i = 0; i < count; i++)
        {
            if (!TryGetSpawn(i, out char symbol, out Vector2 p)) continue;

            switch (symbol)
            {
                case 'P':
                    if (_player.Id != 0) break;   // first start wins
                    _playerStart = p;
                    _player = Spawn("Player", p.X, p.Y, cell: Cell.Player, layer: 5);
                    _player.AddPhysics(fixedRotation: true);
                    _player.AddCollider(0.6f, 0.9f, offsetY: -0.05f, friction: 0f);
                    break;

                case 'o':
                    Entity coin = Spawn("Coin", p.X, p.Y, 0.8f, 0.8f, Cell.Coin, 2);
                    _coins.Add(new CoinInfo(coin, p.Y, _coins.Count * 0.7f));
                    _coinsTotal++;
                    break;

                case '^':
                    Entity spike = Spawn("Spike", p.X, p.Y, cell: Cell.Spike, layer: 1);
                    spike.AddPhysics(BodyType.Static);
                    spike.AddCollider(0.8f, 0.5f, offsetY: -0.25f);
                    _hazards.Add(spike.Id);
                    break;

                case 'c':
                    SpawnCrate(p, 1f);
                    break;

                case 'F':
                    _goal = Spawn("Goal", p.X, p.Y, cell: Cell.Flag, layer: 1);
                    break;
            }
        }

        SetStats(_coinsCollected, _coinsTotal, _deaths, _time);
        Print($"Platformer started: {_coinsTotal} coins, level {_levelSize.X}x{_levelSize.Y}");
    }

    void SpawnCrate(Vector2 position, float size)
    {
        Entity crate = Spawn("Crate", position.X, position.Y, size, size, Cell.Crate, 3);
        crate.AddPhysics(damping: 0.1f);
        crate.AddCollider(size * 0.96f, size * 0.96f, bounce: 0.05f);
    }

    void SpawnCrateRain(int count)
    {
        if (BodyCount() > 3000) return;
        float minX = 3f;
        float maxX = MathF.Max(4f, _levelSize.X - 3f);
        float top = _levelSize.Y + 2f;
        for (int i = 0; i < count; i++)
        {
            var position = new Vector2(RandomNumber(minX, maxX), top + RandomNumber(0f, 14f));
            SpawnCrate(position, RandomNumber(0.35f, 0.7f));
        }
    }

    // ---- per frame --------------------------------------------------------------------------------------------------
    void Update()
    {
        float dt = DeltaTime();
        if (Actions.Jump.Pressed) _jumpBuffer = 0.12f;
        if (Actions.Restart.Pressed) RestartLevel();
        if (Actions.ShowColliders.Pressed) ToggleDebugDraw();
        if (Actions.CrateRain.Pressed || ConsumeCrateRain()) SpawnCrateRain(100);

        _clock += dt;
        UpdateCoinsAndGoal();
        UpdateCamera();

        if (_player.Exists && _flipApplied != _facingLeft)   // face the direction we run
        {
            _player.Flip(_facingLeft);
            _flipApplied = _facingLeft;
        }

        SetStats(_coinsCollected, _coinsTotal, _deaths, _time);
    }

    void UpdateCoinsAndGoal()
    {
        if (!_player.Exists) return;
        Vector2 p = _player.Position();

        for (int i = 0; i < _coins.Count;)
        {
            CoinInfo coin = _coins[i];
            Entity body = coin.Body;

            if (!body.Exists) { _coins.RemoveAt(i); continue; }

            Vector2 cp = body.Position();
            if (MathF.Abs(cp.X - p.X) < 0.65f && MathF.Abs(cp.Y - p.Y) < 0.75f)
            {
                body.Destroy();
                _coinsCollected++;
                _coins.RemoveAt(i);
                continue;
            }

            // bob and spin
            body.SetPosition(cp.X, coin.BaseY + 0.08f * MathF.Sin(_clock * 4f + coin.Phase));
            float width = 0.8f * MathF.Abs(MathF.Cos(_clock * 3f + coin.Phase)) + 0.06f;
            body.SetSize(width, 0.8f);
            i++;
        }

        if (!_won && _goal.Exists)
        {
            Vector2 gp = _goal.Position();
            if (MathF.Abs(gp.X - p.X) < 0.8f && MathF.Abs(gp.Y - p.Y) < 1f) _won = true;
        }
    }

    void UpdateCamera()
    {
        SetCameraHeight(12f);
        Vector2 half = CameraHalfSize();

        Vector2 target = CameraPosition();
        if (_player.Exists) target = _player.Position() + new Vector2(0f, 1f);

        target.X = ClampAxis(target.X, half.X, _levelSize.X);
        target.Y = ClampAxis(target.Y, half.Y, _levelSize.Y);

        if (_firstCameraFrame) SetCamera(target.X, target.Y);
        else FollowCamera(target.X, target.Y, 8f);
        _firstCameraFrame = false;
    }

    static float ClampAxis(float value, float halfView, float levelSize) =>
        levelSize <= 2f * halfView ? levelSize * 0.5f : Math.Clamp(value, halfView, levelSize - halfView);

    // ---- fixed 60 Hz: runs right after the physics step ----------------------------------------------------------------
    void FixedUpdate()
    {
        float dt = DeltaTime();
        if (_player.Exists)
        {
            Vector2 v = _player.Velocity();
            float move = _won ? 0f : Actions.Move.Value;
            bool grounded = _player.OnGround();

            _coyote = grounded ? 0.1f : _coyote - dt;   // can still jump just after running off a ledge
            _jumpBuffer -= dt;                          // a jump pressed just before landing still counts

            v.X = Approach(v.X, move * MoveSpeed, (grounded ? 70f : 40f) * dt);
            if (_jumpBuffer > 0f && _coyote > 0f && !_won)
            {
                v.Y = JumpSpeed;
                _jumpBuffer = 0f;
                _coyote = 0f;
            }
            if (v.Y > 0f && !Actions.Jump.Held) v.Y *= 0.85f;   // release early = shorter jump
            _player.SetVelocity(v.X, v.Y);
            if (MathF.Abs(move) > 0.1f) _facingLeft = move < 0f;

            CheckHazards();
            if (_player.Position().Y < -6f) Die();   // fell into a pit
        }

        if (!_won) _time += dt;
    }

    void CheckHazards()
    {
        Span<ulong> pairs = stackalloc ulong[128];   // 64 contact pairs
        int n = GetContacts(pairs);
        for (int i = 0; i < n; i++)
        {
            ulong a = pairs[2 * i], b = pairs[2 * i + 1];
            if (a != _player.Id && b != _player.Id) continue;

            ulong other = a == _player.Id ? b : a;
            if (other != 0 && _hazards.Contains(other) && new Entity(other).Exists)
            {
                Die();
                return;
            }
        }
    }

    void Die()
    {
        _deaths++;
        _player.Teleport(_playerStart.X, _playerStart.Y);
        _coyote = 0f;
    }

    static float Approach(float value, float target, float maxDelta) =>
        value < target ? MathF.Min(value + maxDelta, target) : MathF.Max(value - maxDelta, target);

    // ---- HUD, drawn in pixels between Renderer2D Begin/End -------------------------------------------------------------
    void Draw()
    {
        Vector2 screen = ScreenSize();
        float density = ScreenDensity();
        float w = screen.X, h = screen.Y;
        float size = 26f * density;
        float pad = 16f * density;
        var white = new Vector4(1f, 1f, 1f, 1f);
        var shadow = new Vector4(0f, 0f, 0f, 0.55f);

        string time = _time.ToString("F1", CultureInfo.InvariantCulture);
        string line = $"Coins {_coinsCollected}/{_coinsTotal}     Time {time}     Deaths {_deaths}";
        DrawText(line, pad + 2f, h - pad - 2f, size, shadow, 9);
        DrawText(line, pad, h - pad, size, white, 10);

        const string hint = "A/D move    Space jump    R restart    F1 colliders    F2 crate rain    F3 stats";
        DrawText(hint, pad + 1f, pad + size * 0.6f - 1f, size * 0.6f, shadow, 9);
        DrawText(hint, pad, pad + size * 0.6f, size * 0.6f, new Vector4(1f, 1f, 1f, 0.85f), 10);

        if (_won)
        {
            const string title = "LEVEL COMPLETE!";
            float big = size * 2.2f;
            Vector2 sz = MeasureText(title, big);
            float y = h * 0.5f + sz.Y * 0.5f + 40f * density;
            DrawText(title, (w - sz.X) * 0.5f + 3f, y - 3f, big, shadow, 19);
            DrawText(title, (w - sz.X) * 0.5f, y, big, new Vector4(1f, 0.92f, 0.3f, 1f), 20);

            const string sub = "Press R to play again";
            Vector2 ss = MeasureText(sub, size);
            DrawText(sub, (w - ss.X) * 0.5f, h * 0.5f - 20f * density, size, white, 20);
        }
    }
}