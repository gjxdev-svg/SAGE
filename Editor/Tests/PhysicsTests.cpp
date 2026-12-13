#include "Tests/TestFramework.h"

#include "Physics2D/Physics2D.h"
#include "Scene/ComponentState.h"
#include "Scene/Reflection.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"

#include <cmath>

using namespace Sage;

namespace {

bool Near(float a, float b, float eps = 0.05f) { return std::fabs(a - b) < eps; }

flecs::entity MakeBox(Scene& scene, const char* name, Vec2 position, Vec2 size, int bodyType) {
    flecs::entity e = scene.CreateEntity(name);
    e.set<Transform>(Transform{ Vec3(position.x, position.y, 0.0f), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });
    e.set<RigidBody2D>(RigidBody2D{ bodyType, 1.0f, false, 0.0f });
    e.set<BoxCollider2D>(BoxCollider2D{ size, Vec2(0, 0), 1.0f, 0.6f, 0.0f });
    return e;
}

} // namespace

TEST(Physics_BoxFallsAndRestsOnGround) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, -10.0f));

    MakeBox(scene, "Ground", Vec2(0, 0), Vec2(20, 1), 0);        // top surface at y = 0.5
    flecs::entity box = MakeBox(scene, "Box", Vec2(0, 5), Vec2(1, 1), 2);
    scene.UpdateTransforms();

    for (int i = 0; i < 180; ++i) {                              // 3 seconds at 60 Hz
        physics.Update(1.0f / 60.0f);
        scene.UpdateTransforms();
    }

    const Transform* t = box.try_get<Transform>();
    CHECK(t && Near(t->position.y, 1.0f));                       // 0.5 (ground top) + 0.5 (half height)
    CHECK(physics.IsGrounded(box));
    CHECK(Near(physics.GetVelocity(box).y, 0.0f, 0.1f));
    CHECK(physics.Stats().bodies == 2);
}

TEST(Physics_StaticBodiesDoNotMove) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, -10.0f));
    flecs::entity ground = MakeBox(scene, "Ground", Vec2(2, 3), Vec2(4, 1), 0);
    scene.UpdateTransforms();
    for (int i = 0; i < 60; ++i) physics.Update(1.0f / 60.0f);
    const Transform* t = ground.try_get<Transform>();
    CHECK(t && Near(t->position.x, 2.0f, 1e-4f) && Near(t->position.y, 3.0f, 1e-4f));
}

TEST(Physics_VelocityAndTeleport) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, 0.0f));                  // no gravity
    flecs::entity box = MakeBox(scene, "Box", Vec2(0, 0), Vec2(1, 1), 2);
    scene.UpdateTransforms();
    physics.Update(1.0f / 60.0f);                                // creates the body

    physics.SetVelocity(box, Vec2(6.0f, 0.0f));
    for (int i = 0; i < 60; ++i) physics.Update(1.0f / 60.0f);   // one second
    CHECK(Near(box.try_get<Transform>()->position.x, 6.0f, 0.2f));

    physics.Teleport(box, Vec2(-3.0f, 2.0f));
    CHECK(Near(box.try_get<Transform>()->position.x, -3.0f, 1e-4f));
    CHECK(Near(physics.GetVelocity(box).x, 0.0f, 1e-4f));
}

TEST(Physics_StaticTileBoxesCollide) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, -10.0f));
    physics.CreateStaticBoxes({ Rect2D{ Vec2(0.0f, -0.5f), Vec2(10.0f, 0.5f) } });   // floor, top at y = 0
    flecs::entity box = MakeBox(scene, "Box", Vec2(0, 3), Vec2(1, 1), 2);
    scene.UpdateTransforms();
    for (int i = 0; i < 180; ++i) { physics.Update(1.0f / 60.0f); scene.UpdateTransforms(); }
    CHECK(Near(box.try_get<Transform>()->position.y, 0.5f));
    CHECK(physics.IsGrounded(box));
}

