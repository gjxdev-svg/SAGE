// The flag. Flickers between two atlas cells until someone touches it.
public sealed class Goal : Script
{
    bool _done;

    void Start()
    {
        AddPhysics(BodyType.Static);
        AddTriggerBox(1f, 1.6f);
        SetAnimationGrid(8, 4);
        PlayAnimation("7,5", 2.5f);
    }

    void OnTriggerEnter2D(Entity other)
    {
        if (_done || !other.Is("Player")) return;
        _done = true;
        StopAnimation();
        SetColor(0.5f, 1f, 0.5f);
        Game.Current?.Win();
    }
}
