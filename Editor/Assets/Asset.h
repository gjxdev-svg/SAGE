#pragma once

#include "Core/Guid.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace Sage {

// Base class of everything AssetManager loads. Load() is called again on hot reload for the SAME
// object, so code holding a shared_ptr sees the new data without re-fetching. If a reload fails,
// implementations must leave the previous data intact and return false.
class Asset {
public:
    virtual ~Asset() = default;

    virtual bool Load(const std::filesystem::path& absolutePath) = 0;

    const Guid& GetGuid() const { return m_guid; }
    const std::filesystem::path& GetPath() const { return m_path; }   // relative to the asset root
    uint64_t GetVersion() const { return m_version; }                 // +1 per hot reload

private:
    friend class AssetManager;
    Guid                  m_guid;
    std::filesystem::path m_path;
    uint64_t              m_version = 0;
};

// Plain text file (.txt). Also the simplest example of an asset type.
class TextAsset final : public Asset {
public:
    bool Load(const std::filesystem::path& absolutePath) override {
        std::ifstream file(absolutePath, std::ios::binary);
        if (!file) return false;
        std::stringstream buffer;
        buffer << file.rdbuf();
        text = buffer.str();   // only replaced after a successful read
        return true;
    }

    std::string text;
};

} // namespace Sage