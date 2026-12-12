// A spinning blade that slides back and forth. Kinematic, so nothing pushes it.
public sealed class Saw : Script
{
    const float Range = 2.5f, Speed = 2.2f;
    float _startX, _dir = 1f;

    void Start()
    {
        _startX = Position().X;
        AddPhysics(BodyType.Kinematic);
        AddCircleCollider(0.42f);
        ThisObject.SetAngularVelocity(-9f);
    }

    void FixedUpdate()
    {
        float x = Position().X;
        if (x > _startX + Range) _dir = -1f;
        else if (x < _startX - Range) _dir = 1f;
        SetVelocity(_dir * Speed, 0f);
    }
}
