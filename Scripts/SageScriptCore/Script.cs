using System.Collections;
using System.Reflection;

namespace Sage;

/// <summary>
/// Base class of all game scripts. Add any of these methods (any access level) and the engine finds them:
///   void Awake()              once, when the script is created (before Start)
///   void OnEnable()           when the script starts and every time it is switched on again
///   void Start()              once, when the script is created
///   void Update()             every frame: read "pressed" input here
///   void LateUpdate()         every frame, after every script's Update (cameras that follow things)
///   void FixedUpdate()        fixed 60 Hz, right after the physics step
///   void Hit(Entity other)    this object just started touching another (needs physics and a collider)
///                             (OnCollisionEnter2D(Entity other) works too)
///   void Draw()               screen pass: DrawText works only here
///   void OnDisable()          when the script is switched off, or removed
///   void End()                when the script is removed (OnDestroy() works too)
/// Any other method is your own: name it what you like and call it yourself.
///
/// Also on every script: StartRoutine / StopRoutine / StopAllRoutines,
/// Invoke / InvokeRepeating / CancelInvoke / IsInvoking, enabled, gameObject.
///
/// A script is one file: Name.cs. The Scripting panel shows the same class as blocks too (functions with inputs and outputs,
/// variables, If / For / Switch, every [Blueprint] function of the engine API) and edits the file when you edit the blocks.
/// (Older projects may still have a Blueprints/Name.g.cs half defining Blueprint_Start, Blueprint_Update ...: the engine calls
/// the Blueprint_ version first, then yours.)
/// </summary>
public abstract class Script
{
    internal RoutineRunner? Runner;

    /// <summary>The object this script is attached to (the same as ThisObject while the script runs).</summary>
    public Entity Self { get; internal set; }

    /// <summary>Same as <see cref="Self"/>.</summary>
    public Entity gameObject => Self;

    /// <summary>Switches this script on or off: a script that is off runs no Update, Hit or routine steps. Like MonoBehaviour.enabled.</summary>
    public bool enabled
    {
        get => Self.IsEnabled("Script");
        set => Self.SetEnabled("Script", value);
    }

    RoutineRunner GetRunner() => Runner ??= new RoutineRunner(OnRunnerError);

    void OnRunnerError(string what, Exception e) =>
        Api.PrintError($"{GetType().Name}: {what} threw and was stopped: {e.Message}\n{e.StackTrace}");

    // ---- routines -----------------------------------------------------------------------------------------------
    /// <summary>Starts a routine: a method that returns IEnumerator and pauses with "yield return". Runs until its first yield right away.</summary>
    public Routine StartRoutine(IEnumerator routine) => GetRunner().Start(routine);

    /// <summary>Stops one routine started with StartRoutine.</summary>
    public void StopRoutine(Routine? routine) => Runner?.Stop(routine);

    /// <summary>Stops every routine of this script.</summary>
    public void StopAllRoutines() => Runner?.StopAll();

    // ---- Invoke ---------------------------------------------------------------------------------------------------
    /// <summary>Calls the method with this name (no inputs) after this many seconds.</summary>
    public void Invoke(string methodName, float time)
    {
        if (FindMethod(methodName) is { } call) GetRunner().Invoke(methodName, call, time, 0f);
    }

    /// <summary>Calls the code after this many seconds: Invoke(() => Print("hi"), 2f).</summary>
    public void Invoke(Action action, float time) => GetRunner().Invoke("(action)", action, time, 0f);

    /// <summary>Calls the method with this name after time seconds, then again every repeatRate seconds.</summary>
    public void InvokeRepeating(string methodName, float time, float repeatRate)
    {
        if (FindMethod(methodName) is { } call) GetRunner().Invoke(methodName, call, time, MathF.Max(repeatRate, 0.0001f));
    }

    /// <summary>Calls the code after time seconds, then again every repeatRate seconds.</summary>
    public void InvokeRepeating(Action action, float time, float repeatRate) =>
        GetRunner().Invoke("(action)", action, time, MathF.Max(repeatRate, 0.0001f));

    /// <summary>Cancels every pending Invoke / InvokeRepeating of this script.</summary>
    public void CancelInvoke() => Runner?.CancelInvoke(null);

    /// <summary>Cancels the pending Invoke / InvokeRepeating calls of the method with this name.</summary>
    public void CancelInvoke(string methodName) => Runner?.CancelInvoke(methodName);

    /// <summary>True if the method with this name is waiting to be called by Invoke / InvokeRepeating.</summary>
    public bool IsInvoking(string methodName) => Runner?.IsInvoking(methodName) ?? false;

    /// <summary>True if any Invoke / InvokeRepeating is pending.</summary>
    public bool IsInvoking() => Runner?.IsInvoking(null) ?? false;

    Action? FindMethod(string name)
    {
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
        for (Type? t = GetType(); t is not null && t != typeof(Script); t = t.BaseType)
            foreach (MethodInfo m in t.GetMethods(flags))
                if (m.Name == name && m.GetParameters().Length == 0 && m.ReturnType == typeof(void))
                    return m.CreateDelegate<Action>(this);

        Api.WarnOnce($"Invoke: {GetType().Name} has no method 'void {name}()'.");
        return null;
    }
}
