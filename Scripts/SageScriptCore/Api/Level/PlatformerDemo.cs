using Sage.Interop;

namespace Sage;

public static partial class Api
{
    /// <summary>Platformer demo only: sends coins, deaths and time to the game.</summary>
    public static void SetStats(int coins, int total, int deaths, float time) => Native.SetStats(coins, total, deaths, time);
    /// <summary>Platformer demo only: true once after the crate rain button is clicked.</summary>
    public static bool ConsumeCrateRain() => Native.ConsumeCrateRain();
}
