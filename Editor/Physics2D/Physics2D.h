#pragma once

#include "Core/Math.h"
#include "Scene/Components.h"
#include "Scene/Components2D.h"
#include "Scene/Scene.h"
#include "Scene/Tilemap.h"

#include <box2d/box2d.h>

#include <unordered_map>
#include <vector>

namespace Sage {

struct PhysicsStats {
    float stepMs = 0.0f;   // time spent inside b2World_Step last update
    int   bodies = 0;
    int   shapes = 0;
    int   contacts = 0;
    int   islands = 0;
};

// Two entities that started touching during the last step. An id of 0 means "static level geometry".
struct ContactEvent2D {
    flecs::entity a;
    flecs::entity b;
};

// ============================================================================
//  Physics2D: a Box2D v3 world driven by the ECS.
//    * Entities with RigidBody2D + BoxCollider2D + WorldTransform get a body the first time Update() sees them.
//    * Update() steps the world once (call it from the fixed update, passing the fixed dt), then writes dynamic and
//      kinematic body positions back into Transform.
//    * Bodies of destroyed entities are removed automatically.
//    * Tile maps become static geometry through CreateStaticBoxes(MergeSolidTiles(...)).
//  Units: meters, radians, gravity along -Y. Main thread only.
// ============================================================================
class Physics2D {
public:
    explicit Physics2D(Scene& scene, Vec2 gravity = Vec2(0.0f, -9.81f));
    ~Physics2D();

    Physics2D(const Physics2D&) = delete;
    Physics2D& operator=(const Physics2D&) = delete;

    void SetGravity(Vec2 gravity);
    void Update(float dt, int subSteps = 4);
    void ClearBodies();   // destroys every body (entities stay alive); call before rebuilding a level

    void CreateStaticBoxes(const std::vector<Rect2D>& boxes);

    bool  HasBody(flecs::entity entity) const;
    Vec2  GetVelocity(flecs::entity entity) const;
    void  SetVelocity(flecs::entity entity, Vec2 velocity);
    void  Teleport(flecs::entity entity, Vec2 position);   // also zeroes the velocity
    bool  IsGrounded(flecs::entity entity) const;           // touching something that pushes up on it

    // ---- forces and impulses, ray casts and overlap queries -------------------------------------------------------
    bool  ApplyForce(flecs::entity entity, Vec2 force, bool impulse);   // force: units per second squared; impulse: instant. False if no body
    bool  GetAngularVelocity(flecs::entity entity, float& radiansPerSecond) const;
    bool  SetAngularVelocity(flecs::entity entity, float radiansPerSecond);
    bool  GetMass(flecs::entity entity, float& mass) const;

    struct RayHit {
        bool          hit = false;
        Vec2          point{ 0.0f, 0.0f };
        Vec2          normal{ 0.0f, 0.0f };
        float         fraction = 0.0f;   // 0 .. 1 along the ray
        flecs::entity entity;            // id 0 when the ray hit the level's own walls and floors
    };
    // Closest thing the ray hits. 'ignore' (may be an invalid entity) is skipped: use it so a body does not hit itself.
    RayHit RayCast(Vec2 origin, Vec2 direction, float maxDistance, flecs::entity ignore = flecs::entity{}) const;

    // Everything touching a circle / (rotated) box. An invalid entity (id 0) in the result stands for level geometry.
    void OverlapCircle(Vec2 center, float radius, std::vector<flecs::entity>& out) const;
    void OverlapBox(Vec2 center, Vec2 size, float angleRadians, std::vector<flecs::entity>& out) const;

    const std::vector<ContactEvent2D>& ContactEvents() const { return m_contacts; }               // began touching (collision)
    const std::vector<ContactEvent2D>& ContactEndEvents() const { return m_contactEnds; }         // stopped touching
    const std::vector<ContactEvent2D>& TriggerBeginEvents() const { return m_triggerBegins; }     // a = the trigger, b = what entered it
    const std::vector<ContactEvent2D>& TriggerEndEvents() const { return m_triggerEnds; }
    const PhysicsStats& Stats() const { return m_stats; }
    int BodyCount() const { return static_cast<int>(m_bodies.size()); }

private:
    flecs::entity Wrap(uint64_t id) const;
    flecs::entity EntityOfShape(b2ShapeId shape) const;
    void CreateBodyFor(flecs::entity entity);
    void CreateMissingBodies();
    void PurgeDeadBodies();
    void SyncTransforms();
    void CollectContacts();

    Scene& m_scene;
    b2WorldId m_world{};
    flecs::query<const RigidBody2D, const WorldTransform> m_query;   // a body needs a RigidBody2D and at least one collider
    std::unordered_map<uint64_t, b2BodyId> m_bodies;   // flecs entity id -> body
    std::unordered_map<uint64_t, int>      m_shapeSig; // which colliders / switches the body was built from; a change rebuilds it
    std::vector<b2BodyId> m_staticBodies;              // tile colliders
    std::vector<ContactEvent2D> m_contacts, m_contactEnds, m_triggerBegins, m_triggerEnds;
    PhysicsStats m_stats;
};

} // namespace Sage