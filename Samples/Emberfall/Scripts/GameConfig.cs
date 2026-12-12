// Data assets. They live as .asset files under Assets/ and get picked in dropdowns in the Inspector.

public sealed class EnemyStats : DataAsset
{
    public string Title = "Enemy";
    [Min(1)] public int Health = 1;
    public float Speed = 2f;
    public float Range = 3f;                 // patrol distance each way (slime) or leash length (bat)
    public float Sight = 6f;                 // how far it notices the player, 0 = never
    public Vector3 Tint = new(1f, 1f, 1f);
    public bool Flies;
}

public sealed class StageInfo : DataAsset
{
    public string Title = "Stage";
    public string MapFile = "Maps/world1.txt";
    public string Music = "";
    public float Gravity = -32f;
    public float ParTime = 90f;              // seconds, beating it is one star
    public Vector3 Tint = new(1f, 1f, 1f);   // multiplies the tiles
    public StageInfo? Next;
}

public sealed class GameConfig : DataAsset
{
    [Header("Run")]
    [Range(2f, 14f)] public float MoveSpeed = 7.5f;
    public float GroundAcceleration = 80f;
    public float AirAcceleration = 45f;

    [Header("Jump")]
    public float JumpSpeed = 14.5f;
    [Tooltip("Can still jump this long after leaving a ledge")] public float CoyoteTime = 0.1f;
    [Tooltip("A jump pressed this early before landing still counts")] public float JumpBuffer = 0.12f;
    public float JumpHoldTime = 0.22f;
    public float FallMultiplier = 1.5f;
    [Min(0)] public int AirJumps = 1;

    [Header("Dash")]
    public float DashSpeed = 17f;
    public float DashTime = 0.16f;
    public float DashCooldown = 0.55f;

    [Header("Bounce")]
    public float StompBounce = 10f;
    public float BounceSpeed = 21f;

    [Header("Health")]
    [Min(1)] public int MaxHearts = 3;
    public float InvulnerableTime = 1.4f;

    [Header("Camera")]
    [Range(6f, 24f)] public float CameraHeight = 12f;

    [Header("Content")]
    public StageInfo? FirstStage;
    public EnemyStats? Slime;
    public EnemyStats? Bat;
    public EnemyStats? Turret;
}
