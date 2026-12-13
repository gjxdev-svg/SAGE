#pragma once

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <string>

namespace Sage {

// Upgrades old file contents one version at a time:   v0 -> v1 -> v2 -> ... -> current.
// Every versioned format (scenes, asset meta files, project files, ...) owns one migrator.
//
//   migrator.Register(1, [](nlohmann::json& doc) { /* rewrite a version-1 document into version 2 */ });
//
// A step only edits the document; Migrate() updates doc["version"] after each step.
class FormatMigrator {
public:
    using Step = std::function<void(nlohmann::json& doc)>;

    void Register(int fromVersion, Step step) { m_steps[fromVersion] = std::move(step); }

    // Brings doc["version"] up to targetVersion. Fails if a step is missing or the file is newer.
    bool Migrate(nlohmann::json& doc, int targetVersion, std::string* error = nullptr) const {
        auto fail = [&](const std::string& message) { if (error) *error = message; return false; };

        if (!doc.is_object() || !doc.contains("version") || !doc["version"].is_number_integer())
            return fail("missing integer 'version'");

        int version = doc["version"].get<int>();
        if (version > targetVersion)
            return fail("file version " + std::to_string(version) + " is newer than this engine supports (" +
                        std::to_string(targetVersion) + ")");

        while (version < targetVersion) {
            const auto it = m_steps.find(version);
            if (it == m_steps.end())
                return fail("no migration from version " + std::to_string(version));
            it->second(doc);
            ++version;
            doc["version"] = version;
        }
        return true;
    }

private:
    std::map<int, Step> m_steps;
};

} // namespace Sage