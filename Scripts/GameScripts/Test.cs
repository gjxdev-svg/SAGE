using Sage;
using static Sage.Api;
using System.Numerics;

public sealed partial class Test : Script
{
    // Start is called once, before the first frame update
    void Start()
    {
        Print("Start Time Done");
    }

    // Update is called once per frame
    void Update()
    {
        Print("Started");
    }

    // Draw is called once per frame, after Update. Screen drawing such as DrawText only works here.
    void Draw()
    {
        if (Held("F"))
        {
            DrawText("Hello", 20, 20, 24);
        }
    }
}
