/// <summary>Helper of TriggerDemo: reports its own collisions.</summary>
public sealed class TriggerBall : Script
{
    void OnCollisionEnter2D(Entity other) => Diag.Info($"Ball: hit {(other.Id == 0 ? "the level" : "object " + other.Id)}");
    void OnCollisionStay2D(Entity other) { }
    void OnCollisionExit2D(Entity other) => Diag.Info("Ball: stopped touching");
}
