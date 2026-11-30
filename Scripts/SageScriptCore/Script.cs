namespace Sage;

/// <summary>
/// Base class of all game scripts. Add any of these methods (any access level) and the engine finds them:
///   void Start()              once, when the script is created
///   void Update()             every frame: read "pressed" input here
///   void FixedUpdate()        fixed 60 Hz, right after the physics step
///   void Hit(Entity other)    this object just started touching another (needs physics and a collider)
///   void Draw()               screen pass: DrawText works only here
///   void End()                when the script is removed
/// Any other method is your own: name it what you like and call it yourself.
/// </summary>
public abstract class Script { }
