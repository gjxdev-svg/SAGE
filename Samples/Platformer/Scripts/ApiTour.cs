using System.Collections;

/// <summary>
/// A walk through the scripting API: lifecycle callbacks, routines, timers, saved values, physics queries and math.
/// Attach it to any object (Add Script > ApiTour), press Play and read the Console.
/// </summary>
public sealed class ApiTour : Script
{
    [Header("Timing"), Expose, Tooltip("Seconds between pings")] float pingEvery = 1f;
    [Header("Strength")]
    [Range(0, 10)] public float power = 3f;
    [HideInInspector] public int frames;

    void Awake() => Diag.Info("Awake: the script exists");
    void OnEnable() => Diag.Info("OnEnable");
    void Start()
    {
        Diag.Info($"Start: timeScale={Clock.Scale}, mass={Self.Mass()}");
        StartRoutine(Sequence());
        InvokeRepeating(nameof(Ping), pingEvery, pingEvery);
        Invoke(() => Diag.Info("Invoke: 2.5 s passed"), 2.5f);

        SaveData.SetInt("demoRuns", SaveData.GetInt("demoRuns", 0) + 1);
        Diag.Info($"SaveData: this is run #{SaveData.GetInt("demoRuns")}");

        RaycastHit2D hit = Probe.Raycast(Position(), Vector2.down, 20f, Self);
        Diag.Info(hit ? $"Raycast down hit {hit.entity.Id} at distance {hit.distance:F2}" : "Raycast down hit nothing");
        Diag.Info($"OverlapCircle found {Probe.OverlapCircleAll(Position(), 3f).Length} objects");
        Diag.Info($"Maths.Lerp(0,10,0.3)={Maths.Lerp(0, 10, 0.3f)}  Remap={Remap(5, 0, 10, 0, 100)}");
    }

    IEnumerator Sequence()
    {
        Diag.Info("Routine: step 1");
        yield return new WaitSeconds(1.5f);
        Diag.Info("Routine: step 2 (1.5 s later)");
        Clock.Scale = 0.25f;
        yield return new WaitRealtime(1f);
        Clock.Scale = 1f;
        Diag.Info("Routine: slow motion over");
        yield return new WaitUntil(() => frames > 0);
        Diag.Info("Routine: done");
    }

    void Ping() => Diag.Info($"Ping at {Clock.Elapsed:F2}s (frame {Clock.FrameCount})");
    void Update() => frames++;
    void LateUpdate() { }
    void OnDisable() => Diag.Info("OnDisable");
    void OnDestroy() => Diag.Info("OnDestroy");
}
