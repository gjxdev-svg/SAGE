// A spike that switches its collider off for part of every beat. SetEnabled works on one component at a time.
public sealed class Pulser : Script
{
    float _timer;
    bool _dangerous = true;

    void Start() => _timer = Position().X * 0.35f;   // neighbours start at different points of the beat

    void Update()
    {
        _timer += DeltaTime();
        bool want = Maths.Repeat(_timer, 3f) < 1.7f;
        if (want == _dangerous) return;
        _dangerous = want;
        SetEnabled("BoxCollider2D", want);
        SetColor(1f, 1f, 1f, want ? 1f : 0.25f);
    }
}
