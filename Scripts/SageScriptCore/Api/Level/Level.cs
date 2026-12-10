using System.Numerics;
using Sage.Interop;

namespace Sage;

public static partial class Api
{
    /// <summary>Width and height of the level, in tiles.</summary>
    [Blueprint("Level")] public static Vector2 LevelSize() => Native.LevelSize();
    /// <summary>Number of spawn markers in the level.</summary>
    [Blueprint("Level")] public static int SpawnCount() => Native.LevelSpawnCount();

    /// <summary>Gets the symbol and position of one spawn marker. Returns false if there is none at that index.</summary>
    public static bool TryGetSpawn(int index, out char symbol, out Vector2 position) =>
        Native.TryGetLevelSpawn(index, out symbol, out position);

    /// <summary>Asks the game to restart the level.</summary>
    [Blueprint("Level")] public static void RestartLevel() => Native.RequestRestart();
    /// <summary>Shows or hides the collision outlines.</summary>
    [Blueprint("Level")] public static void ToggleDebugDraw() => Native.ToggleDebugDraw();
}
