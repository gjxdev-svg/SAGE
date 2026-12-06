#include "Scene/ComponentSystems.h"

#include "Scene/ComponentState.h"
#include "Scene/Components.h"
#include "Scene/Components2D.h"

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
                const std::vector<int> frames = ParseFrames(a->frames);
                if (sprite && !frames.empty() && a->columns > 0 && a->rows > 0) {
                    SpriteAnimator next = *a;
                    next.time += dt;
                    int index = static_cast<int>(std::floor(next.time * std::max(next.fps, 0.0f)));
                    const int count = static_cast<int>(frames.size());
                    if (next.loop) index %= count;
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

            if (const Lifetime* l = e.try_get<Lifetime>(); l && on(e, ComponentToggle::Lifetime)) {
                Lifetime next = *l;
                next.seconds -= dt;
                e.set<Lifetime>(next);
                if (next.seconds <= 0.0f) expired.push_back(e);
            }
        }
        for (flecs::entity e : expired)
            if (e.is_alive()) m_scene.DestroyEntity(e);
        (void)world;
    }

} // namespace Sage
