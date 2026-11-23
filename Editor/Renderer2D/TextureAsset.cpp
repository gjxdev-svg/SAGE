#include "Renderer2D/TextureAsset.h"
#include "Core/Log.h"

#include <stb_image.h>

#include <fstream>
#include <iterator>
#include <vector>

bool TextureAsset::CreateFromPixels(RHI::Device& device, uint32_t width, uint32_t height, const uint8_t* rgba,
                                    bool pixelated, const std::string& name) {
    RHI::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = RHI::Format::RGBA8_sRGB;
    desc.usage = RHI::TextureUsage::Sampled;
    desc.name = name;

    RHI::TexturePtr texture = device.CreateTexture(desc, rgba);
    if (!texture) return false;

    m_device = &device;
    m_texture = std::move(texture);   // the previous texture (hot reload) is released safely
    m_width = width;
    m_height = height;
    m_pixelated = pixelated;
    return true;
}

bool TextureAsset::Load(const std::filesystem::path& absolutePath) {
    if (!m_device) return false;

    std::ifstream file(absolutePath, std::ios::binary);
    if (!file) return false;
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    int w = 0, h = 0, channels = 0;
    unsigned char* pixels = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &channels, 4);
    if (!pixels) {
        SAGE_LOG_ERROR("Cannot decode image %s: %s", absolutePath.string().c_str(), stbi_failure_reason());
        return false;
    }

    const bool ok = CreateFromPixels(*m_device, static_cast<uint32_t>(w), static_cast<uint32_t>(h), pixels,
                                     m_pixelated, absolutePath.filename().string());
    stbi_image_free(pixels);
    return ok;   // on failure the previous texture stays in place
}