#pragma once

// Put this file in Editor/Scene/ComponentState.h
//
// The on / off switch of a component (the checkbox in the Inspector, SetEnabled in scripts).
// One small component per object holds a bit for every component that can be switched. A component with its bit set is
// "off": it stays on the object (and in the scene file) but the engine ignores it.

#include <flecs.h>

#include <string_view>

namespace Sage {

    struct ComponentState {
        int disabled = 0;   // bit n set = switchable component n is off
    };

    namespace ComponentToggle {

        // The switchable components. The numbers are shared with the C# side (ScriptRuntime / Native), do not reorder.
        // Object is the object itself (the checkbox next to its name): an inactive object and its children do nothing at all.
        // Ids are saved in scene files (one bit each): only ever add to the end.
        enum Id {
            Sprite = 0, RigidBody2D = 1, BoxCollider2D = 2, Script = 3, Object = 4,
            SpriteAnimator = 5, Mover = 6, Follow = 7, Lifetime = 8, CircleCollider2D = 9,
            AudioSource = 10,
            Count = 11
        };

        inline int IndexOf(std::string_view name) {
            if (name == "Sprite") return Sprite;
            if (name == "RigidBody2D") return RigidBody2D;
            if (name == "BoxCollider2D") return BoxCollider2D;
            if (name == "Script") return Script;
            if (name == "SpriteAnimator") return SpriteAnimator;
            if (name == "Mover") return Mover;
            if (name == "Follow") return Follow;
            if (name == "Lifetime") return Lifetime;
            if (name == "CircleCollider2D") return CircleCollider2D;
            if (name == "AudioSource") return AudioSource;
            return -1;   // Transform and the rest cannot be switched off
        }

        // The switch exactly as stored on this object (what the Inspector checkbox shows).
        inline bool IsSwitchedOn(flecs::entity e, int index) {
            if (index < 0 || index >= Count) return true;
            const ComponentState* s = e.try_get<ComponentState>();
            return !s || (s->disabled & (1 << index)) == 0;
        }

        // True unless this object or one of its parents is switched off.
        inline bool IsObjectActive(flecs::entity e) {
            for (flecs::entity p = e; p.id() != 0; p = p.parent())
                if (!IsSwitchedOn(p, Object)) return false;
            return true;
        }

        // What the engine acts on: the component is on, and so is the object (and its parents).
        inline bool IsEnabled(flecs::entity e, int index) {
            if (index < 0 || index >= Count) return true;
            if (index == Object) return IsObjectActive(e);
            return IsSwitchedOn(e, index) && IsObjectActive(e);
        }

        inline bool IsEnabled(flecs::entity e, std::string_view name) { return IsEnabled(e, IndexOf(name)); }

        inline void SetEnabled(flecs::entity e, int index, bool on) {
            if (index < 0 || index >= Count) return;
            const ComponentState* current = e.try_get<ComponentState>();
            ComponentState next = current ? *current : ComponentState{};
            if (on) next.disabled &= ~(1 << index);
            else    next.disabled |= (1 << index);
            if (!current || current->disabled != next.disabled) e.set<ComponentState>(next);
        }

    } // namespace ComponentToggle

} // namespace Sage
