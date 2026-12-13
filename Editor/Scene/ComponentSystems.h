#pragma once

// Put this file in Editor/Scene/ComponentSystems.h
//
// Runs the gameplay components every frame while the game plays: Mover, Follow, Lifetime and SpriteAnimator.
// (Sprite drawing and physics have their own systems.) Components that are switched off, or that sit on an inactive
// object, are skipped.

#include "Scene/Scene.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

    class ComponentSystems {
    public:
        explicit ComponentSystems(Scene& scene);

        void Update(float dt);
        void StopSounds();   // the run ended: forget every voice started by an AudioSource

        // "0,2-4,1" -> 0 2 3 4 1. Exposed for tests.
        static std::vector<int> ParseFrames(const std::string& text);
        // Finds `name` in a clips string; false when it is not there.
        static bool FindClip(const std::string& clips, const std::string& name, std::string& frames, float& fps, bool& loop);

    private:
        Scene& m_scene;
        std::unordered_map<uint64_t, uint32_t> m_voices;   // object -> the sound its AudioSource is playing
    };

} // namespace Sage
