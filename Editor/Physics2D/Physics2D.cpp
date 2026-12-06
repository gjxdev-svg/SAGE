#include "Physics2D/Physics2D.h"
#include "Core/Log.h"
#include "Profiler.h"
#include "Scene/ComponentState.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace Sage {

namespace {

void* EncodeEntity(flecs::entity e) { return reinterpret_cast<void*>(static_cast<uintptr_t>(e.id())); }
uint64_t DecodeEntity(void* userData) { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(userData)); }

    // What a body is built from: bit 0 RigidBody2D on, bit 1 box on, bit 2 circle on. A body exists while bit 0 and a
    // collider bit are set; when the value changes the body is rebuilt.
    int ShapeSignature(flecs::entity e) {
        int sig = 0;
        if (e.try_get<RigidBody2D>() && ComponentToggle::IsEnabled(e, ComponentToggle::RigidBody2D)) sig |= 1;
        if (e.try_get<BoxCollider2D>() && ComponentToggle::IsEnabled(e, ComponentToggle::BoxCollider2D)) sig |= 2;
        if (e.try_get<CircleCollider2D>() && ComponentToggle::IsEnabled(e, ComponentToggle::CircleCollider2D)) sig |= 4;
        return sig;
    }

    bool PhysicsEnabled(flecs::entity e) {
        const int sig = ShapeSignature(e);
        return (sig & 1) && (sig & 6);
    }

} // namespace

Physics2D::Physics2D(Scene& scene, Vec2 gravity)
    : m_scene(scene),
      m_query(scene.World().query<const RigidBody2D, const WorldTransform>()) {
    b2WorldDef def = b2DefaultWorldDef();
    def.gravity = b2Vec2{ gravity.x, gravity.y };
    m_world = b2CreateWorld(&def);
}

Physics2D::~Physics2D() {
    if (b2World_IsValid(m_world)) b2DestroyWorld(m_world);
}

void Physics2D::SetGravity(Vec2 gravity) {
    b2World_SetGravity(m_world, b2Vec2{ gravity.x, gravity.y });
}

flecs::entity Physics2D::Wrap(uint64_t id) const {
    if (id == 0) return flecs::entity{};
    return flecs::entity(m_scene.World().c_ptr(), id);
}

flecs::entity Physics2D::EntityOfShape(b2ShapeId shape) const {
    if (!b2Shape_IsValid(shape)) return flecs::entity{};
    const uint64_t id = DecodeEntity(b2Body_GetUserData(b2Shape_GetBody(shape)));
    flecs::entity e = Wrap(id);
    return (id != 0 && e.is_alive()) ? e : flecs::entity{};
}

