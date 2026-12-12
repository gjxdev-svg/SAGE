// Checkpoint. Comes from Assets/Prefabs/Beacon.prefab, the level builder calls Instantiate("Beacon", pos).
public sealed class Beacon : Script
{
    Entity _lamp;
    bool _lit;

    void Start()
    {
        AddPhysics(BodyType.Static);
        AddTriggerBox(1.4f, 2.4f, 0f, 0.6f);
        Vector2 p = Position();
        _lamp = Spawn("BeaconLamp", p.X, p.Y + 0.1f, 0.8f, 1.4f, LevelBuilder.Cell.Flag, 1);
        _lamp.SetColor(0.35f, 0.35f, 0.4f);
    }

    void OnTriggerEnter2D(Entity other)
    {
        if (_lit || !other.Is("Player")) return;
        _lit = true;
        _lamp.SetColor(1f, 0.7f, 0.25f);
        Sound.Play("beacon", 0.8f);
        Effects.Burst(Position() + new Vector2(0f, 0.6f), new Color(1f, 0.75f, 0.3f), 14);
        Game.Current?.SetCheckpoint(Position());
    }

    void OnDestroy() { if (_lamp.Exists) _lamp.Destroy(); }
}
