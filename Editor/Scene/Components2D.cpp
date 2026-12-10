#include "Scene/ComponentState.h"
#include "Scene/Components2D.h"
#include "Scene/Reflection.h"
#include "Scene/ScriptComponent.h"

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
            SAGE_FIELD(BoxCollider2D, isTrigger),
            });

        registry.Register<CircleCollider2D>("CircleCollider2D", {
            SAGE_FIELD(CircleCollider2D, radius),
            SAGE_FIELD(CircleCollider2D, offset),
            SAGE_FIELD(CircleCollider2D, density),
            SAGE_FIELD(CircleCollider2D, friction),
            SAGE_FIELD(CircleCollider2D, restitution),
            SAGE_FIELD(CircleCollider2D, isTrigger),
            });

        registry.Register<SpriteAnimator>("SpriteAnimator", {
            SAGE_FIELD(SpriteAnimator, frames),
            SAGE_FIELD(SpriteAnimator, columns),
            SAGE_FIELD(SpriteAnimator, rows),
            SAGE_FIELD(SpriteAnimator, fps),
            SAGE_FIELD(SpriteAnimator, loop),
            SAGE_FIELD(SpriteAnimator, playing),
            SAGE_FIELD(SpriteAnimator, time),
            SAGE_FIELD(SpriteAnimator, clips),
            SAGE_FIELD(SpriteAnimator, clip),
            });

        registry.Register<AudioSource>("AudioSource", {
            SAGE_FIELD(AudioSource, clip),
            SAGE_FIELD(AudioSource, volume),
            SAGE_FIELD(AudioSource, pitch),
            SAGE_FIELD(AudioSource, loop),
            SAGE_FIELD(AudioSource, playOnStart),
            SAGE_FIELD(AudioSource, spatial),
            SAGE_FIELD(AudioSource, minDistance),
            SAGE_FIELD(AudioSource, maxDistance),
            SAGE_FIELD(AudioSource, bus),
            });

        registry.Register<Mover>("Mover", {
            SAGE_FIELD(Mover, velocity),
            SAGE_FIELD(Mover, spin),
            });

        registry.Register<Follow>("Follow", {
            SAGE_FIELD(Follow, target),
            SAGE_FIELD(Follow, offset),
            SAGE_FIELD(Follow, speed),
            });

        registry.Register<Lifetime>("Lifetime", {
            SAGE_FIELD(Lifetime, seconds),
            });

        // Which components are switched off (the Inspector checkbox, SetEnabled in scripts). Kept in the scene file.
        registry.Register<ComponentState>("ComponentState", {
            SAGE_FIELD(ComponentState, disabled),
            });

        // Registered so the scene serializer (play / stop snapshots, undo) keeps C# scripts, and so the Inspector can add one.
        registry.Register<Script>("Script", {
            SAGE_FIELD(Script, className),
            SAGE_FIELD(Script, fields),
            });
    }

} // namespace Sage