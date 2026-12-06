#pragma once

// Put this file in Editor/Game/ScriptAttachments.h
//
// Remembers which scripts are in the game, in <repo>/Scripts/scene_scripts.json. A script only runs when an object has
// it, and the engine does not save scenes to disk yet, so without this a blueprint would have to be attached again every
// time the editor starts.
//    "objects" : objects you made in the editor. They are created again at startup with their script.
//    "spawned" : objects the game itself creates while playing (the Player ...). The script is given to every object with
//                that name as soon as it appears.

#include "Core/Log.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include "Scene/ScriptComponent.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace Sage {

    class ScriptAttachments {
    public:
        struct Entry {
            std::string name;     // the object's name
            std::string script;   // the script class it runs
            std::string fields;   // the script's saved field values (JSON object text), not part of an entry's identity
            bool operator==(const Entry& o) const { return name == o.name && script == o.script; }
            bool operator<(const Entry& o) const { return name != o.name ? name < o.name : script < o.script; }
        };

        // `controller` is the engine's own object and script: always there, so never written to the file.
        ScriptAttachments(std::filesystem::path file, Entry controller)
            : m_file(std::move(file)), m_controller(std::move(controller)) {}

        const std::vector<Entry>& Objects() const { return m_objects; }
        const std::vector<Entry>& Spawned() const { return m_spawned; }

        void Load() {
            std::ifstream in(m_file, std::ios::binary);
            if (!in) return;   // nothing attached yet
            const nlohmann::json doc = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/false);
            if (doc.is_discarded() || !doc.is_object()) {
                m_broken = true;   // do not overwrite a file the user may want to repair
                SAGE_LOG_ERROR("%s is not valid JSON: fix or delete it (attached scripts are not loaded or saved until then)",
                    m_file.string().c_str());
                return;
            }
            Read(doc, "objects", m_objects);
            Read(doc, "spawned", m_spawned);
        }

        // Puts the editor's objects and their scripts into a freshly created scene.
        void Apply(Scene& scene) const {
            std::set<flecs::entity_t> used;
            for (const Entry& entry : m_objects) {
                flecs::entity target{};
                for (flecs::entity e : scene.AllEntities()) {
                    if (NameOf(e) == entry.name && !used.count(e.id())) { target = e; break; }
                }
                if (target.id() == 0) target = scene.CreateEntity(entry.name);
                target.set<Script>(Script{ entry.script, entry.fields });
                used.insert(target.id());
            }
        }

        // Records the scene as authored. Call only while the game is stopped.
        void SyncFrom(Scene& scene) {
            std::vector<Entry> now;
            for (flecs::entity e : scene.AllEntities()) {
                const Script* script = e.try_get<Script>();
                if (!script || script->className.empty()) continue;
                Entry entry{ NameOf(e), script->className, script->fields };
                if (!(entry == m_controller)) now.push_back(std::move(entry));
            }
            std::sort(now.begin(), now.end());
            if (SameWithFields(now, m_objects)) return;
            m_objects = std::move(now);
            Save();
        }

        void AddSpawned(const std::string& name, const std::string& script) {
            const Entry entry{ name, script };
            if (std::find(m_spawned.begin(), m_spawned.end(), entry) != m_spawned.end()) return;
            m_spawned.push_back(entry);
            Save();
        }

        void RemoveSpawned(const std::string& name, const std::string& script) {
            const auto end = std::remove(m_spawned.begin(), m_spawned.end(), Entry{ name, script });
            if (end == m_spawned.end()) return;
            m_spawned.erase(end, m_spawned.end());
            Save();
        }

        // While playing: gives each "spawned" script to the objects of that name that have no script yet.
        void AttachToSpawned(Scene& scene) const {
            if (m_spawned.empty()) return;
            for (flecs::entity e : scene.AllEntities()) {
                if (e.try_get<Script>()) continue;
                const std::string name = NameOf(e);
                for (const Entry& entry : m_spawned) {
                    if (entry.name != name) continue;
                    e.set<Script>(Script{ entry.script });
                    break;
                }
            }
        }

        static std::string NameOf(flecs::entity e) {
            const Name* name = e.try_get<Name>();
            return name ? name->value : std::string();
        }

    private:
        static void Read(const nlohmann::json& doc, const char* key, std::vector<Entry>& out) {
            out.clear();
            const auto list = doc.find(key);
            if (list == doc.end() || !list->is_array()) return;
            for (const nlohmann::json& item : *list) {
                if (!item.is_object() || !item.contains("name") || !item.contains("script")) continue;
                if (!item["name"].is_string() || !item["script"].is_string()) continue;
                std::string fields;
                if (const auto f = item.find("fields"); f != item.end() && f->is_object() && !f->empty()) fields = f->dump();
                out.push_back({ item["name"].get<std::string>(), item["script"].get<std::string>(), std::move(fields) });
            }
            std::sort(out.begin(), out.end());
        }

        static bool SameWithFields(const std::vector<Entry>& a, const std::vector<Entry>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) if (!(a[i] == b[i]) || a[i].fields != b[i].fields) return false;
            return true;
        }

        void Save() const {
            if (m_broken) return;
            auto write = [](const std::vector<Entry>& entries) {
                nlohmann::json list = nlohmann::json::array();
                for (const Entry& e : entries) {
                    nlohmann::json item = { { "name", e.name }, { "script", e.script } };
                    if (!e.fields.empty()) {
                        const nlohmann::json f = nlohmann::json::parse(e.fields, nullptr, false);
                        if (f.is_object()) item["fields"] = f;
                    }
                    list.push_back(std::move(item));
                }
                return list;
            };
            const nlohmann::json doc = { { "format", "sage.attachments" }, { "objects", write(m_objects) }, { "spawned", write(m_spawned) } };

            std::filesystem::path temp = m_file;
            temp += ".tmp";
            std::error_code ec;
            {
                std::ofstream out(temp, std::ios::binary | std::ios::trunc);
                out << doc.dump(2) << '\n';
                if (!out) ec = std::make_error_code(std::errc::io_error);
            }
            if (!ec) std::filesystem::rename(temp, m_file, ec);
            if (ec) SAGE_LOG_ERROR("Could not save %s: %s", m_file.string().c_str(), ec.message().c_str());
        }

        std::filesystem::path m_file;
        Entry                 m_controller;
        std::vector<Entry>    m_objects, m_spawned;
        bool                  m_broken = false;
    };

} // namespace Sage
