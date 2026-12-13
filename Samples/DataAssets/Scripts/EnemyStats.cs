/// <summary>A data asset: the numbers for one kind of enemy. Make new ones in the Project panel:
/// right-click > Create > Data Asset > EnemyStats.</summary>
public sealed class EnemyStats : DataAsset
{
    public string Title = "Enemy";
    public int Health = 10;
    public float Speed = 1.5f;
    public bool Flies;
    public Vector2 SpawnOffset;
    // A reference to another EnemyStats asset, picked from a dropdown in the Inspector. It does nothing by itself: it is
    // just data, and your script decides what "upgrade" means (EnemyTest prints it; a real game might spawn that enemy).
    public EnemyStats? Upgrade;
}
