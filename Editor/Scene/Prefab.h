#pragma once

// A prefab is one object (with its children) saved to a ".prefab" file: every component as JSON. Instantiating it
// creates a fresh copy with new GUIDs. The Hierarchy "Save as Prefab", the Project panel and the script API
// Instantiate("Name") all use this.

#include "Scene/Scene.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>

namespace Sage::Prefab {

nlohmann::json ToJson(Scene& scene, flecs::entity root);

// Makes the copy. 'parent' may be an invalid entity (a new root). 'at' moves the copy's root to x, y (local to its parent).
// Returns an invalid entity if the JSON is not a prefab.
flecs::entity Instantiate(Scene& scene, const nlohmann::json& prefab, flecs::entity parent = flecs::entity{},
                          std::optional<Vec2> at = std::nullopt);

bool          Save(Scene& scene, flecs::entity root, const std::filesystem::path& file);
flecs::entity InstantiateFile(Scene& scene, const std::filesystem::path& file, flecs::entity parent = flecs::entity{},
                              std::optional<Vec2> at = std::nullopt);

// "Enemies/Orc" or "Orc" -> the .prefab file under 'assetRoot' (a name without a folder is searched in every folder). Empty if none.
std::filesystem::path Find(const std::filesystem::path& assetRoot, const std::string& name);

} // namespace Sage::Prefab
