using System.Collections;

public sealed class BouncePad : Script
{
    void Start()
    {
        AddPhysics(BodyType.Static);
        AddTriggerBox(1f, 0.6f, 0f, 0.2f);
    }

    void OnTriggerEnter2D(Entity other)
    {
        if (!other.Is("Player")) return;
        other.GetScript<Player>()?.Launch(Game.Current?.Settings.BounceSpeed ?? 21f);
        Sound.Play("bounce", 0.8f);
        Effects.Ring(Position(), new Color(0.5f, 1f, 0.6f));
        StartRoutine(Squash());
    }

    IEnumerator Squash()
    {
        SetSize(1f, 0.1f);
        yield return new WaitSeconds(0.08f);
        SetSize(1f, 0.3f);
    }
}
