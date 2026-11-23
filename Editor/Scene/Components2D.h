#pragma once

#include "Core/Guid.h"
#include "Core/Math.h"

namespace Sage {

// A textured quad. 'texture' is the GUID of a texture asset (or a texture registered at runtime);
// the entity's WorldTransform positions, rotates and scales it.
struct Sprite {
    Guid texture;
    Vec2 size{ 1.0f, 1.0f };            // world units, multiplied by the transform's scale
    Vec4 uv{ 0.0f, 0.0f, 1.0f, 1.0f };  // u0 v0 u1 v1 (v0 = top row of the texture)
    Vec4 color{ 1.0f, 1.0f, 1.0f, 1.0f };   // tint, straight alpha
    int  layer = 0;                     // higher draws on top
    bool flipX = false;
};

// 0 = static, 1 = kinematic, 2 = dynamic.
// Physics entities should have no parent: the body is driven in world space and written back to Transform.
struct RigidBody2D {
    int   type = 2;
    float gravityScale = 1.0f;
    bool  fixedRotation = false;
    float linearDamping = 0.0f;
};

struct BoxCollider2D {
    Vec2  size{ 1.0f, 1.0f };    // full width / height in world units (transform scale is not applied)
    Vec2  offset{ 0.0f, 0.0f };  // from the body origin
    float density = 1.0f;
    float friction = 0.6f;
    float restitution = 0.0f;
};

// Registers Sprite, RigidBody2D and BoxCollider2D for scene files and the inspector.
void RegisterComponents2D();

} // namespace Sage