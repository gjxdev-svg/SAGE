// Afterimage of the dash.
public sealed class Fader : Script
{
    const float Life = 0.28f;
    float _age;

    void Update()
    {
        _age += DeltaTime();
        float a = 1f - _age / Life;
        if (a <= 0f) { Destroy(); return; }
        SetColor(0.5f, 0.8f, 1f, a * 0.6f);
    }
}
