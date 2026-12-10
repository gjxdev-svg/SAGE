using System.Numerics;
using Sage.Interop;

namespace Sage;

/// <summary>The mixer groups a sound can belong to.</summary>
public enum SoundBus
{
    /// <summary>Everything. Only used with <see cref="Mixer"/>.</summary>
    Master = 0,
    /// <summary>Long background tracks. Streamed from disk instead of loaded whole.</summary>
    Music = 1,
    /// <summary>Short sounds: jumps, hits, pickups.</summary>
    Effects = 2
}

/// <summary>
/// One playing sound. <see cref="Sound.Play"/> returns it; keep it only if you want to change or stop the sound later.
/// A voice that has finished (or was stopped) is no longer <see cref="Alive"/>, and its members do nothing.
/// <code>Voice engine = Sound.Play("engine", loop: true);   ...   engine.Pitch = 1f + speed * 0.1f;   ...   engine.Stop();</code>
/// </summary>
public sealed class Voice
{
    readonly uint _id;
    internal Voice(uint id) => _id = id;

    /// <summary>False when the clip was not found, so nothing is playing.</summary>
    public bool Valid => _id != 0;

    /// <summary>True until the sound ends or is stopped (a paused sound is still alive).</summary>
    public bool Alive => _id != 0 && Native.VoiceOp(_id, (int)Op.IsPaused, 0, 0, out _);

    public bool IsPlaying => _id != 0 && Native.VoiceOp(_id, (int)Op.IsPlaying, 0, 0, out float r) && r > 0.5f;
    public bool IsPaused  => _id != 0 && Native.VoiceOp(_id, (int)Op.IsPaused, 0, 0, out float r) && r > 0.5f;

    /// <summary>0 is silent, 1 is the clip's own loudness.</summary>
    public float Volume { set => Send(Op.SetVolume, value); }
    /// <summary>1 is normal speed. 2 is an octave up and twice as fast; 0.5 an octave down and half as fast.</summary>
    public float Pitch  { set => Send(Op.SetPitch, value); }
    /// <summary>-1 is the left speaker only, 0 the middle, 1 the right.</summary>
    public float Pan    { set => Send(Op.SetPan, value); }
    public bool  Loop   { set => Send(Op.SetLoop, value ? 1f : 0f); }

    /// <summary>Playback position in seconds.</summary>
    public float Time
    {
        get => Query(Op.GetTime);
        set => Send(Op.Seek, value);
    }
    /// <summary>Length of the clip in seconds.</summary>
    public float Length => Query(Op.GetLength);

    /// <summary>Where the sound comes from, for a sound made with <see cref="Sound.PlayAt"/>.</summary>
    public Vector2 Position { set => Send(Op.SetPosition, value.X, value.Y); }

    /// <summary>Makes the sound quieter with distance from the listener (the camera). Full volume up to
    /// <paramref name="nearDistance"/>, silent beyond <paramref name="farDistance"/>. Both in world units.</summary>
    public void MakeSpatial(float nearDistance = 2f, float farDistance = 20f) => Send(Op.SetSpatial, nearDistance, farDistance);

    public void Pause()  => Send(Op.Pause);
    public void Resume() => Send(Op.Resume);
    public void Stop()   => Send(Op.Stop);

    void Send(Op op, float a = 0f, float b = 0f) { if (_id != 0) Native.VoiceOp(_id, (int)op, a, b, out _); }
    float Query(Op op) => _id != 0 && Native.VoiceOp(_id, (int)op, 0, 0, out float r) ? r : 0f;

    // Same numbers as VoiceOpKind in Editor/Audio/AudioEngine.h.
    enum Op { Stop = 0, Pause, Resume, SetVolume, SetPitch, SetPan, SetLoop, IsPlaying, SetPosition, SetSpatial, Seek, GetTime, GetLength, IsPaused }
}

/// <summary>
/// Plays sounds. Put .wav, .mp3 or .flac files anywhere under Assets and use the file name without its extension.
/// <code>Sound.Play("coin");                          // one short sound
/// Sound.PlayMusic("theme");                     // loops until stopped
/// Sound.PlayAt("explosion", transform.position); // louder when the camera is close</code>
/// </summary>
public static class Sound
{
    /// <summary>Plays a short sound. Returns the voice, which you can ignore.</summary>
    public static Voice Play(string clip, float volume = 1f, float pitch = 1f, float pan = 0f, bool loop = false)
        => new(Native.PlaySound(clip, volume, pitch, pan, loop, (int)SoundBus.Effects));

    /// <summary>Plays a long background track; it repeats until you stop it.</summary>
    public static Voice PlayMusic(string clip, float volume = 1f, bool loop = true)
        => new(Native.PlaySound(clip, volume, 1f, 0f, loop, (int)SoundBus.Music));

    /// <summary>Plays a sound at a place in the world: it gets quieter the farther the camera is from it.</summary>
    public static Voice PlayAt(string clip, Vector2 position, float volume = 1f, float nearDistance = 2f, float farDistance = 20f, float pitch = 1f)
    {
        var v = new Voice(Native.PlaySound(clip, volume, pitch, 0f, false, (int)SoundBus.Effects));
        v.Position = position;
        v.MakeSpatial(nearDistance, farDistance);
        return v;
    }

    /// <summary>The same as <see cref="Play"/> with a small random pitch change, so repeated sounds (steps, hits) do not sound identical.</summary>
    public static Voice PlayVaried(string clip, float volume = 1f, float pitchRange = 0.1f)
        => Play(clip, volume, 1f + (Random.Shared.NextSingle() * 2f - 1f) * pitchRange);

    /// <summary>Length of a clip in seconds, or 0 when it does not exist.</summary>
    public static float Length(string clip) => Native.ClipLength(clip);

    /// <summary>Stops every sound that is playing.</summary>
    public static void StopAll() => Native.StopAllSounds();
}

/// <summary>Volume of each mixer group, 0 to 1. The values start from Player Settings, Audio.</summary>
public static class Mixer
{
    public static float Master  { get => Native.BusVolume(0); set => Native.SetBusVolume(0, value); }
    public static float Music   { get => Native.BusVolume(1); set => Native.SetBusVolume(1, value); }
    public static float Effects { get => Native.BusVolume(2); set => Native.SetBusVolume(2, value); }
}

public static partial class Api
{
    /// <summary>Plays a short sound from Assets (file name without extension).</summary>
    [Blueprint("Audio")] public static void PlaySound(string clip, float volume = 1f, float pitch = 1f) => Sound.Play(clip, volume, pitch);

    /// <summary>Plays a long background track that repeats.</summary>
    [Blueprint("Audio")] public static void PlayMusic(string clip, float volume = 1f) => Sound.PlayMusic(clip, volume);

    /// <summary>Stops every sound.</summary>
    [Blueprint("Audio")] public static void StopAllSounds() => Native.StopAllSounds();

    /// <summary>Sets the volume of a mixer group: 0 Master, 1 Music, 2 Effects.</summary>
    [Blueprint("Audio")] public static void SetVolume(int group, float volume) => Native.SetBusVolume(group, volume);
}

public readonly partial record struct Entity
{
    /// <summary>Plays a sound that comes from this object's position.</summary>
    public Voice PlaySound(string clip, float volume = 1f, float nearDistance = 2f, float farDistance = 20f)
        => Sound.PlayAt(clip, Position(), volume, nearDistance, farDistance);
}
