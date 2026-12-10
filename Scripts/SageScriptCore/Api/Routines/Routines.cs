using System.Collections;

namespace Sage;

// Routines: a method that returns IEnumerator and pauses itself with "yield return".
//
//   IEnumerator Flash()
//   {
//       for (int i = 0; i < 5; i++)
//       {
//           SetColor(1, 0, 0);
//           yield return new WaitSeconds(0.1f);
//           SetColor(1, 1, 1);
//           yield return new WaitSeconds(0.1f);
//       }
//   }
//   void Start() => StartRoutine(Flash());
//
// What can follow "yield return": null (continue next frame), WaitSeconds, WaitRealtime, WaitStep,
// WaitFrameEnd, WaitUntil, WaitWhile, another Routine (wait until it ends) or another IEnumerator (run it, then continue).

/// <summary>Base class of everything a routine can wait for.</summary>
public abstract class RoutineWait
{
    internal enum Stage { Update, FixedUpdate, EndOfFrame }

    /// <summary>Which part of the frame resumes the routine.</summary>
    internal virtual Stage ResumeAt => Stage.Update;
    /// <summary>Called once per frame (Update stage) while waiting. False = go on.</summary>
    internal virtual bool KeepWaiting(float scaledDt, float realDt) => false;
}

/// <summary>Waits this many seconds of game time (they stop counting while Clock.Scale is 0).</summary>
public sealed class WaitSeconds(float seconds) : RoutineWait
{
    float _left = seconds;
    internal override bool KeepWaiting(float scaledDt, float realDt) { _left -= scaledDt; return _left > 0f; }
}

/// <summary>Waits this many real seconds, whatever Clock.Scale is.</summary>
public sealed class WaitRealtime(float seconds) : RoutineWait
{
    float _left = seconds;
    internal override bool KeepWaiting(float scaledDt, float realDt) { _left -= realDt; return _left > 0f; }
}

/// <summary>Waits until the condition returns true (checked every frame).</summary>
public sealed class WaitUntil(Func<bool> condition) : RoutineWait
{
    internal override bool KeepWaiting(float scaledDt, float realDt) => !condition();
}

/// <summary>Waits while the condition returns true (checked every frame).</summary>
public sealed class WaitWhile(Func<bool> condition) : RoutineWait
{
    internal override bool KeepWaiting(float scaledDt, float realDt) => condition();
}

/// <summary>Continues after the next physics step (right after FixedUpdate).</summary>
public sealed class WaitStep : RoutineWait
{
    internal override Stage ResumeAt => Stage.FixedUpdate;
}

/// <summary>Continues at the end of the frame, after every Update and LateUpdate.</summary>
public sealed class WaitFrameEnd : RoutineWait
{
    internal override Stage ResumeAt => Stage.EndOfFrame;
}

/// <summary>Handle returned by StartRoutine. Pass it to StopRoutine, or "yield return" it to wait until it ends.</summary>
public sealed class Routine
{
    internal readonly Stack<IEnumerator> Stack = new();
    internal object? Waiting;          // what the routine waits for now (null = the next frame)
    internal int LastStepFrame = -1;   // the frame in which it last ran: never run twice in one frame
    internal bool Running = true;

    /// <summary>True once the routine has finished or was stopped.</summary>
    public bool IsDone => !Running;
}

/// <summary>Runs the routines and Invoke timers of one script. Knows nothing about the engine, so it can be tested alone.</summary>
internal sealed class RoutineRunner(Action<string, Exception> onError)
{
    readonly List<Routine> _routines = [];
    readonly List<Routine> _scratch = [];
    readonly List<InvokeItem> _invokes = [];
    int _frame;

    sealed class InvokeItem
    {
        public required string Name;
        public required Action Call;
        public float Left;
        public float Repeat;       // 0 = once
        public bool Cancelled;
    }

    public bool Any => _routines.Count > 0 || _invokes.Count > 0;

    // ---- routines -----------------------------------------------------------------------------------------------
    public Routine Start(IEnumerator routine)
    {
        ArgumentNullException.ThrowIfNull(routine);
        var c = new Routine();
        c.Stack.Push(routine);
        _routines.Add(c);
        Step(c);   // runs up to its first "yield" immediately
        return c;
    }

