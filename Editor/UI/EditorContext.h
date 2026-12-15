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
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace Sage {

class ThumbnailCache;

enum class EditorMode { Edit, Play };

struct EditorContext {
    Scene*          scene    = nullptr;
    CommandStack*   commands = nullptr;
    AssetManager*   assets   = nullptr;
    EditorProject*  project  = nullptr;

    Guid            selected;                         // the primary selected entity (by GUID, survives scene reloads); the Inspector shows this one

    // Multi-selection. `selected` stays the primary, so code that only knows one object keeps working: assigning
    // `selected = x` makes x the only selection. Ctrl / Shift click and box select go through the helpers below.
    std::vector<Guid> multi;                          // everything selected, primary included (kept in step with `selected` lazily)
    Guid              multiPrimary;

    const std::vector<Guid>& Selection() {
        if (!selected.IsValid()) { multi.clear(); multiPrimary = Guid{}; }
        else if (!(multiPrimary == selected)) { multi.assign(1, selected); multiPrimary = selected; }
        if (scene) {   // forget objects that no longer exist (deleted, or gone after an undo)
            multi.erase(std::remove_if(multi.begin(), multi.end(), [&](const Guid& g) { return scene->FindByGuid(g).id() == 0; }), multi.end());
            if (multi.empty()) { selected = Guid{}; multiPrimary = Guid{}; }
            else if (scene->FindByGuid(selected).id() == 0) { selected = multi.back(); multiPrimary = selected; }
        }
        return multi;
    }
    bool IsSelected(const Guid& g) { for (const Guid& m : Selection()) if (m == g) return true; return false; }
    void ToggleSelect(const Guid& g) {
        Selection();
        auto it = std::find(multi.begin(), multi.end(), g);
        if (it != multi.end()) {
            multi.erase(it);
            if (selected == g) selected = multi.empty() ? Guid{} : multi.back();
        } else { multi.push_back(g); selected = g; }
        multiPrimary = selected;
    }
    void AddToSelection(const Guid& g) { if (!IsSelected(g)) { multi.push_back(g); selected = g; multiPrimary = g; } }
    void SetSelection(const std::vector<Guid>& all) {
        multi = all;
        selected = all.empty() ? Guid{} : all.back();
        multiPrimary = selected;
    }

    // A file picked in the Project or Scripting list. The Inspector shows it while no entity is selected.
    std::filesystem::path selectedFile;               // absolute, empty = none
    Guid                  selectedFileGuid;           // the asset GUID, when the file is an asset
    bool warnMissingScript = true;                    // Player Settings: show the "no script file" warning
    std::filesystem::path scriptsDir;                 // where the game's .cs files live
    std::function<void(const std::filesystem::path&)> openFile;      // open a file in the Scripting panel
    std::function<void(const std::string&, const std::string&)> assetRenamed;   // data asset path "Enemies/Orc" -> new path: fix references to it
    std::function<std::string()>                      listDataTypes;    // JSON array of the DataAsset class names (Project > Create)
    std::function<std::string(const std::string&)>    describeScript;   // class name -> fields JSON (Script fields in the Inspector)
    std::function<std::vector<std::string>()>         listScripts;   // script class names (one per .cs file)
    std::function<std::string()>                      sceneName;     // name of the scene being edited, for the Hierarchy header
    std::function<void(const std::string&)>           openUi;        // open a UI screen (name without .ui) in the UI Editor
    ThumbnailCache*       thumbs = nullptr;           // small previews of image files (Project panel); null = icons only

    void SelectFile(const std::filesystem::path& file, const Guid& guid = Guid{}) {
        selectedFile = file;
        selectedFileGuid = guid;
        selected = Guid{};
    }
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

    // The same change applied to several objects as ONE undo step (and one merged step per drag).
    void SetComponentOnMany(const std::string& component, std::vector<MultiSetComponentCommand::Item> items, const std::string& label) const {
        if (!scene || items.empty()) return;
        if (Editing() && commands) {
            commands->Execute(std::make_unique<MultiSetComponentCommand>(*scene, component, std::move(items), label));
        } else {
            const ComponentInfo* info = ComponentRegistry::Get().Find(component);
            for (const auto& i : items) {
                flecs::entity e = scene->FindByGuid(i.target);
                if (e.id() != 0 && info) { info->fromJson(e, i.after); info->modified(e); }
            }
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