void Physics2D::CreateBodyFor(flecs::entity entity) {
    const RigidBody2D* rb = entity.try_get<RigidBody2D>();
    const BoxCollider2D* box = entity.try_get<BoxCollider2D>();
    const CircleCollider2D* circle = entity.try_get<CircleCollider2D>();
    const WorldTransform* wt = entity.try_get<WorldTransform>();
    if (!rb || !wt) return;
    if (!PhysicsEnabled(entity)) return;   // body or colliders switched off
    const int sig = ShapeSignature(entity);

    const Mat4& m = wt->matrix;
    const float angle = std::atan2(m[0][1], m[0][0]);

    b2BodyDef bodyDef = b2DefaultBodyDef();
    bodyDef.type = rb->type == 0 ? b2_staticBody : (rb->type == 1 ? b2_kinematicBody : b2_dynamicBody);
    bodyDef.position = b2Vec2{ m[3][0], m[3][1] };
    bodyDef.rotation = b2MakeRot(angle);
    bodyDef.fixedRotation = rb->fixedRotation;
    bodyDef.gravityScale = rb->gravityScale;
    bodyDef.linearDamping = rb->linearDamping;
    bodyDef.userData = EncodeEntity(entity);
    const b2BodyId body = b2CreateBody(m_world, &bodyDef);

    auto makeShapeDef = [](float density, float friction, float restitution) {
        b2ShapeDef shapeDef = b2DefaultShapeDef();
        shapeDef.density = density;
        shapeDef.material.friction = friction;
        shapeDef.material.restitution = restitution;
        shapeDef.enableContactEvents = true;
        return shapeDef;
    };

    if (box && (sig & 2)) {
        const b2ShapeDef shapeDef = makeShapeDef(box->density, box->friction, box->restitution);
        const b2Polygon poly = b2MakeOffsetBox(box->size.x * 0.5f, box->size.y * 0.5f,
                                               b2Vec2{ box->offset.x, box->offset.y }, b2MakeRot(0.0f));
        b2CreatePolygonShape(body, &shapeDef, &poly);
    }
    if (circle && (sig & 4)) {
        const b2ShapeDef shapeDef = makeShapeDef(circle->density, circle->friction, circle->restitution);
        const b2Circle disc{ b2Vec2{ circle->offset.x, circle->offset.y }, std::max(circle->radius, 0.001f) };
        b2CreateCircleShape(body, &shapeDef, &disc);
    }

    m_shapeSig[entity.id()] = sig;
    m_bodies[entity.id()] = body;
}

void Physics2D::CreateMissingBodies() {
    std::vector<flecs::entity> pending;
    m_query.each([&](flecs::entity e, const RigidBody2D&, const WorldTransform&) {
        if (!m_bodies.count(e.id()) && PhysicsEnabled(e)) pending.push_back(e);
    });
    for (flecs::entity e : pending) CreateBodyFor(e);
}

void Physics2D::PurgeDeadBodies() {
    for (auto it = m_bodies.begin(); it != m_bodies.end();) {
        const flecs::entity owner = Wrap(it->first);
        const auto sig = m_shapeSig.find(it->first);
        const bool alive = owner.is_alive();
        const bool changed = alive && sig != m_shapeSig.end() && sig->second != ShapeSignature(owner);   // a collider was added, removed or switched
        if (!alive || !PhysicsEnabled(owner) || changed) {   // gone, switched off, or built from other colliders
            if (b2Body_IsValid(it->second)) b2DestroyBody(it->second);
            m_shapeSig.erase(it->first);
            it = m_bodies.erase(it);
        } else {
            ++it;
        }
    }
}

void Physics2D::SyncTransforms() {
    for (const auto& [id, body] : m_bodies) {
        flecs::entity e = Wrap(id);
        if (!e.is_alive()) continue;
        const RigidBody2D* rb = e.try_get<RigidBody2D>();
        if (!rb || rb->type == 0 || !b2Body_IsAwake(body)) continue;

        const b2Vec2 p = b2Body_GetPosition(body);
        const float angle = b2Rot_GetAngle(b2Body_GetRotation(body));
        const Transform* current = e.try_get<Transform>();
        Transform next = current ? *current : Transform{};
        next.position.x = p.x;
        next.position.y = p.y;
        next.rotation = glm::angleAxis(angle, Vec3(0.0f, 0.0f, 1.0f));
        e.set<Transform>(next);
    }
}

void Physics2D::CollectContacts() {
    m_contacts.clear();
    const b2ContactEvents events = b2World_GetContactEvents(m_world);
    for (int i = 0; i < events.beginCount; ++i) {
        const b2ContactBeginTouchEvent& ev = events.beginEvents[i];
        m_contacts.push_back({ EntityOfShape(ev.shapeIdA), EntityOfShape(ev.shapeIdB) });
    }
}

