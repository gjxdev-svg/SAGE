#include "Scene/SceneSerializer.h"
#include "Scene/Reflection.h"
#include "Core/Log.h"
#include "Profiler.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace Sage {

namespace fs = std::filesystem;
using nlohmann::json;

FormatMigrator& SceneSerializer::Migrations() {
    static FormatMigrator migrator;   // version 1 is the first format: nothing to migrate yet
    return migrator;
}

json SceneSerializer::ToJson(Scene& scene) {
    SAGE_ZONE();

    std::vector<std::pair<std::string, flecs::entity>> entities;
    for (flecs::entity e : scene.AllEntities()) entities.emplace_back(scene.GetGuid(e).ToString(), e);
    std::sort(entities.begin(), entities.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    json list = json::array();
    for (const auto& [guid, e] : entities) {
        json obj = json::object();
        obj["guid"] = guid;

        const flecs::entity parent = scene.GetParent(e);
        if (parent.id() != 0 && parent.has<Identity>()) obj["parent"] = scene.GetGuid(parent).ToString();

        json components = json::object();
        for (const ComponentInfo& info : ComponentRegistry::Get().All()) {
            json value;
            if (info.toJson(e, value)) components[info.name] = std::move(value);
        }
        obj["components"] = std::move(components);
        list.push_back(std::move(obj));
    }

    json doc = json::object();
    doc["format"]   = kSceneFormat;
    doc["version"]  = kSceneFormatVersion;
    doc["entities"] = std::move(list);
    return doc;
}

bool SceneSerializer::FromJson(Scene& scene, json doc, std::string* error, const FormatMigrator* migrator) {
    SAGE_ZONE();

    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        SAGE_LOG_ERROR("Scene load failed: %s", message.c_str());
        return false;
    };

    try {
        if (!doc.is_object() || !doc.contains("format") || doc["format"] != kSceneFormat)
            return fail("not a SAGE scene file");

        std::string migrationError;
        const FormatMigrator& steps = migrator ? *migrator : Migrations();
        if (!steps.Migrate(doc, kSceneFormatVersion, &migrationError)) return fail(migrationError);

        if (!doc.contains("entities") || !doc["entities"].is_array()) return fail("missing 'entities' array");
        const json& entities = doc["entities"];

        // ---- validate everything before touching the scene --------------------------------------
        std::unordered_set<Guid> seen;
        for (const json& entry : entities) {
            if (!entry.is_object() || !entry.contains("guid") || !entry["guid"].is_string())
                return fail("entity without a 'guid'");
            const Guid guid = Guid::FromString(entry["guid"].get<std::string>());
            if (!guid.IsValid()) return fail("invalid entity GUID '" + entry["guid"].get<std::string>() + "'");
            if (!seen.insert(guid).second) return fail("duplicate entity GUID " + guid.ToString());
            if (entry.contains("components") && !entry["components"].is_object())
                return fail("'components' must be an object (entity " + guid.ToString() + ")");
        }

        // ---- apply ---------------------------------------------------------------------------------
        scene.Clear();

        // pass 1: entities (so parents can be resolved in any order)
        for (const json& entry : entities)
            scene.CreateEntityWithGuid(Guid::FromString(entry["guid"].get<std::string>()));

        // pass 2: components
        for (const json& entry : entities) {
            flecs::entity e = scene.FindByGuid(Guid::FromString(entry["guid"].get<std::string>()));
            if (!entry.contains("components")) continue;
            for (auto it = entry["components"].begin(); it != entry["components"].end(); ++it) {
                const ComponentInfo* info = ComponentRegistry::Get().Find(it.key());
                if (!info) {
                    SAGE_LOG_WARN("Scene file has unknown component '%s'; ignored", it.key().c_str());
                    continue;
                }
                info->fromJson(e, it.value());
            }
        }

        // pass 3: hierarchy
        for (const json& entry : entities) {
            if (!entry.contains("parent") || !entry["parent"].is_string()) continue;
            flecs::entity child  = scene.FindByGuid(Guid::FromString(entry["guid"].get<std::string>()));
            flecs::entity parent = scene.FindByGuid(Guid::FromString(entry["parent"].get<std::string>()));
            if (parent.id() == 0) {
                SAGE_LOG_WARN("Entity %s refers to a missing parent; made a root", entry["guid"].get<std::string>().c_str());
                continue;
            }
            if (!scene.SetParent(child, parent))
                SAGE_LOG_WARN("Entity %s: parent link would create a cycle; ignored", entry["guid"].get<std::string>().c_str());
        }

        scene.UpdateTransforms();
        return true;
    } catch (const std::exception& e) {
        return fail(std::string("malformed scene data: ") + e.what());
    }
}

bool SceneSerializer::Save(Scene& scene, const fs::path& path, std::string* error) {
    SAGE_ZONE();

    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        SAGE_LOG_ERROR("Scene save failed: %s", message.c_str());
        return false;
    };

    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);

    // Write to a temp file, then replace: a crash mid-save never destroys the old file.
    const fs::path temp = path.string() + ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        if (!file) return fail("cannot write " + temp.string());
        file << ToJson(scene).dump(2) << '\n';
        if (!file) return fail("write error on " + temp.string());
    }
    fs::rename(temp, path, ec);
    if (ec) {
        fs::remove(temp, ec);
        return fail("cannot replace " + path.string());
    }
    return true;
}

bool SceneSerializer::Load(Scene& scene, const fs::path& path, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (error) *error = "cannot open " + path.string();
        SAGE_LOG_ERROR("Scene load failed: cannot open %s", path.string().c_str());
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();

    json doc = json::parse(buffer.str(), nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded()) {
        if (error) *error = "invalid JSON in " + path.string();
        SAGE_LOG_ERROR("Scene load failed: invalid JSON in %s", path.string().c_str());
        return false;
    }
    return FromJson(scene, std::move(doc), error);
}

} // namespace Sage