#include "Audio/AudioEngine.h"

#include "Core/Log.h"
#include "miniaudio/miniaudio.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace Sage {

    namespace {
        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
        bool IsSoundFile(const std::filesystem::path& p) {
            const std::string e = Lower(p.extension().string());
            return e == ".wav" || e == ".mp3" || e == ".flac" || e == ".ogg";
        }
        constexpr uint32_t kSampleRate = 48000;
        constexpr int kMaxVoices = 64;
    }

    struct AudioEngine::Impl {
        struct Voice {
            ma_sound    sound{};
            std::string clip;
            bool        paused = false;
            bool        loop = false;
            bool        heldByPauseAll = false;   // stopped by PauseAll, so only PauseAll(false) may start it again
        };

        ma_engine engine{};
        ma_sound_group music{};
        ma_sound_group effects{};
        bool ready = false;
        bool device = false;
        float busVolume[3] = { 1.0f, 1.0f, 1.0f };
        std::filesystem::path root;
        std::unordered_map<std::string, std::filesystem::path> byName;   // lower-case stem -> file
        bool scanned = false;
        std::unordered_map<uint32_t, std::unique_ptr<Voice>> voices;
        uint32_t nextId = 1;
        bool warnedOgg = false;
        bool allPaused = false;

        void Scan() {
            byName.clear();
            std::error_code ec;
            if (!root.empty())
                for (const auto& e : std::filesystem::recursive_directory_iterator(root, ec))
                    if (e.is_regular_file(ec) && IsSoundFile(e.path())) byName.emplace(Lower(e.path().stem().string()), e.path());
            scanned = true;
        }

        std::filesystem::path Resolve(const std::string& clip) {
            if (clip.empty()) return {};
            std::error_code ec;
            std::filesystem::path p = clip;
            if (p.is_absolute() && std::filesystem::exists(p, ec)) return p;
            if (!root.empty() && std::filesystem::exists(root / p, ec)) return root / p;
            if (!scanned) Scan();
            const std::string key = Lower(p.stem().string());
            auto it = byName.find(key);
            if (it == byName.end()) { Scan(); it = byName.find(key); }   // a file added since the last scan
            return it == byName.end() ? std::filesystem::path{} : it->second;
        }

        void Free(uint32_t id) {
            auto it = voices.find(id);
            if (it == voices.end()) return;
            ma_sound_uninit(&it->second->sound);
            voices.erase(it);
        }
    };

    AudioEngine::AudioEngine() : m_impl(std::make_unique<Impl>()) {}
    AudioEngine::~AudioEngine() { Shutdown(); }

    AudioEngine& AudioEngine::Get() {
        static AudioEngine instance;
        return instance;
    }

    bool AudioEngine::Init() {
        if (m_impl->ready) return true;
        ma_engine_config cfg = ma_engine_config_init();
        ma_result r = ma_engine_init(&cfg, &m_impl->engine);
        m_impl->device = (r == MA_SUCCESS);
        if (r != MA_SUCCESS) {
            // No usable output device: keep going with a silent mixer that Update() steps by hand.
            cfg = ma_engine_config_init();
            cfg.noDevice = MA_TRUE;
            cfg.channels = 2;
            cfg.sampleRate = kSampleRate;
            r = ma_engine_init(&cfg, &m_impl->engine);
            if (r != MA_SUCCESS) { SAGE_LOG_ERROR("[audio] cannot start the mixer (%d)", static_cast<int>(r)); return false; }
            SAGE_LOG_WARN("[audio] no sound device found: running silent");
        } else {
            SAGE_LOG_INFO("[audio] mixer started, %u Hz", ma_engine_get_sample_rate(&m_impl->engine));
        }
        ma_sound_group_init(&m_impl->engine, 0, nullptr, &m_impl->music);
        ma_sound_group_init(&m_impl->engine, 0, nullptr, &m_impl->effects);
        m_impl->ready = true;
        SetBusVolume(AudioBus::Master, m_impl->busVolume[0]);
        SetBusVolume(AudioBus::Music, m_impl->busVolume[1]);
        SetBusVolume(AudioBus::Effects, m_impl->busVolume[2]);
        return true;
    }

    void AudioEngine::Shutdown() {
        if (!m_impl || !m_impl->ready) return;
        StopAll();
        ma_sound_group_uninit(&m_impl->music);
        ma_sound_group_uninit(&m_impl->effects);
        ma_engine_uninit(&m_impl->engine);
        m_impl->ready = false;
    }

    bool AudioEngine::Ready() const { return m_impl->ready; }
    bool AudioEngine::HasDevice() const { return m_impl->ready && m_impl->device; }

    void AudioEngine::SetAssetRoot(const std::filesystem::path& root) {
        m_impl->root = root;
        m_impl->scanned = false;
    }

    uint32_t AudioEngine::Play(const std::string& clip, float volume, float pitch, float pan, bool loop, AudioBus bus) {
        if (!m_impl->ready) return 0;
        if (static_cast<int>(m_impl->voices.size()) >= kMaxVoices) {
            // Drop the oldest finished voice first; if every voice is busy the new sound is skipped.
            Update(0.0f);
            if (static_cast<int>(m_impl->voices.size()) >= kMaxVoices) return 0;
        }
        const std::filesystem::path file = m_impl->Resolve(clip);
        if (file.empty()) {
            SAGE_LOG_WARN("[audio] no sound named '%s' (looked in %s)", clip.c_str(), m_impl->root.string().c_str());
            return 0;
        }
        if (Lower(file.extension().string()) == ".ogg" && !m_impl->warnedOgg) {
            m_impl->warnedOgg = true;
            SAGE_LOG_WARN("[audio] .ogg files are not supported yet; use .wav, .mp3 or .flac");
        }

        auto voice = std::make_unique<Impl::Voice>();
        ma_sound_group* group = bus == AudioBus::Music ? &m_impl->music : &m_impl->effects;
        const ma_uint32 flags = bus == AudioBus::Music ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE;
        const std::string path = file.string();
        if (ma_sound_init_from_file(&m_impl->engine, path.c_str(), flags, group, nullptr, &voice->sound) != MA_SUCCESS) {
            SAGE_LOG_WARN("[audio] could not decode %s", path.c_str());
            return 0;
        }
        ma_sound_set_spatialization_enabled(&voice->sound, MA_FALSE);
        ma_sound_set_volume(&voice->sound, std::max(0.0f, volume));
        ma_sound_set_pitch(&voice->sound, std::clamp(pitch, 0.05f, 8.0f));
        ma_sound_set_pan(&voice->sound, std::clamp(pan, -1.0f, 1.0f));
        ma_sound_set_looping(&voice->sound, loop ? MA_TRUE : MA_FALSE);
        voice->clip = clip;
        voice->loop = loop;
        if (m_impl->allPaused) voice->heldByPauseAll = true;   // started during a global pause: wait for the resume
        else ma_sound_start(&voice->sound);

        const uint32_t id = m_impl->nextId++;
        m_impl->voices.emplace(id, std::move(voice));
        return id;
    }

    bool AudioEngine::VoiceOp(uint32_t id, VoiceOpKind op, float a, float b, float* out) {
        if (out) *out = 0.0f;
        auto it = m_impl->voices.find(id);
        if (it == m_impl->voices.end()) return false;
        Impl::Voice& v = *it->second;
        ma_sound* s = &v.sound;
        switch (op) {
        case VoiceOpKind::Stop:        m_impl->Free(id); break;
        case VoiceOpKind::Pause:       ma_sound_stop(s); v.paused = true; break;
        case VoiceOpKind::Resume:      if (v.paused) { ma_sound_start(s); v.paused = false; } break;
        case VoiceOpKind::SetVolume:   ma_sound_set_volume(s, std::max(0.0f, a)); break;
        case VoiceOpKind::SetPitch:    ma_sound_set_pitch(s, std::clamp(a, 0.05f, 8.0f)); break;
        case VoiceOpKind::SetPan:      ma_sound_set_pan(s, std::clamp(a, -1.0f, 1.0f)); break;
        case VoiceOpKind::SetLoop:     v.loop = a != 0.0f; ma_sound_set_looping(s, v.loop ? MA_TRUE : MA_FALSE); break;
        case VoiceOpKind::IsPlaying:   if (out) *out = (!v.paused && ma_sound_is_playing(s)) ? 1.0f : 0.0f; break;
        case VoiceOpKind::IsPaused:    if (out) *out = v.paused ? 1.0f : 0.0f; break;
        case VoiceOpKind::SetPosition: ma_sound_set_position(s, a, b, 0.0f); break;
        case VoiceOpKind::SetSpatial: {
            // a = distance up to which the sound is at full volume, b = distance at which it is silent. a <= 0 turns it off.
            if (a <= 0.0f) { ma_sound_set_spatialization_enabled(s, MA_FALSE); break; }
            ma_sound_set_spatialization_enabled(s, MA_TRUE);
            ma_sound_set_attenuation_model(s, ma_attenuation_model_linear);
            ma_sound_set_min_distance(s, a);
            ma_sound_set_max_distance(s, std::max(b, a + 0.01f));
            break;
        }
        case VoiceOpKind::Seek: {
            const ma_uint32 rate = ma_engine_get_sample_rate(&m_impl->engine);
            ma_sound_seek_to_pcm_frame(s, static_cast<ma_uint64>(std::max(0.0f, a) * rate));
            break;
        }
        case VoiceOpKind::GetTime: {
            float t = 0.0f; ma_sound_get_cursor_in_seconds(s, &t);
            if (out) *out = t;
            break;
        }
        case VoiceOpKind::GetLength: {
            float t = 0.0f; ma_sound_get_length_in_seconds(s, &t);
            if (out) *out = t;
            break;
        }
        }
        return true;
    }

    void AudioEngine::StopAll() {
        if (!m_impl) return;
        std::vector<uint32_t> ids;
        for (auto& [id, v] : m_impl->voices) ids.push_back(id);
        for (uint32_t id : ids) m_impl->Free(id);
    }

    void AudioEngine::PauseAll(bool paused) {
        if (!m_impl->ready || paused == m_impl->allPaused) return;   // the editor calls this every frame: act on changes only
        m_impl->allPaused = paused;
        for (auto& [id, v] : m_impl->voices) {
            if (paused) {
                if (!v->paused && ma_sound_is_playing(&v->sound)) { ma_sound_stop(&v->sound); v->heldByPauseAll = true; }
            } else if (v->heldByPauseAll) {
                v->heldByPauseAll = false;
                if (!v->paused) ma_sound_start(&v->sound);   // never touch a voice that had already finished
            }
        }
    }

    void AudioEngine::SetBusVolume(AudioBus bus, float volume) {
        const int i = std::clamp(static_cast<int>(bus), 0, 2);
        m_impl->busVolume[i] = std::clamp(volume, 0.0f, 4.0f);
        if (!m_impl->ready) return;
        if (i == 0) ma_engine_set_volume(&m_impl->engine, m_impl->busVolume[0]);
        else ma_sound_group_set_volume(i == 1 ? &m_impl->music : &m_impl->effects, m_impl->busVolume[i]);
    }

    float AudioEngine::GetBusVolume(AudioBus bus) const { return m_impl->busVolume[std::clamp(static_cast<int>(bus), 0, 2)]; }

    void AudioEngine::SetListener(float x, float y) {
        if (m_impl->ready) ma_engine_listener_set_position(&m_impl->engine, 0, x, y, 0.0f);
    }

    float AudioEngine::ClipLength(const std::string& clip) {
        if (!m_impl->ready) return 0.0f;
        const std::filesystem::path file = m_impl->Resolve(clip);
        if (file.empty()) return 0.0f;
        ma_decoder dec;
        const std::string path = file.string();
        if (ma_decoder_init_file(path.c_str(), nullptr, &dec) != MA_SUCCESS) return 0.0f;
        ma_uint64 frames = 0;
        ma_decoder_get_length_in_pcm_frames(&dec, &frames);
        const float rate = static_cast<float>(dec.outputSampleRate);
        ma_decoder_uninit(&dec);
        return rate > 0.0f ? static_cast<float>(frames) / rate : 0.0f;
    }

    int AudioEngine::ActiveVoices() const { return static_cast<int>(m_impl->voices.size()); }

    void AudioEngine::Update(float dt) {
        if (!m_impl->ready) return;
        if (!m_impl->device && dt > 0.0f) {   // no device pulls audio, so pull it here to move time forward
            static std::vector<float> scratch;
            ma_uint64 frames = static_cast<ma_uint64>(std::min(dt, 0.25f) * kSampleRate);
            scratch.resize(static_cast<size_t>(frames) * 2);
            ma_engine_read_pcm_frames(&m_impl->engine, scratch.data(), frames, nullptr);
        }
        std::vector<uint32_t> done;
        for (auto& [id, v] : m_impl->voices)
            if (!v->paused && !v->loop && ma_sound_at_end(&v->sound)) done.push_back(id);
        for (uint32_t id : done) m_impl->Free(id);
    }

} // namespace Sage
