#pragma once

#include "Core/Guid.h"
#include "Core/Math.h"

#include <string>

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
    bool  isTrigger = false;     // no collision: overlaps raise OnTriggerEnter2D / OnTriggerStay2D / OnTriggerExit2D in scripts
};

// A circle shape for the physics body (the same RigidBody2D drives it). With a BoxCollider2D too, the body has both shapes.
struct CircleCollider2D {
    float radius = 0.5f;
    Vec2  offset{ 0.0f, 0.0f };  // from the body origin
    float density = 1.0f;
    float friction = 0.6f;
    float restitution = 0.0f;
    bool  isTrigger = false;     // see BoxCollider2D
};

// Plays frames of a sprite sheet on the object's Sprite. `frames` lists cells, counted left to right then top to bottom
// on a grid of columns x rows: "0,1,2,3" or "4-7" or "0,2-4,1".
struct SpriteAnimator {
    std::string frames = "0";
    int   columns = 8;
    int   rows = 4;
    float fps = 8.0f;
    bool  loop = true;
    bool  playing = true;
    float time = 0.0f;           // seconds since the animation started
    // Optional named clips, named animation states: "idle=0-3@8, run=4-9@12, jump=10@1!"  (name=frames@fps, a trailing ! plays once).
    // When `clip` names one of them it replaces frames/fps/loop. Scripts switch with entity.Play("run"); changing `clip` restarts it.
    std::string clips;
    std::string clip;
    std::string lastClip;        // bookkeeping: the clip that is currently playing
};

// Plays a sound for this object while the game runs. `clip` is a file name under Assets ("coin", "Audio/theme.wav").
// With spatial on, the sound gets quieter the further the object is from the camera: full volume inside minDistance,
// silent beyond maxDistance. bus: 1 = Music (streams), 2 = Effects.
struct AudioSource {
    std::string clip;
    float volume = 1.0f;
    float pitch = 1.0f;
    bool  loop = false;
    bool  playOnStart = true;
    bool  spatial = false;
    float minDistance = 2.0f;
    float maxDistance = 15.0f;
    int   bus = 2;
};

// Moves and spins an object by itself, without physics. Units per second and degrees per second.
struct Mover {
    Vec2  velocity{ 0.0f, 0.0f };
    float spin = 0.0f;
};

// Keeps the object at (the other object's position + offset). speed is how fast it catches up; 0 sticks to it at once.
// Works on the object's own position, so use it on objects with no parent.
struct Follow {
    std::string target;          // the name of the object to follow
    Vec2  offset{ 0.0f, 0.0f };
    float speed = 5.0f;
};

// Removes the object when the time runs out.
struct Lifetime {
    float seconds = 1.0f;
};

// Registers Sprite, RigidBody2D, BoxCollider2D and the gameplay components for scene files and the inspector.
void RegisterComponents2D();

} // namespace Sage