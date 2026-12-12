using System.Collections;

// Not part of the game. It runs the odd corners of the API once and writes the results to the Console under the "tour" source.
// Tick "runTour" on the Game object (or attach this to anything) and press Play.
public sealed class GameTour : Script
{
    [Header("Tour"), Tooltip("Seconds between pings"), Min(0.1f)] public float PingEvery = 2f;
    int _pings;

    void Awake() => Log("tour", "Awake");
    void OnEnable() => Log("tour", "OnEnable");

    void Start()
    {
        Log("tour", "Start, timeScale", Clock.Scale, "mass", ThisObject.Mass());
        StartRoutine(Sequence());
        InvokeRepeating(nameof(Ping), PingEvery, PingEvery);
        Invoke(() => Log("tour", "lambda invoke after 3s, still invoking Ping:", IsInvoking(nameof(Ping))), 3f);

        // raycasts, overlap tests and the other Maths helpers
        RaycastHit2D hit = Probe.Raycast(Position(), new Vector2(0f, -1f), 20f, ThisObject);
        Log("tour", hit.hit ? $"ray down hit {hit.entity.Id} at {hit.distance:0.00}" : "ray down hit nothing");
        Log("tour", "overlap circle", Probe.OverlapCircleAll(Position(), 3f).Length, "box", Probe.OverlapBoxAll(Position(), new Vector2(2f, 2f)).Length,
            "check", Probe.CheckCircle(Position(), 1f), Probe.CheckBox(Position(), Vector2.One));
        Log("tour", "lerp", Maths.Lerp(0f, 10f, 0.3f), "remap", Remap(5f, 0f, 10f, 0f, 100f), "inverse", InverseLerp(0f, 8f, 2f),
            "smooth", SmoothStep(0f, 1f, 0.25f), "pingpong", PingPong(2.5f, 1f), "repeat", Repeat(370f, 360f));
        Log("tour", "angles", Maths.DeltaAngle(350f, 10f), Maths.LerpAngle(350f, 10f, 0.5f), Maths.MoveTowardsAngle(0f, 90f, 30f),
            "vector", Vector2.Angle(Vector2.UnitX, Vector2.UnitY), Vector2.SignedAngle(Vector2.UnitX, Vector2.UnitY),
            new Vector2(1f, 0f).Rotated(90f), new Vector2(3f, 4f).perpendicular, Vector2.Zero.ToVector3(2f), new Vector3(1f, 2f, 3f).XY);
        Log("tour", "colors", Color.Lerp(Color.red, Color.blue, 0.5f), Color.orange * 0.5f, Color.yellow + Color.cyan * 0.1f, Color.magenta.WithAlpha(0.2f));
        Log("tour", "random", RandomInt(0, 10), RandomChance(0.5f), RandomDirection(), Clamp01(1.5f), Clamp(5f, 0f, 3f), Sign(-4f), Abs(-2f), Min(1f, 2f), Max(1f, 2f), MoveTowards(0f, 10f, 3f));
        Diag.Assert(Maths.Approximately(0.1f + 0.2f, 0.3f), "float sums should be close enough");
        Diag.Info("Diag.Info works too");
        Diag.Warn("and Diag.Warn");

        // finding things
        Log("tour", "has Game script:", HasScriptOnGame(), "scripts of Game:", FindScripts<Game>().Length, "first:", FindScript<Game>() is not null);
        Log("tour", "level size from the native level:", LevelSize(), "spawn markers:", SpawnCount());
        if (TryGetSpawn(0, out char symbol, out Vector2 at)) Log("tour", "spawn 0", symbol, at);
    }

    static bool HasScriptOnGame()
    {
        Entity g = Find("Game");
        return g.Exists && g.HasScript<Game>() && g.TryGetScript(out Game _) && g.GetScript<Game>() is not null && g.CompareTag("Game");
    }

    IEnumerator Sequence()
    {
        Log("tour", "routine: step 1");
        yield return new WaitSeconds(1.5f);
        Log("tour", "routine: waited 1.5 game seconds");
        yield return null;
        yield return new WaitStep();
        yield return new WaitFrameEnd();
        yield return new WaitUntil(() => _pings >= 1);
        Log("tour", "routine: first ping seen");
        yield return Inner();
        yield return new WaitWhile(() => _pings < 2);
        Log("tour", "routine: done after", _pings, "pings");
    }

    IEnumerator Inner()
    {
        float before = Clock.Scale;
        Clock.Scale = 0.5f;
        yield return new WaitRealtime(0.4f);
        Clock.Scale = before;
        Log("tour", "routine: half speed for 0.4 real seconds, unscaled dt", Clock.UnscaledDeltaTime, "fixed dt", Clock.FixedDeltaTime);
    }

    void Ping()
    {
        _pings++;
        Log("tour", "ping", _pings, "at", Clock.Elapsed, "game time", GameTime(), "delta", DeltaTime());
        if (_pings >= 3) CancelInvoke(nameof(Ping));
    }

    void LateUpdate() { }
    void OnDisable() => Log("tour", "OnDisable");
    void OnDestroy() => Log("tour", "OnDestroy");
}