TEST(Physics_ContactEventsAndCleanup) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, -10.0f));
    MakeBox(scene, "Ground", Vec2(0, 0), Vec2(20, 1), 0);
    flecs::entity box = MakeBox(scene, "Box", Vec2(0, 1.2f), Vec2(1, 1), 2);
    scene.UpdateTransforms();

    bool sawContact = false;
    for (int i = 0; i < 60 && !sawContact; ++i) {
        physics.Update(1.0f / 60.0f);
        for (const ContactEvent2D& ev : physics.ContactEvents())
            sawContact |= (ev.a.id() == box.id() || ev.b.id() == box.id());
    }
    CHECK(sawContact);

    // destroying an entity removes its body on the next update
    scene.DestroyEntity(box);
    physics.Update(1.0f / 60.0f);
    CHECK(physics.BodyCount() == 1);

    physics.ClearBodies();
    CHECK(physics.BodyCount() == 0);
}

TEST(Components2D_SurviveSaveAndLoad) {
    Scene a;
    flecs::entity e = a.CreateEntity("Hero");
    const Guid texture = Guid::Generate();
    e.set<Sprite>(Sprite{ texture, Vec2(2, 3), Vec4(0.25f, 0.5f, 0.75f, 1.0f), Vec4(1, 0.5f, 0.25f, 1), 7, true });
    e.set<RigidBody2D>(RigidBody2D{ 1, 0.5f, true, 0.25f });
    e.set<BoxCollider2D>(BoxCollider2D{ Vec2(0.5f, 0.75f), Vec2(0.1f, -0.2f), 2.0f, 0.1f, 0.4f });

    Scene b;
    CHECK(SceneSerializer::FromJson(b, SceneSerializer::ToJson(a)));
    flecs::entity h = b.FindByName("Hero");

    const Sprite* s = h.try_get<Sprite>();
    CHECK(s && s->texture == texture && s->layer == 7 && s->flipX);
    CHECK(s && Near(s->size.y, 3.0f, 1e-5f) && Near(s->uv.z, 0.75f, 1e-5f));
    const RigidBody2D* rb = h.try_get<RigidBody2D>();
    CHECK(rb && rb->type == 1 && rb->fixedRotation && Near(rb->gravityScale, 0.5f, 1e-5f));
    const BoxCollider2D* bc = h.try_get<BoxCollider2D>();
    CHECK(bc && Near(bc->offset.y, -0.2f, 1e-5f) && Near(bc->restitution, 0.4f, 1e-5f));
    CHECK(SceneSerializer::ToJson(a) == SceneSerializer::ToJson(b));
}
TEST(Physics_CircleCollider_RollsOnGroundAndRebuildsWhenSwitched) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, -10.0f));

    MakeBox(scene, "Ground", Vec2(0, 0), Vec2(20, 1), 0);        // top surface at y = 0.5
    flecs::entity ball = scene.CreateEntity("Ball");
    ball.set<Transform>(Transform{ Vec3(0, 5, 0), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });
    ball.set<RigidBody2D>(RigidBody2D{ 2, 1.0f, false, 0.0f });
    ball.set<CircleCollider2D>(CircleCollider2D{ 0.5f, Vec2(0, 0), 1.0f, 0.6f, 0.0f });   // a circle only, no box
    scene.UpdateTransforms();

    for (int i = 0; i < 180; ++i) { physics.Update(1.0f / 60.0f); scene.UpdateTransforms(); }
    const Transform* t = ball.try_get<Transform>();
    CHECK(t && Near(t->position.y, 1.0f));                       // 0.5 (ground top) + 0.5 (radius)

    ComponentToggle::SetEnabled(ball, ComponentToggle::CircleCollider2D, false);   // no collider left: the body goes away
    physics.Update(1.0f / 60.0f);
    CHECK(!physics.HasBody(ball));
    ComponentToggle::SetEnabled(ball, ComponentToggle::CircleCollider2D, true);    // and comes back
    physics.Update(1.0f / 60.0f);
    CHECK(physics.HasBody(ball));
}

TEST(Physics_RayCastHitsGroundAndSkipsIgnored) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, 0.0f));
    flecs::entity ground = MakeBox(scene, "Ground", Vec2(0, 0), Vec2(20, 1), 0);   // top at y = 0.5
    flecs::entity box = MakeBox(scene, "Box", Vec2(0, 3), Vec2(1, 1), 2);
    scene.UpdateTransforms();
    physics.Update(1.0f / 60.0f);

    Physics2D::RayHit hit = physics.RayCast(Vec2(5, 10), Vec2(0, -1), 20.0f, flecs::entity{});
    CHECK(hit.hit);
    CHECK(Near(hit.point.y, 0.5f));
    CHECK(Near(hit.normal.y, 1.0f));
    CHECK(hit.entity == ground);

    hit = physics.RayCast(Vec2(0, 10), Vec2(0, -1), 20.0f, flecs::entity{});       // the box is in the way
    CHECK(hit.hit && hit.entity == box);
    hit = physics.RayCast(Vec2(0, 10), Vec2(0, -1), 20.0f, box);                   // ignore it: ground again
    CHECK(hit.hit && hit.entity == ground);
    hit = physics.RayCast(Vec2(0, 10), Vec2(0, -1), 2.0f, flecs::entity{});        // too short
    CHECK(!hit.hit);
}

