#pragma once

// Put this file in Editor/UI/EditorContext.h
//
// What every editor panel needs, in one struct. EditorLayer owns the real objects and fills this in.

#include "Assets/AssetManager.h"
#include "Scene/Scene.h"
#include "UI/CommandStack.h"
#include "UI/EditorCommands.h"
#include "UI/EditorProject.h"

#include <functional>
#include <memory>
#include <string>

namespace Sage {

enum class EditorMode { Edit, Play };

struct EditorContext {
    Scene*          scene    = nullptr;
    CommandStack*   commands = nullptr;
    AssetManager*   assets   = nullptr;
    EditorProject*  project  = nullptr;

    Guid            selected;                         // the selected entity (by GUID, survives scene reloads)
    EditorMode      mode = EditorMode::Edit;

    // Asset browser: double click on a scene file.
    std::function<void(const std::filesystem::path& relativeToAssets)> openScene;

    bool Editing() const { return mode == EditorMode::Edit; }

    // Change a component through the undo stack. While playing, changes are applied directly (they vanish when
    // play mode stops, because the scene is restored from the snapshot taken at Play).
    void SetComponent(const Guid& target, const std::string& component, const nlohmann::json& before,
                      const nlohmann::json& after, const std::string& label) const {
        if (!scene || before == after) return;
        if (Editing() && commands) {
            commands->Execute(std::make_unique<SetComponentCommand>(*scene, target, component, before, after, label));
        } else {
            flecs::entity e = scene->FindByGuid(target);
            const ComponentInfo* info = ComponentRegistry::Get().Find(component);
            if (e.id() != 0 && info) { info->fromJson(e, after); info->modified(e); }
        }
    }

    // Create / delete / reparent: 'change' edits the scene directly; the whole scene is snapshotted around it so the
    // step can be undone. Returns false if nothing changed.
    bool Structural(const std::string& label, const std::function<void()>& change) const {
        if (!scene) return false;
        if (!Editing() || !commands) { change(); return true; }

        nlohmann::json before = SceneSerializer::ToJson(*scene);
        change();
        nlohmann::json after = SceneSerializer::ToJson(*scene);
        if (before == after) return false;
        commands->Execute(std::make_unique<SceneSnapshotCommand>(*scene, std::move(before), std::move(after), label, true));
        return true;
    }
};

} // namespace Sage
