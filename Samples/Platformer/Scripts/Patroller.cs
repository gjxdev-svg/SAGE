/// <summary>A slime that walks back and forth. Its speed, range and colour come from an EnemyStats data asset.</summary>
public sealed class Patroller : Script
{
    float _startX, _direction = 1f, _speed = 1.6f, _range = 3.5f;

    void Start()
    {
        _startX = Position().X;
        ThisObject.AddPhysics(fixedRotation: true);
        ThisObject.AddCollider(0.8f, 0.7f, offsetY: -0.1f, friction: 0f);

        EnemyStats? stats = Game.Current?.Settings.Slime;
        if (stats is not null)
        {
            _speed = stats.Speed; _range = stats.Range;
            SetColor(stats.Tint.X, stats.Tint.Y, stats.Tint.Z);
        }
    }

    void FixedUpdate()
    {
        float x = Position().X;
        if (x > _startX + _range) _direction = -1f;
        if (x < _startX - _range) _direction = 1f;

        Vector2 v = Velocity();
        if (MathF.Abs(v.X) < 0.1f && ThisObject.OnGround()) _direction = -_direction;   // bumped into a wall
        SetVelocity(_direction * _speed, v.Y);
        Flip(_direction < 0f);
    }
}
