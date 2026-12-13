#pragma once

#include "Assets/Asset.h"
#include "RHI/RHI.h"

#include <cstdint>
#include <string>

// A 2D texture on the GPU. Loaded from png / jpg / bmp / tga through the AssetManager (stb_image), or created
// from pixels in code. Hot reload re-runs Load() on the same object, so sprites that hold it update by themselves.
class TextureAsset : public Sage::Asset {
public:
    explicit TextureAsset(RHI::Device* device = nullptr) : m_device(device) {}

    bool Load(const std::filesystem::path& absolutePath) override;

    // rgba = width * height * 4 bytes, straight alpha, sRGB-encoded colors.
    bool CreateFromPixels(RHI::Device& device, uint32_t width, uint32_t height, const uint8_t* rgba,
                          bool pixelated = true, const std::string& name = {});

    RHI::Texture* GetTexture() const { return m_texture.get(); }
    uint32_t Width() const { return m_width; }
    uint32_t Height() const { return m_height; }

    // true = nearest-neighbour sampling (pixel art), false = bilinear
    bool IsPixelated() const { return m_pixelated; }
    void SetPixelated(bool pixelated) { m_pixelated = pixelated; }

private:
    RHI::Device*     m_device;
    RHI::TexturePtr  m_texture;
    uint32_t         m_width = 0;
    uint32_t         m_height = 0;
    bool             m_pixelated = true;
};