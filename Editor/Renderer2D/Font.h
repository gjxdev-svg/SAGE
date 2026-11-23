#pragma once

#include "Core/Math.h"
#include "Renderer2D/TextureAsset.h"
#include "RHI/RHI.h"

#include <filesystem>
#include <memory>
#include <string_view>

// TrueType font baked into a glyph atlas (ASCII 32..126) with stb_truetype. The atlas is one GPU texture, so a
// whole line of text is a single batch. Sizes in glyph metrics are pixels at the bake size.
class Font {
public:
    struct Glyph {
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;     // atlas rectangle
        float xoff = 0, yoff = 0;                  // quad offset from the pen position on the baseline (y points down)
        float width = 0, height = 0;               // quad size
        float advance = 0;
    };

    static constexpr int kFirstChar = 32;
    static constexpr int kGlyphCount = 95;

    bool Load(RHI::Device& device, const std::filesystem::path& ttfPath, float pixelHeight = 48.0f);
    bool IsLoaded() const { return m_texture != nullptr; }

    const Glyph& GetGlyph(char c) const;   // '?' for anything outside the atlas
    TextureAsset* GetTexture() const { return m_texture.get(); }
    float PixelHeight() const { return m_pixelHeight; }
    float Ascent() const { return m_ascent; }
    float LineHeight() const { return m_lineHeight; }

    // Size of 'text' (multi-line aware) when drawn with the given line height.
    Sage::Vec2 Measure(std::string_view text, float height) const;

private:
    Glyph m_glyphs[kGlyphCount];
    std::shared_ptr<TextureAsset> m_texture;
    float m_pixelHeight = 48.0f;
    float m_ascent = 0.0f;
    float m_lineHeight = 0.0f;
};