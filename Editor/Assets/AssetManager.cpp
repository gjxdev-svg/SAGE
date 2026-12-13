#include "Assets/AssetManager.h"
#include "Core/FormatMigrator.h"
#include "Core/Log.h"
#include "Profiler.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <unordered_set>

namespace Sage {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr const char* kMetaFormat = "sage.asset-meta";
constexpr int kMetaVersion = 1;

FormatMigrator& MetaMigrations() {
    static FormatMigrator migrator;   // version 1 is the first meta format
    return migrator;
}

bool IsMetaFile(const fs::path& p) { return p.extension() == ".meta"; }
bool IsHidden(const fs::path& p) {
    const std::string name = p.filename().string();
    return !name.empty() && name[0] == '.';
}
fs::path MetaPathFor(const fs::path& assetPath) { return fs::path(assetPath.string() + ".meta"); }

bool ReadMeta(const fs::path& metaPath, Guid& out) {
    std::ifstream file(metaPath);
    if (!file) return false;
    json doc = json::parse(file, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return false;
    try {
        if (doc.value("format", std::string()) != kMetaFormat) return false;
        if (!MetaMigrations().Migrate(doc, kMetaVersion)) return false;
        out = Guid::FromString(doc.value("guid", std::string()));
        return out.IsValid();
    } catch (const std::exception&) {
        return false;
    }
}

bool WriteMeta(const fs::path& metaPath, const Guid& guid) {
    json doc = json::object();
    doc["format"]  = kMetaFormat;
    doc["version"] = kMetaVersion;
    doc["guid"]    = guid.ToString();
    std::ofstream file(metaPath, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file << doc.dump(2) << '\n';
    return static_cast<bool>(file);
}

struct Seen {
    fs::path                 absolute;
    fs::path                 relative;
    std::string              key;      // generic relative path
    Guid                     guid;
    fs::file_time_type       modified{};
    std::uintmax_t           size = 0;
};

} // namespace

std::string AssetManager::NormalizeExtension(const std::string& extension) {
    std::string e = extension;
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!e.empty() && e[0] != '.') e.insert(e.begin(), '.');
    return e;
}

AssetManager::AssetManager(fs::path assetRoot) : m_root(std::move(assetRoot)) {
    std::error_code ec;
    fs::create_directories(m_root, ec);
    if (ec) SAGE_LOG_ERROR("AssetManager: cannot create %s", m_root.string().c_str());
}

AssetManager::~AssetManager() = default;

void AssetManager::Update(float deltaSeconds) {
    m_timer += deltaSeconds;
    if (m_timer >= m_pollInterval) {
        m_timer = 0.0f;
        Poll();
    }
}

void AssetManager::Poll() {
    SAGE_ZONE();

    // ---- 1. walk the folder -------------------------------------------------------------------------
    std::vector<Seen> files;
    std::error_code ec;
    fs::recursive_directory_iterator it(m_root, fs::directory_options::skip_permission_denied, ec);
    for (const fs::recursive_directory_iterator end; !ec && it != end; it.increment(ec)) {
        const fs::directory_entry& entry = *it;
        if (IsHidden(entry.path())) {
            if (entry.is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (!entry.is_regular_file(ec) || IsMetaFile(entry.path())) continue;

        Seen s;
        s.absolute = entry.path();
        s.relative = fs::relative(entry.path(), m_root, ec);
        s.key      = s.relative.generic_string();
        s.modified = entry.last_write_time(ec);
        s.size     = entry.file_size(ec);
        files.push_back(std::move(s));
    }

    // ---- 2. resolve GUIDs from .meta files (create / repair when needed) -------------------------------
    std::unordered_map<Guid, std::vector<size_t>> byGuid;
    for (size_t i = 0; i < files.size(); ++i) {
        Guid g;
        if (ReadMeta(MetaPathFor(files[i].absolute), g)) {
            files[i].guid = g;
            byGuid[g].push_back(i);
        }
    }
    for (auto& [guid, indices] : byGuid) {
        if (indices.size() < 2) continue;
        // Duplicate GUID (a file and its .meta were copied). The file already registered under this
        // GUID keeps it, otherwise the alphabetically first path does; the rest get new GUIDs.
        const auto known = m_records.find(guid);
        size_t keeper = indices[0];
        for (size_t idx : indices) {
            if (known != m_records.end() && files[idx].key == known->second.path.generic_string()) { keeper = idx; break; }
            if (known == m_records.end() && files[idx].key < files[keeper].key) keeper = idx;
        }
        for (size_t idx : indices) {
            if (idx == keeper) continue;
            SAGE_LOG_WARN("Duplicate asset GUID: '%s' now gets a new GUID (was copied from '%s')",
                          files[idx].key.c_str(), files[keeper].key.c_str());
            files[idx].guid = Guid{};
        }
    }
    for (Seen& f : files) {
        if (f.guid.IsValid()) continue;
        f.guid = Guid::Generate();
        if (!WriteMeta(MetaPathFor(f.absolute), f.guid))
            SAGE_LOG_ERROR("AssetManager: cannot write %s", MetaPathFor(f.absolute).string().c_str());
    }

    // ---- 3. diff against the registry ---------------------------------------------------------------------
    std::vector<AssetEvent> events;
    std::unordered_set<Guid> present;

    for (const Seen& f : files) {
        present.insert(f.guid);
        auto found = m_records.find(f.guid);

        if (found == m_records.end()) {
            Record r;
            r.guid = f.guid; r.path = f.relative; r.modified = f.modified; r.size = f.size;
            m_records.emplace(f.guid, std::move(r));
            events.push_back({ AssetEventType::Added, f.guid, f.relative });
            continue;
        }

        Record& r = found->second;
        if (r.path.generic_string() != f.key) {
            r.path = f.relative;
            events.push_back({ AssetEventType::Moved, f.guid, f.relative });
        }

        const bool changed = (f.modified != r.modified) || (f.size != r.size);
        if (!changed) {
            r.pending = false;
        } else if (r.pending && r.pendingModified == f.modified && r.pendingSize == f.size) {
            // stable for two polls: apply
            r.modified = f.modified;
            r.size = f.size;
            r.pending = false;
            if (auto asset = r.loaded.lock()) {
                if (asset->Load(f.absolute)) asset->m_version++;
                else SAGE_LOG_ERROR("Hot reload failed for '%s'; keeping the previous data", f.key.c_str());
            }
            events.push_back({ AssetEventType::Changed, f.guid, f.relative });
        } else {
            r.pending = true;
            r.pendingModified = f.modified;
            r.pendingSize = f.size;
        }
    }

    for (auto rec = m_records.begin(); rec != m_records.end();) {
        if (present.count(rec->first)) { ++rec; continue; }
        events.push_back({ AssetEventType::Removed, rec->first, rec->second.path });
        rec = m_records.erase(rec);
    }

    m_pathToGuid.clear();
    for (const auto& [guid, r] : m_records) m_pathToGuid[r.path.generic_string()] = guid;

    for (const AssetEvent& e : events) Emit(e);
}

void AssetManager::Emit(const AssetEvent& event) const {
    const auto listeners = m_listeners;   // copy: a listener may add/remove listeners
    for (const auto& [id, listener] : listeners) listener(event);
}

std::shared_ptr<Asset> AssetManager::LoadAsset(const Guid& guid) {
    const auto found = m_records.find(guid);
    if (found == m_records.end()) return nullptr;
    Record& r = found->second;

    if (auto existing = r.loaded.lock()) return existing;

    std::string ext = r.path.extension().string();
    const auto factory = m_factories.find(NormalizeExtension(ext));
    if (factory == m_factories.end()) {
        SAGE_LOG_WARN("No loader registered for '%s'", r.path.string().c_str());
        return nullptr;
    }

    std::shared_ptr<Asset> asset = factory->second();
    asset->m_guid = guid;
    asset->m_path = r.path;
    if (!asset->Load(m_root / r.path)) {
        SAGE_LOG_ERROR("Failed to load asset '%s'", r.path.string().c_str());
        return nullptr;
    }
    r.loaded = asset;
    return asset;
}

Guid AssetManager::GetGuid(const fs::path& relativePath) const {
    const auto it = m_pathToGuid.find(relativePath.generic_string());
    return it == m_pathToGuid.end() ? Guid{} : it->second;
}

fs::path AssetManager::GetPath(const Guid& guid) const {
    const auto it = m_records.find(guid);
    return it == m_records.end() ? fs::path() : it->second.path;
}

fs::path AssetManager::GetAbsolutePath(const Guid& guid) const {
    const fs::path relative = GetPath(guid);
    return relative.empty() ? fs::path() : m_root / relative;
}

std::vector<AssetInfo> AssetManager::List() const {
    std::vector<AssetInfo> out;
    out.reserve(m_records.size());
    for (const auto& [guid, r] : m_records) out.push_back({ guid, r.path });
    std::sort(out.begin(), out.end(), [](const AssetInfo& a, const AssetInfo& b) { return a.path < b.path; });
    return out;
}

uint32_t AssetManager::AddListener(Listener listener) {
    const uint32_t id = m_nextListenerId++;
    m_listeners.emplace_back(id, std::move(listener));
    return id;
}

void AssetManager::RemoveListener(uint32_t id) {
    m_listeners.erase(std::remove_if(m_listeners.begin(), m_listeners.end(),
                                     [id](const auto& p) { return p.first == id; }),
                      m_listeners.end());
}

} // namespace Sage