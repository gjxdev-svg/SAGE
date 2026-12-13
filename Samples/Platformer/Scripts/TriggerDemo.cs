/// <summary>
/// Trigger and collision callbacks. Put it on any object and press Play: the object becomes a 4 x 2 trigger zone
/// and drops a ball through it. The Console shows OnTriggerEnter2D / Stay / Exit and the ball's OnCollision callbacks.
/// </summary>
public sealed class TriggerDemo : Script
{
    int _stayFrames;

    void Start()
    {
        AddPhysics(BodyType.Static);
        AddTriggerBox(4f, 2f);

        Entity ball = Spawn("DemoBall", Position().X, Position().Y + 4f);
        ball.AddPhysics(BodyType.Dynamic);
        ball.AddCollider(0.5f, 0.5f);
        ball.AddScript("TriggerBall");
    }

    void OnTriggerEnter2D(Entity other) => Diag.Info($"Trigger: object {other.Id} entered the zone");
    void OnTriggerStay2D(Entity other) { if (++_stayFrames == 10) Diag.Info("Trigger: still inside after 10 steps"); }
    void OnTriggerExit2D(Entity other) => Diag.Info($"Trigger: object {other.Id} left the zone");
}
