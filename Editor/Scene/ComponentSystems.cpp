#include "Scene/ComponentSystems.h"

#include "Scene/ComponentState.h"
#include "Scene/Components.h"
#include "Scene/Components2D.h"
#include "Audio/AudioEngine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace Sage {

    ComponentSystems::ComponentSystems(Scene& scene) : m_scene(scene) {}

    std::vector<int> ComponentSystems::ParseFrames(const std::string& text) {
        std::vector<int> frames;
        size_t i = 0;
        auto skip = [&] { while (i < text.size() && (text[i] == ',' || text[i] == ' ' || text[i] == ';')) ++i; };
        auto number = [&](int& out) {
            const size_t start = i;
            while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) ++i;
            if (i == start) return false;
            out = std::atoi(text.substr(start, i - start).c_str());
            return true;
        };
        while (true) {
            skip();
            if (i >= text.size()) break;
            int a = 0;
            if (!number(a)) { ++i; continue; }   // ignore anything that is not a number
            int b = a;
            if (i < text.size() && text[i] == '-') { ++i; if (!number(b)) b = a; }
            const int step = a <= b ? 1 : -1;
            for (int f = a; ; f += step) {
                frames.push_back(f);
                if (f == b || frames.size() > 4096) break;
            }
        }
        return frames;
    }

    void ComponentSystems::Update(float dt) {
        flecs::world& world = m_scene.World();
        auto on = [](flecs::entity e, int id) { return ComponentToggle::IsEnabled(e, id); };

        // Collect first, then change: components are written while we look at them.
        std::vector<flecs::entity> all = m_scene.AllEntities();

        std::vector<flecs::entity> expired;
        for (flecs::entity e : all) {
            if (!e.is_alive()) continue;

            if (const Mover* m = e.try_get<Mover>(); m && on(e, ComponentToggle::Mover)) {
                if (const Transform* t = e.try_get<Transform>()) {
                    Transform next = *t;
                    next.position.x += m->velocity.x * dt;
                    next.position.y += m->velocity.y * dt;
                    if (m->spin != 0.0f) next.rotation = glm::angleAxis(glm::radians(m->spin * dt), Vec3(0.0f, 0.0f, 1.0f)) * next.rotation;
                    e.set<Transform>(next);
                }
            }

            if (const Follow* f = e.try_get<Follow>(); f && on(e, ComponentToggle::Follow) && !f->target.empty()) {
                flecs::entity target = m_scene.FindByName(f->target);
                const WorldTransform* tw = (target.id() != 0 && target != e) ? target.try_get<WorldTransform>() : nullptr;
                const Transform* t = e.try_get<Transform>();
                if (tw && t) {
                    const float goalX = tw->matrix[3][0] + f->offset.x;
                    const float goalY = tw->matrix[3][1] + f->offset.y;
                    const float k = f->speed <= 0.0f ? 1.0f : 1.0f - std::exp(-f->speed * dt);   // frame-rate independent catch-up
                    Transform next = *t;
                    next.position.x += (goalX - next.position.x) * k;
                    next.position.y += (goalY - next.position.y) * k;
                    e.set<Transform>(next);
                }
            }

            if (const SpriteAnimator* a = e.try_get<SpriteAnimator>(); a && a->playing && on(e, ComponentToggle::SpriteAnimator)) {
                const Sprite* sprite = e.try_get<Sprite>();
                std::string frameText = a->frames;
                float fps = a->fps;
                bool loop = a->loop;
                const bool useClip = !a->clip.empty() && FindClip(a->clips, a->clip, frameText, fps, loop);
                const std::vector<int> frames = ParseFrames(frameText);
                if (sprite && !frames.empty() && a->columns > 0 && a->rows > 0) {
                    SpriteAnimator next = *a;
                    if (useClip && next.lastClip != next.clip) { next.time = 0.0f; next.lastClip = next.clip; }
                    next.time += dt;
                    int index = static_cast<int>(std::floor(next.time * std::max(fps, 0.0f)));
                    const int count = static_cast<int>(frames.size());
                    if (loop) index %= count;
                    else if (index >= count) { index = count - 1; next.playing = false; }   // stops on the last frame
                    const int cell = std::max(frames[static_cast<size_t>(index)], 0);
                    const int col = cell % next.columns, row = (cell / next.columns) % next.rows;
                    const float inset = 0.0005f;   // keeps the neighbouring cell from bleeding in
                    Sprite drawn = *sprite;
                    drawn.uv = Vec4(static_cast<float>(col) / next.columns + inset, static_cast<float>(row) / next.rows + inset,
                                    static_cast<float>(col + 1) / next.columns - inset, static_cast<float>(row + 1) / next.rows - inset);
                    e.set<Sprite>(drawn);
                    e.set<SpriteAnimator>(next);
                }
            }

            if (const AudioSource* a = e.try_get<AudioSource>()) {
                AudioEngine& audio = AudioEngine::Get();
                const bool active = on(e, ComponentToggle::AudioSource) && !a->clip.empty();
                auto it = m_voices.find(e.id());
                float playing = 0.0f;
                if (it != m_voices.end() && !audio.VoiceOp(it->second, VoiceOpKind::IsPlaying, 0, 0, &playing)) playing = 0.0f;
                if (it != m_voices.end() && !active) { audio.VoiceOp(it->second, VoiceOpKind::Stop, 0, 0, nullptr); m_voices.erase(it); it = m_voices.end(); }
                else if (it == m_voices.end() && active && a->playOnStart) {
                    const uint32_t v = audio.Play(a->clip, a->volume, a->pitch, 0.0f, a->loop, a->bus == 1 ? AudioBus::Music : AudioBus::Effects);
                    m_voices[e.id()] = v;   // 0 (clip not found) is remembered too, so the lookup is not repeated every frame
                    it = m_voices.find(e.id());
                    if (v && a->spatial) audio.VoiceOp(v, VoiceOpKind::SetSpatial, a->minDistance, a->maxDistance, nullptr);
                }
                if (it != m_voices.end() && it->second && a->spatial) {
                    if (const WorldTransform* w = e.try_get<WorldTransform>())
                        audio.VoiceOp(it->second, VoiceOpKind::SetPosition, w->matrix[3][0], w->matrix[3][1], nullptr);
                }
            }

            if (const Lifetime* l = e.try_get<Lifetime>(); l && on(e, ComponentToggle::Lifetime)) {
                Lifetime next = *l;
                next.seconds -= dt;
                e.set<Lifetime>(next);
                if (next.seconds <= 0.0f) expired.push_back(e);
            }
        }
        for (flecs::entity e : expired)
            if (e.is_alive()) m_scene.DestroyEntity(e);

        // Objects that are gone take their sound with them.
        for (auto it = m_voices.begin(); it != m_voices.end();) {
            if (world.is_alive(it->first)) { ++it; continue; }
            if (it->second) AudioEngine::Get().VoiceOp(it->second, VoiceOpKind::Stop, 0, 0, nullptr);
            it = m_voices.erase(it);
        }
        (void)world;
    }

    void ComponentSystems::StopSounds() {
        for (auto& [id, voice] : m_voices)
            if (voice) AudioEngine::Get().VoiceOp(voice, VoiceOpKind::Stop, 0, 0, nullptr);
        m_voices.clear();
    }

    bool ComponentSystems::FindClip(const std::string& clips, const std::string& name, std::string& frames, float& fps, bool& loop) {
        size_t pos = 0;
        while (pos <= clips.size()) {
            size_t end = clips.find(',', pos);
            // A clip's frame list may itself contain commas ("0,2-4"), so a new clip starts only where a "name=" follows.
            while (end != std::string::npos) {
                const size_t next = clips.find_first_of(",=", end + 1);
                if (next != std::string::npos && clips[next] == '=') break;
                if (next == std::string::npos) { end = std::string::npos; break; }
                end = next;
            }
            std::string item = clips.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
            pos = end == std::string::npos ? clips.size() + 1 : end + 1;
            const size_t eq = item.find('=');
            if (eq == std::string::npos) continue;
            auto trim = [](std::string v) {
                const size_t a = v.find_first_not_of(" \t"), b = v.find_last_not_of(" \t");
                return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
            };
            if (trim(item.substr(0, eq)) != name) continue;
            std::string body = trim(item.substr(eq + 1));
            loop = true;
            if (!body.empty() && body.back() == '!') { loop = false; body.pop_back(); }
            const size_t at = body.find('@');
            if (at != std::string::npos) { fps = static_cast<float>(std::atof(body.substr(at + 1).c_str())); body = body.substr(0, at); }
            frames = trim(body);
            return true;
        }
        return false;
    }

} // namespace Sage
