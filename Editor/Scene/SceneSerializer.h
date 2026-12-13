#pragma once

#include "Core/FormatMigrator.h"
#include "Scene/Scene.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>

namespace Sage {

constexpr const char* kSceneFormat = "sage.scene";
constexpr int kSceneFormatVersion = 1;

// ============================================================================
//  Scene files: human-readable JSON, deterministic (entities sorted by GUID, keys sorted) so
//  Git diffs show only real changes.
//
//      { "format": "sage.scene", "version": 1,
//        "entities": [ { "guid": "...", "parent": "<guid>",
//                        "components": { "Name": {...}, "Transform": {...} } } ] }
//
//  Loading validates the whole file first, then replaces the scene's contents, so a bad file
//  never leaves a half-loaded scene. Older versions are upgraded through Migrations().
// ============================================================================
class SceneSerializer {
public:
    static nlohmann::json ToJson(Scene& scene);

    // migrator == nullptr uses Migrations(). Returns false and fills *error on failure (scene untouched).
    static bool FromJson(Scene& scene, nlohmann::json document, std::string* error = nullptr,
                         const FormatMigrator* migrator = nullptr);

    static bool Save(Scene& scene, const std::filesystem::path& path, std::string* error = nullptr);
    static bool Load(Scene& scene, const std::filesystem::path& path, std::string* error = nullptr);

    // Register a step here whenever kSceneFormatVersion is increased.
    static FormatMigrator& Migrations();
};

} // namespace Sage