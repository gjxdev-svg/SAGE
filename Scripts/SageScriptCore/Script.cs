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
///
/// A script can be one class in two files: your code (Name.cs) and its blueprint (Blueprints/Name.g.cs, generated), both written
/// "public sealed partial class Name : Script". The blueprint half defines Blueprint_Start, Blueprint_Update, Blueprint_Hit ...
/// The engine calls the Blueprint_ version first, then yours.
/// </summary>
public abstract class Script { }
