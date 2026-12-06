/// <summary>A platform that goes up and down. Kinematic: it moves by its velocity and nothing pushes it.</summary>
public sealed class Lift : Script
{
    float _baseY, _direction = 1f;
    const float Height = 5f, Speed = 2f;

    void Start()
    {
        _baseY = Position().Y;
        ThisObject.AddPhysics(BodyType.Kinematic);
        ThisObject.AddCollider(2.5f, 0.4f);
    }

    void FixedUpdate()
    {
        float y = Position().Y;
        if (y > _baseY + Height) _direction = -1f;
        if (y < _baseY) _direction = 1f;
        SetVelocity(0f, _direction * Speed);
    }
}