TEST(Physics_OverlapAndForces) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, 0.0f));
    flecs::entity a = MakeBox(scene, "A", Vec2(0, 0), Vec2(1, 1), 2);
    flecs::entity b = MakeBox(scene, "B", Vec2(10, 0), Vec2(1, 1), 2);
    scene.UpdateTransforms();
    physics.Update(1.0f / 60.0f);

    std::vector<flecs::entity> found;
    physics.OverlapCircle(Vec2(0, 0), 1.0f, found);
    CHECK(found.size() == 1 && found[0] == a);
    found.clear();
    physics.OverlapBox(Vec2(10, 0), Vec2(2, 2), 0.0f, found);
    CHECK(found.size() == 1 && found[0] == b);
    found.clear();
    physics.OverlapCircle(Vec2(50, 50), 1.0f, found);
    CHECK(found.empty());

    float mass = 0.0f, w = 0.0f;
    CHECK(physics.GetMass(a, mass) && mass > 0.0f);
    CHECK(physics.ApplyForce(a, Vec2(5.0f, 0.0f), true));                         // impulse: speed = impulse / mass
    CHECK(Near(physics.GetVelocity(a).x, 5.0f / mass, 0.01f));
    CHECK(physics.SetAngularVelocity(a, 2.0f));
    CHECK(physics.GetAngularVelocity(a, w) && Near(w, 2.0f, 0.01f));
}

TEST(Physics_TriggerEnterExitAndCollisionExit) {
    Scene scene;
    Physics2D physics(scene, Vec2(0.0f, -10.0f));

    flecs::entity zone = MakeBox(scene, "Zone", Vec2(0, 0), Vec2(4, 2), 0);     // a static trigger at y = -1 .. 1
    BoxCollider2D zoneBox = *zone.try_get<BoxCollider2D>();
    zoneBox.isTrigger = true;
    zone.set<BoxCollider2D>(zoneBox);
    flecs::entity ball = MakeBox(scene, "Ball", Vec2(0, 4), Vec2(0.5f, 0.5f), 2);   // falls through the zone (no ground)
    scene.UpdateTransforms();

    int enters = 0, exits = 0;
    for (int i = 0; i < 240; ++i) {
        physics.Update(1.0f / 60.0f);
        scene.UpdateTransforms();
        for (const ContactEvent2D& ev : physics.TriggerBeginEvents()) if (ev.a == zone && ev.b == ball) ++enters;
        for (const ContactEvent2D& ev : physics.TriggerEndEvents())   if (ev.a == zone && ev.b == ball) ++exits;
    }
    CHECK(enters == 1);
    CHECK(exits == 1);
    CHECK(physics.ContactEvents().empty());   // a trigger never collides

    // A ball that lands on the ground and is then lifted away: collision begin, then end.
    Scene scene2;
    Physics2D physics2(scene2, Vec2(0.0f, -10.0f));
    MakeBox(scene2, "Ground", Vec2(0, 0), Vec2(20, 1), 0);
    flecs::entity b2 = MakeBox(scene2, "Ball", Vec2(0, 1.2f), Vec2(1, 1), 2);
    scene2.UpdateTransforms();
    int began = 0, ended = 0;
    for (int i = 0; i < 120; ++i) {
        physics2.Update(1.0f / 60.0f);
        scene2.UpdateTransforms();
        began += static_cast<int>(physics2.ContactEvents().size());
    }
    physics2.SetVelocity(b2, Vec2(0.0f, 20.0f));
    for (int i = 0; i < 30; ++i) {
        physics2.Update(1.0f / 60.0f);
        scene2.UpdateTransforms();
        ended += static_cast<int>(physics2.ContactEndEvents().size());
    }
    CHECK(began >= 1);
    CHECK(ended >= 1);
}
