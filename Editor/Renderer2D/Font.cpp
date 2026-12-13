#include "Renderer2D/Font.h"
#include "Core/Log.h"

#include <stb_truetype.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <vector>

bool Font::Load(RHI::Device& device, const std::filesystem::path& ttfPath, float pixelHeight) {
    std::ifstream file(ttfPath, std::ios::binary);
    if (!file) {
        SAGE_LOG_ERROR("Font: cannot open %s", ttfPath.string().c_str());
        return false;
    }
    const std::vector<unsigned char> ttf((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0))) {
        SAGE_LOG_ERROR("Font: %s is not a valid TrueType file", ttfPath.string().c_str());
        return false;
    }

    const float scale = stbtt_ScaleForPixelHeight(&info, pixelHeight);
    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);

    // Bake into the smallest atlas that fits.
    std::vector<stbtt_bakedchar> baked(kGlyphCount);
    std::vector<unsigned char> alpha;
    int size = 0;
    for (const int candidate : { 256, 512, 1024, 2048 }) {
        alpha.assign(static_cast<size_t>(candidate) * candidate, 0);
        if (stbtt_BakeFontBitmap(ttf.data(), 0, pixelHeight, alpha.data(), candidate, candidate,
                                 kFirstChar, kGlyphCount, baked.data()) > 0) {
            size = candidate;
            break;
        }
    }
    if (size == 0) {
        SAGE_LOG_ERROR("Font: %s at %.0f px does not fit in a 2048x2048 atlas", ttfPath.string().c_str(), pixelHeight);
        return false;
    }

    // White RGBA with the glyph coverage in alpha: the sprite shader tints it with the text color.
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4, 255);
    for (size_t i = 0; i < alpha.size(); ++i) rgba[i * 4 + 3] = alpha[i];

    auto texture = std::make_shared<TextureAsset>(&device);
    if (!texture->CreateFromPixels(device, static_cast<uint32_t>(size), static_cast<uint32_t>(size), rgba.data(),
                                   /*pixelated=*/false, ttfPath.filename().string() + " atlas"))
        return false;

    const float inv = 1.0f / static_cast<float>(size);
    for (int i = 0; i < kGlyphCount; ++i) {
        const stbtt_bakedchar& b = baked[static_cast<size_t>(i)];
        Glyph& g = m_glyphs[i];
        g.u0 = b.x0 * inv;  g.v0 = b.y0 * inv;
        g.u1 = b.x1 * inv;  g.v1 = b.y1 * inv;
        g.xoff = b.xoff;    g.yoff = b.yoff;
        g.width = static_cast<float>(b.x1 - b.x0);
        g.height = static_cast<float>(b.y1 - b.y0);
        g.advance = b.xadvance;
    }

    m_texture = std::move(texture);
    m_pixelHeight = pixelHeight;
    m_ascent = static_cast<float>(ascent) * scale;
    m_lineHeight = static_cast<float>(ascent - descent + lineGap) * scale;
    SAGE_LOG_INFO("Font: %s baked at %.0f px into a %dx%d atlas", ttfPath.filename().string().c_str(), pixelHeight, size, size);
    return true;
}

const Font::Glyph& Font::GetGlyph(char c) const {
    int index = static_cast<unsigned char>(c) - kFirstChar;
    if (index < 0 || index >= kGlyphCount) index = '?' - kFirstChar;
    return m_glyphs[index];
}

Sage::Vec2 Font::Measure(std::string_view text, float height) const {
    const float scale = height / m_pixelHeight;
    float lineWidth = 0.0f, maxWidth = 0.0f;
    int lines = 1;
    for (const char c : text) {
        if (c == '\n') { maxWidth = std::max(maxWidth, lineWidth); lineWidth = 0.0f; ++lines; continue; }
        lineWidth += GetGlyph(c).advance * scale;
    }
    maxWidth = std::max(maxWidth, lineWidth);
    return Sage::Vec2(maxWidth, static_cast<float>(lines) * m_lineHeight * scale);
}