#pragma once

#include "Assets/Asset.h"
#include "Core/Guid.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

enum class AssetEventType { Added, Changed, Moved, Removed };

struct AssetEvent {
    AssetEventType        type;
    Guid                  guid;
    std::filesystem::path path;   // relative to the asset root (new path for Moved)
};

struct AssetInfo {
    Guid                  guid;
    std::filesystem::path path;
};

// ============================================================================
//  AssetManager: stable GUIDs for files under one asset root, plus hot reload.
//
//    * Every asset file "dir/hero.png" has a sidecar "dir/hero.png.meta" (JSON) that stores its
//      GUID. Commit .meta files with the asset. Moving or renaming a file together with its .meta
//      keeps the GUID, so references never break.
//    * Poll() rescans the folder (Update() does it every poll interval): new files get a .meta,
//      edits are detected by modification time + size and applied once the file has been stable for
//      two polls (so half-written saves are not loaded), and loaded assets are reloaded in place.
//    * Copied files that carry a copied .meta (duplicate GUID) get a fresh GUID with a warning.
//
//  Main thread only. Listeners run inside Poll().
// ============================================================================
class AssetManager {
public:
    using Listener = std::function<void(const AssetEvent&)>;

    explicit AssetManager(std::filesystem::path assetRoot);
    ~AssetManager();

    AssetManager(const AssetManager&) = delete;
    AssetManager& operator=(const AssetManager&) = delete;

    // Loaders: extension (with dot, case-insensitive) -> asset type.
    template <class T>
    void RegisterLoader(const std::string& extension) {
        m_factories[NormalizeExtension(extension)] = [] { return std::make_shared<T>(); };
    }

    // Loader with a custom factory (e.g. one that captures the GPU device).
    void RegisterLoader(const std::string& extension, std::function<std::shared_ptr<Asset>()> factory) {
        m_factories[NormalizeExtension(extension)] = std::move(factory);
    }

    void Poll();                                    // rescan now
    void Update(float deltaSeconds);                // rescan every poll interval
    void SetPollInterval(float seconds) { m_pollInterval = seconds; }

    template <class T>
    std::shared_ptr<T> Load(const Guid& guid) { return std::dynamic_pointer_cast<T>(LoadAsset(guid)); }
    std::shared_ptr<Asset> LoadAsset(const Guid& guid);

    Guid GetGuid(const std::filesystem::path& relativePath) const;          // invalid if unknown
    std::filesystem::path GetPath(const Guid& guid) const;                  // relative, empty if unknown
    std::filesystem::path GetAbsolutePath(const Guid& guid) const;
    std::vector<AssetInfo> List() const;                                    // sorted by path
    size_t AssetCount() const { return m_records.size(); }
    const std::filesystem::path& Root() const { return m_root; }

    uint32_t AddListener(Listener listener);
    void RemoveListener(uint32_t id);

private:
    struct Record {
        Guid                           guid;
        std::filesystem::path          path;
        std::filesystem::file_time_type modified{};
        std::uintmax_t                 size = 0;
        bool                           pending = false;     // a change was seen once; apply when seen again unchanged
        std::filesystem::file_time_type pendingModified{};
        std::uintmax_t                 pendingSize = 0;
        std::weak_ptr<Asset>           loaded;
    };

    static std::string NormalizeExtension(const std::string& extension);
    void Emit(const AssetEvent& event) const;

    std::filesystem::path m_root;
    std::unordered_map<Guid, Record> m_records;
    std::unordered_map<std::string, Guid> m_pathToGuid;   // generic (forward-slash) relative path -> guid
    std::unordered_map<std::string, std::function<std::shared_ptr<Asset>()>> m_factories;
    std::vector<std::pair<uint32_t, Listener>> m_listeners;
    uint32_t m_nextListenerId = 1;
    float    m_pollInterval = 0.5f;
    float    m_timer = 0.0f;
};

} // namespace Sage