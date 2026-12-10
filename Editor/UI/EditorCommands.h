#pragma once

// Put this file in Editor/UI/EditorCommands.h
//
// The undoable edits the editor panels make. They all refer to entities by GUID (never by flecs id), because a
// structural undo reloads the scene and flecs ids change.

#include "Scene/Reflection.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "UI/CommandStack.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Sage {

// One slider drag / one typing session = one undo step. Panels call EndEditorGesture() when a widget is released.
inline uint64_t& EditorGestureId() { static uint64_t id = 1; return id; }
inline void EndEditorGesture() { ++EditorGestureId(); }

// Changes the fields of one component. Consecutive changes inside one gesture merge into a single step.
class SetComponentCommand : public Command {
public:
    SetComponentCommand(Scene& scene, Guid target, std::string component, nlohmann::json before, nlohmann::json after, std::string label)
        : m_scene(scene), m_target(target), m_component(std::move(component)),
          m_before(std::move(before)), m_after(std::move(after)), m_label(std::move(label)), m_gesture(EditorGestureId()) {}

    const char* Name() const override { return m_label.c_str(); }
    void Do() override   { Apply(m_after); }
    void Undo() override { Apply(m_before); }

    bool TryMerge(const Command& newer) override {
        const auto* other = dynamic_cast<const SetComponentCommand*>(&newer);
        if (!other || other->m_target != m_target || other->m_component != m_component || other->m_gesture != m_gesture) return false;
        m_after = other->m_after;
        return true;
    }

private:
    void Apply(const nlohmann::json& value) {
        flecs::entity e = m_scene.FindByGuid(m_target);
        const ComponentInfo* info = ComponentRegistry::Get().Find(m_component);
        if (e.id() == 0 || !info) return;
        info->fromJson(e, value);
        info->modified(e);
    }

    Scene&         m_scene;
    Guid           m_target;
    std::string    m_component;
    nlohmann::json m_before, m_after;
    std::string    m_label;
    uint64_t       m_gesture;
};

// The same kind of change on several objects at once (moving a multi-selection). Merges within one gesture like SetComponentCommand.
class MultiSetComponentCommand : public Command {
public:
    struct Item { Guid target; nlohmann::json before, after; };
    MultiSetComponentCommand(Scene& scene, std::string component, std::vector<Item> items, std::string label)
        : m_scene(scene), m_component(std::move(component)), m_items(std::move(items)), m_label(std::move(label)), m_gesture(EditorGestureId()) {}

    const char* Name() const override { return m_label.c_str(); }
    void Do() override   { for (const Item& i : m_items) Apply(i.target, i.after); }
    void Undo() override { for (const Item& i : m_items) Apply(i.target, i.before); }

    bool TryMerge(const Command& newer) override {
        const auto* o = dynamic_cast<const MultiSetComponentCommand*>(&newer);
        if (!o || o->m_gesture != m_gesture || o->m_component != m_component || o->m_items.size() != m_items.size()) return false;
        for (size_t k = 0; k < m_items.size(); ++k) if (!(m_items[k].target == o->m_items[k].target)) return false;
        for (size_t k = 0; k < m_items.size(); ++k) m_items[k].after = o->m_items[k].after;
        return true;
    }

private:
    void Apply(const Guid& target, const nlohmann::json& value) {
        flecs::entity e = m_scene.FindByGuid(target);
        const ComponentInfo* info = ComponentRegistry::Get().Find(m_component);
        if (e.id() == 0 || !info) return;
        info->fromJson(e, value);
        info->modified(e);
    }

    Scene&            m_scene;
    std::string       m_component;
    std::vector<Item> m_items;
    std::string       m_label;
    uint64_t          m_gesture;
};

// Adds or removes a component.
class ComponentPresenceCommand : public Command {
public:
    // add == true: Do() adds the component with `savedValue` as its starting values. add == false: Do() removes it.
    ComponentPresenceCommand(Scene& scene, Guid target, std::string component, bool add, nlohmann::json savedValue, std::string label)
        : m_scene(scene), m_target(target), m_component(std::move(component)), m_add(add),
          m_saved(std::move(savedValue)), m_label(std::move(label)) {}

    const char* Name() const override { return m_label.c_str(); }
    void Do() override   { m_add ? Add(m_saved) : Remove(); }
    void Undo() override { m_add ? Remove() : Add(m_saved); }

private:
    void Add(const nlohmann::json& value) {
        flecs::entity e = m_scene.FindByGuid(m_target);
        const ComponentInfo* info = ComponentRegistry::Get().Find(m_component);
        if (e.id() != 0 && info) info->fromJson(e, value);
    }
    void Remove() {
        flecs::entity e = m_scene.FindByGuid(m_target);
        const ComponentInfo* info = ComponentRegistry::Get().Find(m_component);
        if (e.id() != 0 && info && info->remove) info->remove(e);
    }

    Scene&         m_scene;
    Guid           m_target;
    std::string    m_component;
    bool           m_add;
    nlohmann::json m_saved;
    std::string    m_label;
};

// Structural changes (create, delete, reparent): stores the whole scene before and after. Simple and always correct;
// fine for the scene sizes of a 2D editor. 'alreadyApplied': the change was made directly, so the first Do() is a no-op.
class SceneSnapshotCommand : public Command {
public:
    SceneSnapshotCommand(Scene& scene, nlohmann::json before, nlohmann::json after, std::string label, bool alreadyApplied)
        : m_scene(scene), m_before(std::move(before)), m_after(std::move(after)), m_label(std::move(label)), m_skipFirst(alreadyApplied) {}

    const char* Name() const override { return m_label.c_str(); }

    void Do() override {
        if (m_skipFirst) { m_skipFirst = false; return; }
        SceneSerializer::FromJson(m_scene, m_after);
    }
    void Undo() override { SceneSerializer::FromJson(m_scene, m_before); }

private:
    Scene&         m_scene;
    nlohmann::json m_before, m_after;
    std::string    m_label;
    bool           m_skipFirst;
};

} // namespace Sage
