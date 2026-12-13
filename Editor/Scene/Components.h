#pragma once

#include "Core/Guid.h"
#include "Core/Math.h"

#include <string>

namespace Sage {

// Every scene entity has these four (Scene::CreateEntity adds them).

struct Name {
    std::string value;
};

// Stable identity. Scene files and asset references use this, never flecs' runtime entity ids.
struct Identity {
    Guid guid;
};

// Local transform, relative to the parent entity.
struct Transform {
    Vec3 position{ 0.0f, 0.0f, 0.0f };
    Quat rotation{ 1.0f, 0.0f, 0.0f, 0.0f };   // w, x, y, z (identity)
    Vec3 scale{ 1.0f, 1.0f, 1.0f };

    Mat4 ToMatrix() const {
        return glm::translate(Mat4(1.0f), position) * glm::mat4_cast(rotation) * glm::scale(Mat4(1.0f), scale);
    }
};

// Computed by Scene::UpdateTransforms() (parent world * local). Not saved.
struct WorldTransform {
    Mat4 matrix{ 1.0f };
};

} // namespace Sage