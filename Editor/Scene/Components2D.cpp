#include "Scene/Components2D.h"
#include "Scene/Reflection.h"

namespace Sage {

void RegisterComponents2D() {
    ComponentRegistry& registry = ComponentRegistry::Get();

    registry.Register<Sprite>("Sprite", {
        SAGE_FIELD(Sprite, texture),
        SAGE_FIELD(Sprite, size),
        SAGE_FIELD(Sprite, uv),
        SAGE_FIELD(Sprite, color),
        SAGE_FIELD(Sprite, layer),
        SAGE_FIELD(Sprite, flipX),
    });

    registry.Register<RigidBody2D>("RigidBody2D", {
        SAGE_FIELD(RigidBody2D, type),
        SAGE_FIELD(RigidBody2D, gravityScale),
        SAGE_FIELD(RigidBody2D, fixedRotation),
        SAGE_FIELD(RigidBody2D, linearDamping),
    });

    registry.Register<BoxCollider2D>("BoxCollider2D", {
        SAGE_FIELD(BoxCollider2D, size),
        SAGE_FIELD(BoxCollider2D, offset),
        SAGE_FIELD(BoxCollider2D, density),
        SAGE_FIELD(BoxCollider2D, friction),
        SAGE_FIELD(BoxCollider2D, restitution),
    });
}

} // namespace Sage