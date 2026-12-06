/// <summary>The game's tuning numbers. A data asset: edit Assets/Config/Game.asset in the Inspector, then press R in the game.</summary>
public sealed class GameConfig : DataAsset
{
    public string MapFile = "Maps/world1.txt";   // text map in Assets/
    public float MoveSpeed = 7f;
    public float JumpSpeed = 12f;
    public float GroundAcceleration = 70f;
    public float AirAcceleration = 40f;
    public float CoyoteTime = 0.1f;              // can still jump this long after running off a ledge
    public float JumpBuffer = 0.12f;             // a jump pressed this long before landing still counts
    public float StompBounce = 9f;
    public float DashSpeed = 14f;
    public float CameraHeight = 12f;
    public float Gravity = -9.81f;
    public EnemyStats? Slime;                    // another data asset
}
