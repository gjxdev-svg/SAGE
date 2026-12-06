/// <summary>A spike that switches its collider off and on. SetEnabled turns a single component on or off.</summary>
public sealed class Pulser : Script
{
    float _timer;
    bool _dangerous = true;

    void Start() => _timer = Position().X * 0.35f;   // each one starts at a different point of the beat

    void Update()
    {
        _timer += DeltaTime();
        bool want = (_timer % 3f) < 1.6f;
        if (want == _dangerous) return;
        _dangerous = want;
        SetEnabled("BoxCollider2D", want);
        SetColor(1f, 1f, 1f, want ? 1f : 0.25f);   // faded while harmless
    }
}
