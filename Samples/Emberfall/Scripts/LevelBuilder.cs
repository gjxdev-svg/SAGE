// Turns a text map into objects. Symbols are listed at the top of every map file.
public static class LevelBuilder
{
    // cells of the engine's built-in atlas
    public static class Cell { public const int Dirt = 1, Grass = 2, Brick = 3, Spike = 4, Coin = 5, Player = 6, Flag = 7, Crate = 8; }

    public sealed class Result
    {
        public Vector2 Size, PlayerStart, Goal;
        public int Coins;
        public readonly List<Entity> Spawned = [];
        public readonly List<Vector2> Beacons = [];
    }

    // backdrop: tiles only, no collision and no enemies. Used behind the title menu.
    public static Result? Build(string map, StageInfo stage, GameConfig config, bool backdrop = false)
    {
        var rows = new List<string>();
        var hints = new Queue<string>();
        foreach (string raw in map.Replace("\r", "").Split('\n'))
        {
            if (raw.StartsWith(";hint ")) { hints.Enqueue(raw.Substring(6).Trim()); continue; }
            if (raw.Length > 0 && raw[0] != ';') rows.Add(raw);
        }
        if (rows.Count == 0) { PrintWarning("The map is empty"); return null; }

        var result = new Result { Size = new Vector2(rows.Max(r => r.Length), rows.Count) };
        var tint = new Color(stage.Tint.X, stage.Tint.Y, stage.Tint.Z);
        char At(int col, int row) => row < 0 || row >= rows.Count || col < 0 || col >= rows[row].Length ? '.' : rows[row][col];
        float X(int col) => col + 0.5f;
        float Y(int row) => rows.Count - 1 - row + 0.5f;
        Entity Add(Entity e) { result.Spawned.Add(e); return e; }

        // one sprite per tile, one wide collider per horizontal run so the world has a few bodies, not hundreds
        for (int row = 0; row < rows.Count; row++)
        {
            int runStart = -1;
            for (int col = 0; col <= rows[row].Length; col++)
            {
                char c = At(col, row);
                bool solid = IsSolid(c);
                if (solid)
                {
                    int cell = c == 'b' ? Cell.Brick : IsSolid(At(col, row - 1)) ? Cell.Dirt : Cell.Grass;
                    Add(Spawn("Tile", X(col), Y(row), 1f, 1f, cell, 0)).SetColor(tint);
                    if (runStart < 0) runStart = col;
                }
                else if (runStart >= 0)
                {
                    if (!backdrop)
                    {
                        float width = col - runStart;
                        Entity body = Add(Spawn("Ground", runStart + width * 0.5f, Y(row), width, 1f, 0, 0));
                        body.AddPhysics(BodyType.Static);
                        body.AddCollider(width, 1f, friction: 0.4f);
                    }
                    runStart = -1;
                }
            }
        }

        if (backdrop) return result;

        for (int row = 0; row < rows.Count; row++)
        {
            for (int col = 0; col < rows[row].Length; col++)
            {
                float x = X(col), y = Y(row);
                switch (rows[row][col])
                {
                    case 'P':
                        result.PlayerStart = new Vector2(x, y);
                        Add(Spawn("Hearth", x, y - 0.25f, 0.8f, 0.5f, Cell.Crate, 1)).SetColor(1f, 0.55f, 0.2f);
                        break;

                    case 'o':
                        Add(Spawn("Coin", x, y, 0.7f, 0.7f, Cell.Coin, 2)).AddScript("Pickup");
                        result.Coins++;
                        break;

                    case '+':
                    {
                        Entity heart = Add(Spawn("Heart", x, y, 0.65f, 0.65f, Cell.Player, 2));
                        heart.SetColor(1f, 0.3f, 0.4f);
                        heart.AddScript("Pickup");
                        break;
                    }

                    case 'k':
                    {
                        Entity key = Add(Spawn("Key", x, y, 0.7f, 0.7f, Cell.Coin, 2));
                        key.SetColor(0.4f, 0.9f, 1f);
                        key.AddScript("Pickup");
                        break;
                    }

                    case 'D':
                    {
                        Entity door = Add(Spawn("Door", x, y, 1f, 1f, Cell.Brick, 3));
                        door.SetColor(0.6f, 0.4f, 1f);
                        door.AddPhysics(BodyType.Static);
                        door.AddCollider(1f, 1f);
                        door.AddScript("Door");
                        break;
                    }

                    case 'C':
                    {
                        // beacons come from a prefab
                        Entity beacon = Instantiate("Beacon", new Vector2(x, y));
                        if (beacon.Exists) { Add(beacon); result.Beacons.Add(new Vector2(x, y)); }
                        break;
                    }

                    case '^':
                    case 'v':
                    {
                        Entity spike = Add(Spawn("Spike", x, y, 1f, 1f, Cell.Spike, 1));
                        spike.AddPhysics(BodyType.Static);
                        spike.AddCollider(0.8f, 0.5f, offsetY: -0.25f);
                        if (rows[row][col] == 'v') spike.AddScript("Pulser");
                        break;
                    }

                    case 'c':
                    {
                        Entity crate = Add(Spawn("Crate", x, y, 1f, 1f, Cell.Crate, 3));
                        crate.AddScript("Crate");
                        break;
                    }

                    case 'e': Add(Spawn("Slime", x, y, 0.9f, 0.9f, Cell.Player, 4)).AddScript("Slime"); break;
                    case 'z': Add(Spawn("Bat", x, y, 0.8f, 0.8f, Cell.Player, 4)).AddScript("Bat"); break;

                    case 't':
                    {
                        Entity turret = Add(Spawn("Turret", x, y, 0.9f, 0.9f, Cell.Brick, 3));
                        turret.SetColor(1f, 0.45f, 0.35f);
                        turret.AddScript("Turret");
                        break;
                    }

                    case 's':
                    {
                        Entity saw = Add(Spawn("Saw", x, y, 0.9f, 0.9f, Cell.Spike, 3));
                        saw.SetColor(0.8f, 0.85f, 0.9f);
                        saw.AddScript("Saw");
                        break;
                    }

                    case 'u': Add(Spawn("LiftV", x, y, 2.5f, 0.4f, Cell.Brick, 1)).AddScript("Lift"); break;
                    case 'h': Add(Spawn("LiftH", x, y, 2.5f, 0.4f, Cell.Brick, 1)).AddScript("Lift"); break;

                    case 'j':
                    {
                        Entity pad = Add(Spawn("Pad", x, y - 0.35f, 1f, 0.3f, Cell.Brick, 1));
                        pad.SetColor(0.4f, 1f, 0.5f);
                        pad.AddScript("BouncePad");
                        break;
                    }

                    case 'w':
                    {
                        Entity fan = Add(Spawn("Fan", x, y - 0.2f, 1f, 0.6f, Cell.Crate, 1));
                        fan.SetColor(0.5f, 0.9f, 1f);
                        fan.AddScript("Fan");
                        break;
                    }

                    case 'i':
                    {
                        Entity sign = Add(Spawn("Signpost", x, y - 0.1f, 0.6f, 0.8f, Cell.Brick, 1));
                        sign.SetColor(1f, 0.85f, 0.5f);
                        Game.Current?.SetSignText(sign, hints.Count > 0 ? hints.Dequeue() : "");
                        sign.AddScript("Signpost");
                        break;
                    }

                    case 'F':
                        result.Goal = new Vector2(x, y);
                        Add(Spawn("Goal", x, y, 1f, 1.4f, Cell.Flag, 1)).AddScript("Goal");
                        break;
                }
            }
        }
        return result;
    }

    static bool IsSolid(char c) => c == '#' || c == 'b';
}
