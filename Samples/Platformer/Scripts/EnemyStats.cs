/// <summary>One kind of patrolling enemy.</summary>
public sealed class EnemyStats : DataAsset
{
    public string Title = "Slime";
    public float Speed = 1.6f;
    public float Range = 3.5f;                   // how far it walks each way from where it started
    public Vector3 Tint = new(1f, 1f, 1f);
}