void Physics2D::Update(float dt, int subSteps) {
    SAGE_ZONE();
    PurgeDeadBodies();
    CreateMissingBodies();

    const auto t0 = std::chrono::steady_clock::now();
    {
        SAGE_ZONE_N("b2World_Step");
        b2World_Step(m_world, dt, subSteps);
    }
    m_stats.stepMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();

    SyncTransforms();
    CollectContacts();

    const b2Counters counters = b2World_GetCounters(m_world);
    m_stats.bodies = counters.bodyCount;
    m_stats.shapes = counters.shapeCount;
    m_stats.contacts = counters.contactCount;
    m_stats.islands = counters.islandCount;
}

void Physics2D::ClearBodies() {
    for (const auto& [id, body] : m_bodies)
        if (b2Body_IsValid(body)) b2DestroyBody(body);
    m_bodies.clear();
    m_shapeSig.clear();
    for (const b2BodyId body : m_staticBodies)
        if (b2Body_IsValid(body)) b2DestroyBody(body);
    m_staticBodies.clear();
    m_contacts.clear();
}

void Physics2D::CreateStaticBoxes(const std::vector<Rect2D>& boxes) {
    if (boxes.empty()) return;
    b2BodyDef bodyDef = b2DefaultBodyDef();
    bodyDef.type = b2_staticBody;
    const b2BodyId body = b2CreateBody(m_world, &bodyDef);

    b2ShapeDef shapeDef = b2DefaultShapeDef();
    shapeDef.enableContactEvents = true;
    for (const Rect2D& r : boxes) {
        const b2Polygon box = b2MakeOffsetBox(r.halfSize.x, r.halfSize.y, b2Vec2{ r.center.x, r.center.y }, b2MakeRot(0.0f));
        b2CreatePolygonShape(body, &shapeDef, &box);
    }
    m_staticBodies.push_back(body);
}

bool Physics2D::HasBody(flecs::entity entity) const {
    return m_bodies.count(entity.id()) != 0;
}

Vec2 Physics2D::GetVelocity(flecs::entity entity) const {
    const auto it = m_bodies.find(entity.id());
    if (it == m_bodies.end()) return Vec2(0.0f, 0.0f);
    const b2Vec2 v = b2Body_GetLinearVelocity(it->second);
    return Vec2(v.x, v.y);
}

void Physics2D::SetVelocity(flecs::entity entity, Vec2 velocity) {
    const auto it = m_bodies.find(entity.id());
    if (it != m_bodies.end()) b2Body_SetLinearVelocity(it->second, b2Vec2{ velocity.x, velocity.y });
}

void Physics2D::Teleport(flecs::entity entity, Vec2 position) {
    const auto it = m_bodies.find(entity.id());
    if (it == m_bodies.end()) return;
    b2Body_SetTransform(it->second, b2Vec2{ position.x, position.y }, b2Body_GetRotation(it->second));
    b2Body_SetLinearVelocity(it->second, b2Vec2{ 0.0f, 0.0f });

    const Transform* current = entity.try_get<Transform>();
    Transform next = current ? *current : Transform{};
    next.position.x = position.x;
    next.position.y = position.y;
    entity.set<Transform>(next);
}

bool Physics2D::IsGrounded(flecs::entity entity) const {
    const auto it = m_bodies.find(entity.id());
    if (it == m_bodies.end()) return false;
    const b2BodyId body = it->second;

    const int capacity = b2Body_GetContactCapacity(body);
    if (capacity <= 0) return false;
    std::vector<b2ContactData> contacts(static_cast<size_t>(capacity));
    const int count = b2Body_GetContactData(body, contacts.data(), capacity);

    for (int i = 0; i < count; ++i) {
        const b2ContactData& c = contacts[static_cast<size_t>(i)];
        if (c.manifold.pointCount == 0) continue;
        // The manifold normal points from shape A to shape B. Ground is below us: normal.y < 0 if we are A, > 0 if we are B.
        const bool weAreA = B2_ID_EQUALS(b2Shape_GetBody(c.shapeIdA), body);
        const float upward = weAreA ? -c.manifold.normal.y : c.manifold.normal.y;
        if (upward > 0.7f) return true;
    }
    return false;
}

} // namespace Sage
