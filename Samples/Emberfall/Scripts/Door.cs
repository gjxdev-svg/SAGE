using System.Collections;

// Solid until someone calls Open() (the game does, through SendMessage, once the key is found).
public sealed class Door : Script
{
    void Open() => StartRoutine(Fade());

    IEnumerator Fade()
    {
        SetEnabled("BoxCollider2D", false);
        for (float t = 0f; t < 0.5f; t += DeltaTime())
        {
            SetColor(0.6f, 0.4f, 1f, 1f - t * 2f);
            yield return null;
        }
        Destroy();
    }
}
