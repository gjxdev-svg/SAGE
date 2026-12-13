#pragma once

// Sound playback for the whole engine: one mixer, three buses (Master, Music, Effects), any number of voices.
// A voice is one playing instance of a clip. Scripts reach this through the Sound API; the AudioSource component
// uses it too. Main thread only.
//
// With no sound device (a server, a CI machine) the engine still runs: the mixer is stepped by Update(), so voices
// start, finish and report their state the same way, they just make no noise.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace Sage {

    enum class AudioBus : int { Master = 0, Music = 1, Effects = 2 };

    // What VoiceOp can do to a voice.
    enum class VoiceOpKind : int {
        Stop = 0, Pause = 1, Resume = 2, SetVolume = 3, SetPitch = 4, SetPan = 5, SetLoop = 6,
        IsPlaying = 7, SetPosition = 8, SetSpatial = 9, Seek = 10, GetTime = 11, GetLength = 12, IsPaused = 13
    };

    class AudioEngine {
    public:
        static AudioEngine& Get();

        bool Init();                         // safe to call twice
        void Shutdown();
        bool Ready() const;
        bool HasDevice() const;              // false: running without a sound device

        void SetAssetRoot(const std::filesystem::path& root);

        // Starts a clip. `clip` is a name ("jump"), a path under Assets ("Audio/jump.wav") or an absolute path.
        // Returns a voice id, or 0 when the clip was not found or could not be decoded.
        uint32_t Play(const std::string& clip, float volume, float pitch, float pan, bool loop, AudioBus bus);

        // a / b are the arguments of the operation (see VoiceOpKind); results come back through `out`.
        // Returns false when the voice no longer exists.
        bool VoiceOp(uint32_t voice, VoiceOpKind op, float a, float b, float* out);

        void  StopAll();
        void  PauseAll(bool paused);
        void  SetBusVolume(AudioBus bus, float volume);
        float GetBusVolume(AudioBus bus) const;
        void  SetListener(float x, float y);
        float ClipLength(const std::string& clip);   // seconds, 0 when unknown
        int   ActiveVoices() const;

        void Update(float dt);               // frees voices that finished; steps the mixer when there is no device

    private:
        AudioEngine();
        ~AudioEngine();
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

} // namespace Sage
