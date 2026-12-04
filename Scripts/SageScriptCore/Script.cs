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
/// A script is one file: Name.cs. The Scripting panel shows the same class as blocks too (functions with inputs and outputs,
/// variables, If / For / Switch, every [Blueprint] function of the engine API) and edits the file when you edit the blocks.
/// (Older projects may still have a Blueprints/Name.g.cs half defining Blueprint_Start, Blueprint_Update ...: the engine calls
/// the Blueprint_ version first, then yours.)
/// </summary>
public abstract class Script { }
