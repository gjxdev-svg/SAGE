#pragma once

#include "Scene/ComponentState.h"
#include "Renderer2D/Renderer2D.h"
#include "Renderer2D/TextureLibrary.h"
#include "Scene/Components2D.h"
#include "Scene/Scene.h"

#include <cmath>

// Draws every entity that has Sprite + WorldTransform. Position, rotation (about Z) and scale come from the
// world matrix, so sprites follow their parents automatically.
class SpriteSystem {
public:
    explicit SpriteSystem(Sage::Scene& scene)
        : m_query(scene.World().query<const Sage::Sprite, const Sage::WorldTransform>()) {}

    void Submit(Renderer2D& renderer, TextureLibrary& textures) {
        Sage::Guid lastGuid;
        TextureAsset* lastTexture = nullptr;

        m_query.each([&](flecs::entity e, const Sage::Sprite& sprite, const Sage::WorldTransform& wt) {
            if (!Sage::ComponentToggle::IsEnabled(e, Sage::ComponentToggle::Sprite)) return;   // switched off
            if (sprite.texture != lastGuid) { lastGuid = sprite.texture; lastTexture = textures.Resolve(sprite.texture); }

            const Sage::Mat4& m = wt.matrix;
            const float sx = std::sqrt(m[0][0] * m[0][0] + m[0][1] * m[0][1]);
            const float sy = std::sqrt(m[1][0] * m[1][0] + m[1][1] * m[1][1]);
            const float angle = std::atan2(m[0][1], m[0][0]);
            renderer.DrawSprite(lastTexture, Sage::Vec2(m[3][0], m[3][1]), Sage::Vec2(sprite.size.x * sx, sprite.size.y * sy),
                                angle, sprite.uv, sprite.color, sprite.layer, sprite.flipX);
        });
    }

private:
    flecs::query<const Sage::Sprite, const Sage::WorldTransform> m_query;
};