    public void Stop(Routine? c)
    {
        if (c is null) return;
        c.Running = false;
        _routines.Remove(c);
    }

    public void StopAll()
    {
        foreach (Routine c in _routines) c.Running = false;
        _routines.Clear();
    }

    // Moves a routine on by one "yield". Returns when it yields again or ends.
    void Step(Routine c)
    {
        c.LastStepFrame = _frame;
        c.Waiting = null;
        try
        {
            while (c.Running && c.Stack.Count > 0)
            {
                IEnumerator top = c.Stack.Peek();
                if (!top.MoveNext()) { c.Stack.Pop(); continue; }   // this level ended: carry on with the one that started it

                switch (top.Current)
                {
                    case null: return;                                                       // next frame
                    case IEnumerator nested: c.Stack.Push(nested); continue;                 // run it now, come back when it ends
                    case Routine other: if (other.Running) { c.Waiting = other; return; } continue;
                    case RoutineWait y: c.Waiting = y; return;
                    default:
                        Api.WarnOnce($"A routine yielded a {top.Current.GetType().Name}, which it cannot wait for. Use null, WaitSeconds, WaitUntil, WaitWhile, WaitFrameEnd, WaitStep, a Routine or an IEnumerator.");
                        return;
                }
            }
            c.Running = false;   // the routine ran to its end
        }
        catch (Exception e)
        {
            c.Running = false;
            onError("routine", e);   // a throwing routine stops; the script keeps running
        }
        if (!c.Running) _routines.Remove(c);
    }

    /// <summary>Resumes the routines that wait for this stage. Update stage: also checks the timers and the waits.</summary>
    public void Tick(RoutineWait.Stage stage, float scaledDt, float realDt)
    {
        if (stage == RoutineWait.Stage.Update)
        {
            _frame++;
            TickInvokes(scaledDt);
        }
        if (_routines.Count == 0) return;

        _scratch.Clear();
        _scratch.AddRange(_routines);   // routines may start or stop others while running
        foreach (Routine c in _scratch)
        {
            if (!c.Running || c.LastStepFrame == _frame && stage == RoutineWait.Stage.Update) continue;
            bool resume;
            try { resume = ShouldResume(c, stage, scaledDt, realDt); }   // a WaitUntil / WaitWhile condition runs game code
            catch (Exception e)
            {
                c.Running = false;
                _routines.Remove(c);
                onError("routine", e);
                continue;
            }
            if (resume) Step(c);
        }
    }

    static bool ShouldResume(Routine c, RoutineWait.Stage stage, float scaledDt, float realDt) => c.Waiting switch
    {
        null => stage == RoutineWait.Stage.Update,
        Routine other => stage == RoutineWait.Stage.Update && !other.Running,
        RoutineWait y when y.ResumeAt != RoutineWait.Stage.Update => y.ResumeAt == stage,
        RoutineWait y => stage == RoutineWait.Stage.Update && !y.KeepWaiting(scaledDt, realDt),
        _ => stage == RoutineWait.Stage.Update,
    };

    // ---- Invoke ---------------------------------------------------------------------------------------------------
    public void Invoke(string name, Action call, float delay, float repeat)
    {
        _invokes.Add(new InvokeItem { Name = name, Call = call, Left = MathF.Max(0f, delay), Repeat = MathF.Max(0f, repeat) });
    }

    public void CancelInvoke(string? name)
    {
        foreach (InvokeItem i in _invokes)
            if (name is null || i.Name == name) i.Cancelled = true;
        _invokes.RemoveAll(i => i.Cancelled);
    }

    public bool IsInvoking(string? name) => _invokes.Any(i => !i.Cancelled && (name is null || i.Name == name));

    void TickInvokes(float scaledDt)
    {
        if (_invokes.Count == 0) return;
        // A call may add or cancel invokes: work on a copy of the list.
        foreach (InvokeItem i in _invokes.ToArray())
        {
            if (i.Cancelled) continue;
            i.Left -= scaledDt;
            if (i.Left > 0f) continue;

            if (i.Repeat > 0f) i.Left += i.Repeat; else i.Cancelled = true;
            try { i.Call(); }
            catch (Exception e) { i.Cancelled = true; onError("Invoke " + i.Name, e); }
        }
        _invokes.RemoveAll(i => i.Cancelled);
    }
}
