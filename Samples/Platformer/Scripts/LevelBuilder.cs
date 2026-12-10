/// <summary>Turns the text map into objects: sprites for every tile, one wide collider for each run of ground,
/// and the gameplay objects (player, coins, spikes, enemies, lifts, flag).</summary>
public static class LevelBuilder
{
    /// <summary>Cells of the engine's placeholder atlas.</summary>
    public static class Cell { public const int Dirt = 1, Grass = 2, Brick = 3, Spike = 4, Coin = 5, Player = 6, Flag = 7, Crate = 8; }

    public sealed class Result
    {
        public Vector2 Size;
        public Vector2 PlayerStart;
        public int Coins;
        public readonly List<Entity> Spawned = [];
    }

    public static Result? Build(string map, GameConfig config)
    {
        var rows = new List<string>();
        foreach (string raw in map.Replace("\r", "").Split('\n'))
            if (raw.Length > 0 && raw[0] != ';') rows.Add(raw);
        if (rows.Count == 0) { PrintWarning("The map is empty"); return null; }

        var result = new Result { Size = new Vector2(rows.Max(r => r.Length), rows.Count) };
        char At(int col, int row) => row < 0 || row >= rows.Count || col < 0 || col >= rows[row].Length ? '.' : rows[row][col];
        float X(int col) => col + 0.5f;
        float Y(int row) => rows.Count - 1 - row + 0.5f;
        Entity Add(Entity e) { result.Spawned.Add(e); return e; }

        // Solid tiles: a sprite each, and one static collider per horizontal run (a few bodies instead of hundreds).
        for (int row = 0; row < rows.Count; row++)
        {
            int runStart = -1;
            for (int col = 0; col <= rows[row].Length; col++)
            {
                char c = At(col, row);
                bool solid = c == '#' || c == 'b';
                if (solid)
                {
                    int cell = c == 'b' ? Cell.Brick : IsSolid(At(col, row - 1)) ? Cell.Dirt : Cell.Grass;
                    Add(Spawn("Tile", X(col), Y(row), 1f, 1f, cell, 0));
                    if (runStart < 0) runStart = col;
                }
                else if (runStart >= 0)
                {
                    float width = col - runStart;
                    Entity body = Add(Spawn("Ground", runStart + width * 0.5f, Y(row), width, 1f, 0, 0));
                    body.AddPhysics(BodyType.Static);
                    body.AddCollider(width, 1f, friction: 0.4f);
                    runStart = -1;
                }
            }
        }

        // Everything else.
        for (int row = 0; row < rows.Count; row++)
        {
            for (int col = 0; col < rows[row].Length; col++)
            {
                float x = X(col), y = Y(row);
                switch (rows[row][col])
                {
                    case 'P': result.PlayerStart = new Vector2(x, y); break;

                    case 'o':
                        Add(Spawn("Coin", x, y, 0.8f, 0.8f, Cell.Coin, 2)).AddScript("Coin");
                        result.Coins++;
                        break;

                    case '^':
                    {
                        Entity spike = Add(Spawn("Spike", x, y, 1f, 1f, Cell.Spike, 1));
                        spike.AddPhysics(BodyType.Static);
                        spike.AddCollider(0.8f, 0.5f, offsetY: -0.25f);
                        break;
                    }

                    case 'v':   // a spike that goes away and comes back: the Pulser switches its collider off and on
                    {
                        Entity spike = Add(Spawn("Spike", x, y, 1f, 1f, Cell.Spike, 1));
                        spike.AddPhysics(BodyType.Static);
                        spike.AddCollider(0.8f, 0.5f, offsetY: -0.25f);
                        spike.AddScript("Pulser");
                        break;
                    }

                    case 'c':
                    {
                        Entity crate = Add(Spawn("Crate", x, y, 1f, 1f, Cell.Crate, 3));
                        crate.AddPhysics(damping: 0.1f);
                        crate.AddCollider(0.96f, 0.96f, bounce: 0.05f);
                        break;
                    }

                    case 'e':
                        Add(Spawn("Slime", x, y, 0.9f, 0.9f, Cell.Player, 4)).AddScript("Patroller");
                        break;

                    case 'u':
                        Add(Spawn("Lift", x, y, 2.5f, 0.4f, Cell.Brick, 1)).AddScript("Lift");
                        break;

                    case 'F':
                    {
                        // The flag needs a body and a trigger zone, or the player could never touch it.
                        Entity goal = Add(Spawn("Goal", x, y, 1f, 1f, Cell.Flag, 1));
                        goal.AddPhysics(BodyType.Static);
                        goal.AddTrigger(1f, 1.4f);
                        break;
                    }
                }
            }
        }
        return result;
    }

    static bool IsSolid(char c) => c == '#' || c == 'b';
}
