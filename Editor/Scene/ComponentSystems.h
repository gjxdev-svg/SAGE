#pragma once

// Put this file in Editor/Scene/ComponentSystems.h
//
// Runs the gameplay components every frame while the game plays: Mover, Follow, Lifetime and SpriteAnimator.
// (Sprite drawing and physics have their own systems.) Components that are switched off, or that sit on an inactive
// object, are skipped.

#include "Scene/Scene.h"

#include <string>
#include <vector>

namespace Sage {

    class ComponentSystems {
    public:
        explicit ComponentSystems(Scene& scene);

        void Update(float dt);

        // "0,2-4,1" -> 0 2 3 4 1. Exposed for tests.
        static std::vector<int> ParseFrames(const std::string& text);

    private:
        Scene& m_scene;
    };

} // namespace Sage
