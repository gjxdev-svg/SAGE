public sealed class Bolt : Script
{
    void Hit(Entity other)
    {
        if (other.Is("Turret") || other.Is("Bolt")) return;
        if (other.Is("Player")) other.GetScript<Player>()?.Hurt(1, Position());
        Effects.Burst(Position(), new Color(1f, 0.5f, 0.3f), 5);
        Destroy();
    }
}
