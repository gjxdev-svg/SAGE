// Moving platform. LiftV goes up and down, LiftH left and right. The player reads its velocity to ride along.
public sealed class Lift : Script
{
    bool _horizontal;
    float _base, _dir = 1f, _range = 5f;
    const float Speed = 2f;

    void Start()
    {
        _horizontal = ThisObject.Is("LiftH");
        _base = _horizontal ? Position().X : Position().Y;
        if (_horizontal) _range = 7f;
        AddPhysics(BodyType.Kinematic);
        AddCollider(2.5f, 0.4f, friction: 1f);
    }

    void FixedUpdate()
    {
        float pos = _horizontal ? Position().X : Position().Y;
        if (pos > _base + _range) _dir = -1f;
        else if (pos < _base) _dir = 1f;
        float v = _dir * Speed;
        if (_horizontal) SetVelocity(v, 0f); else SetVelocity(0f, v);
    }
}
