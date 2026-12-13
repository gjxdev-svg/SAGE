#pragma once

#include "Assets/AssetManager.h"
#include "Core/Guid.h"
#include "Renderer2D/TextureAsset.h"

#include <memory>
#include <unordered_map>

// Finds the texture behind a Sprite's GUID: textures created in code and registered here first, then texture
// assets on disk through the AssetManager (which keeps them hot-reloaded).
class TextureLibrary {
public:
    explicit TextureLibrary(Sage::AssetManager* assets = nullptr) : m_assets(assets) {}

    void Register(const Sage::Guid& guid, std::shared_ptr<TextureAsset> texture) { m_runtime[guid] = std::move(texture); }

    TextureAsset* Resolve(const Sage::Guid& guid) {
        if (!guid.IsValid()) return nullptr;
        if (auto it = m_runtime.find(guid); it != m_runtime.end()) return it->second.get();
        if (auto it = m_loaded.find(guid); it != m_loaded.end()) return it->second.get();
        if (!m_assets) return nullptr;
        std::shared_ptr<TextureAsset> texture = m_assets->Load<TextureAsset>(guid);
        if (!texture) return nullptr;
        return (m_loaded[guid] = std::move(texture)).get();
    }

private:
    Sage::AssetManager* m_assets;
    std::unordered_map<Sage::Guid, std::shared_ptr<TextureAsset>> m_runtime;
    std::unordered_map<Sage::Guid, std::shared_ptr<TextureAsset>> m_loaded;
};