#include "Renderer2D/Renderer2D.h"
#include "Core/Log.h"
#include "Profiler.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace {

constexpr uint32_t kMaxQuadsPerDraw = 16384;      // 16-bit indices: 4 vertices per quad
constexpr uint32_t kMaxCamerasPerFrame = 16;
constexpr uint32_t kCameraStride = 256;           // uniform buffer offsets must be 256-byte aligned
constexpr uint32_t kBytesPerVertex = 20;

uint32_t PackColor(const Sage::Vec4& c) {
    auto channel = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return channel(c.x) | (channel(c.y) << 8) | (channel(c.z) << 16) | (channel(c.w) << 24);
}

} // namespace

Renderer2D::Renderer2D(RHI::Device& device, uint32_t maxQuadsPerFrame)
    : m_device(device), m_maxQuads(maxQuadsPerFrame) {
    m_shader = device.CreateShader("Sprite");
    if (!m_shader) { SAGE_LOG_ERROR("Renderer2D: Sprite shader not found (did the shaders build?)"); return; }

    RHI::PipelineDesc pd;
    pd.name = "SpritePipeline";
    pd.shader = m_shader.get();
    pd.vertexBuffers = { { kBytesPerVertex, false } };
    pd.vertexAttributes = {
        { 0, RHI::Format::RG32_Float,  0,  0 },
        { 1, RHI::Format::RG32_Float,  8,  0 },
        { 2, RHI::Format::RGBA8_UNorm, 16, 0 },
    };
    pd.bindings = {
        { RHI::BindingType::UniformBuffer, 0, RHI::ShaderStage::Vertex   },
        { RHI::BindingType::Texture,       0, RHI::ShaderStage::Fragment },
        { RHI::BindingType::Sampler,       0, RHI::ShaderStage::Fragment },
    };
    pd.colorFormats = { device.GetBackbufferFormat() };
    pd.blend.enable = true;
    pd.blend.srcColor = RHI::BlendFactor::SrcAlpha;
    pd.blend.dstColor = RHI::BlendFactor::OneMinusSrcAlpha;
    pd.blend.srcAlpha = RHI::BlendFactor::One;
    pd.blend.dstAlpha = RHI::BlendFactor::OneMinusSrcAlpha;
    m_pipeline = device.CreatePipeline(pd);

    RHI::SamplerDesc sd;
    sd.addressU = sd.addressV = RHI::AddressMode::ClampToEdge;
    sd.minFilter = sd.magFilter = sd.mipFilter = RHI::Filter::Nearest;
    sd.name = "Sprite nearest";
    m_nearest = device.CreateSampler(sd);
    sd.minFilter = sd.magFilter = sd.mipFilter = RHI::Filter::Linear;
    sd.name = "Sprite linear";
    m_linear = device.CreateSampler(sd);

    const uint8_t white[4] = { 255, 255, 255, 255 };
    m_white.CreateFromPixels(device, 1, 1, white, true, "White");

    // Shared index buffer: (0 1 2, 2 3 0) per quad.
    std::vector<uint16_t> indices(static_cast<size_t>(kMaxQuadsPerDraw) * 6);
    for (uint32_t q = 0; q < kMaxQuadsPerDraw; ++q) {
        const uint16_t base = static_cast<uint16_t>(q * 4);
        uint16_t* i = &indices[static_cast<size_t>(q) * 6];
        i[0] = base; i[1] = base + 1; i[2] = base + 2; i[3] = base + 2; i[4] = base + 3; i[5] = base;
    }
    RHI::BufferDesc ib;
    ib.size = indices.size() * sizeof(uint16_t);
    ib.usage = RHI::BufferUsage::Index;
    ib.memory = RHI::MemoryType::Gpu;
    ib.name = "SpriteIndices";
    m_indexBuffer = device.CreateBuffer(ib, indices.data());

    for (uint32_t i = 0; i < RHI::kFramesInFlight; ++i) {
        RHI::BufferDesc vb;
        vb.size = static_cast<uint64_t>(m_maxQuads) * 4 * kBytesPerVertex;
        vb.usage = RHI::BufferUsage::Vertex;
        vb.memory = RHI::MemoryType::Upload;
        vb.name = "SpriteVertices" + std::to_string(i);
        m_vertexBuffers[i] = device.CreateBuffer(vb);

        RHI::BufferDesc cb;
        cb.size = static_cast<uint64_t>(kCameraStride) * kMaxCamerasPerFrame;
        cb.usage = RHI::BufferUsage::Uniform;
        cb.memory = RHI::MemoryType::Upload;
        cb.name = "SpriteCamera" + std::to_string(i);
        m_cameraBuffers[i] = device.CreateBuffer(cb);
    }

    m_quads.reserve(4096);
    m_valid = m_pipeline && m_nearest && m_linear && m_indexBuffer && m_white.GetTexture() &&
              m_vertexBuffers[0] && m_vertexBuffers[1] && m_cameraBuffers[0] && m_cameraBuffers[1];
    if (!m_valid) SAGE_LOG_ERROR("Renderer2D: failed to create GPU resources");
}

Renderer2D::~Renderer2D() = default;

void Renderer2D::BeginFrame() {
    m_stats = Renderer2DStats{};
    m_stats.vertexCapacity = m_maxQuads * 4;
    m_frameSlot = m_device.GetFrameIndex();
    m_vertexCursor = 0;
    m_cameraSlot = 0;
    m_quadsThisFrame = 0;
    m_lastTexture = nullptr;
    m_lastSampler = nullptr;
}

void Renderer2D::Begin(RHI::CommandList& cmd, const Sage::Camera2D& camera, float viewportWidth, float viewportHeight) {
    m_cmd = &cmd;
    m_camera = camera;
    m_viewportWidth = std::max(viewportWidth, 1.0f);
    m_viewportHeight = std::max(viewportHeight, 1.0f);
    m_bounds = camera.VisibleBounds(m_viewportWidth / m_viewportHeight);
    m_quads.clear();
    m_needsSort = false;
}

bool Renderer2D::IsVisible(Sage::Vec2 center, float radius) const {
    return center.x + radius >= m_bounds.min.x && center.x - radius <= m_bounds.max.x &&
           center.y + radius >= m_bounds.min.y && center.y - radius <= m_bounds.max.y;
}

void Renderer2D::Submit(RHI::Texture* texture, RHI::Sampler* sampler, Sage::Vec2 center, Sage::Vec2 size, float rotation,
                        const Sage::Vec4& uv, const Sage::Vec4& color, int layer, bool flipX, bool flipY) {
    if (!m_cmd) return;

    const float radius = 0.5f * std::sqrt(size.x * size.x + size.y * size.y);
    if (!IsVisible(center, radius)) { ++m_stats.spritesCulled; return; }
    if (m_quadsThisFrame + m_quads.size() >= m_maxQuads) { ++m_stats.droppedQuads; return; }

    float u0 = uv.x, v0 = uv.y, u1 = uv.z, v1 = uv.w;
    if (flipX) std::swap(u0, u1);
    if (flipY) std::swap(v0, v1);

    const float hx = size.x * 0.5f, hy = size.y * 0.5f;
    const float c = std::cos(rotation), s = std::sin(rotation);
    const uint32_t packed = PackColor(color);

    // top-left, top-right, bottom-right, bottom-left
    const float lx[4] = { -hx,  hx, hx, -hx };
    const float ly[4] = {  hy,  hy, -hy, -hy };
    const float us[4] = { u0, u1, u1, u0 };
    const float vs[4] = { v0, v0, v1, v1 };

    QuadEntry q;
    q.texture = texture;
    q.sampler = sampler;
    q.layer = layer;
    for (int i = 0; i < 4; ++i) {
        q.v[i] = { center.x + c * lx[i] - s * ly[i], center.y + s * lx[i] + c * ly[i], us[i], vs[i], packed };
    }
    if (!m_quads.empty() && m_quads.back().layer != layer) m_needsSort = true;
    m_quads.push_back(q);
}

void Renderer2D::DrawSprite(TextureAsset* texture, Sage::Vec2 center, Sage::Vec2 size, float rotation, const Sage::Vec4& uv,
                            const Sage::Vec4& color, int layer, bool flipX, bool flipY) {
    if (!m_valid) return;
    const bool useTexture = texture && texture->GetTexture();
    RHI::Texture* t = useTexture ? texture->GetTexture() : m_white.GetTexture();
    const bool pixelated = useTexture ? texture->IsPixelated() : true;
    Submit(t, pixelated ? m_nearest.get() : m_linear.get(), center, size, rotation, uv, color, layer, flipX, flipY);
}

void Renderer2D::DrawQuad(Sage::Vec2 center, Sage::Vec2 size, float rotation, const Sage::Vec4& color, int layer) {
    DrawSprite(nullptr, center, size, rotation, Sage::Vec4(0, 0, 1, 1), color, layer);
}

void Renderer2D::DrawLine(Sage::Vec2 a, Sage::Vec2 b, float thickness, const Sage::Vec4& color, int layer) {
    const Sage::Vec2 d = b - a;
    const float length = std::sqrt(d.x * d.x + d.y * d.y);
    DrawQuad((a + b) * 0.5f, Sage::Vec2(length, thickness), std::atan2(d.y, d.x), color, layer);
}

void Renderer2D::DrawRect(Sage::Vec2 center, Sage::Vec2 size, float rotation, float thickness, const Sage::Vec4& color, int layer) {
    const float hx = size.x * 0.5f, hy = size.y * 0.5f;
    const float c = std::cos(rotation), s = std::sin(rotation);
    auto corner = [&](float x, float y) { return Sage::Vec2(center.x + c * x - s * y, center.y + s * x + c * y); };
    const Sage::Vec2 p[4] = { corner(-hx, hy), corner(hx, hy), corner(hx, -hy), corner(-hx, -hy) };
    for (int i = 0; i < 4; ++i) DrawLine(p[i], p[(i + 1) % 4], thickness, color, layer);
}

void Renderer2D::DrawText(const Font& font, std::string_view text, Sage::Vec2 topLeft, float height,
                          const Sage::Vec4& color, int layer) {
    if (!m_valid || !font.IsLoaded()) return;

    const float scale = height / font.PixelHeight();
    Sage::Vec2 pen(topLeft.x, topLeft.y - font.Ascent() * scale);   // baseline

    for (const char ch : text) {
        if (ch == '\n') { pen.x = topLeft.x; pen.y -= font.LineHeight() * scale; continue; }
        const Font::Glyph& g = font.GetGlyph(ch);
        if (g.width > 0.0f && ch != ' ') {
            const float left = pen.x + g.xoff * scale;
            const float top = pen.y - g.yoff * scale;
            const Sage::Vec2 size(g.width * scale, g.height * scale);
            DrawSprite(font.GetTexture(), Sage::Vec2(left + size.x * 0.5f, top - size.y * 0.5f), size, 0.0f,
                       Sage::Vec4(g.u0, g.v0, g.u1, g.v1), color, layer);
            ++m_stats.glyphs;
        }
        pen.x += g.advance * scale;
    }
}

void Renderer2D::DrawTilemap(const Sage::TilemapData& map, TextureAsset& atlas, int atlasColumns, int atlasRows,
                             Sage::Vec2 origin, float tileSize, int layer) {
    if (!m_valid || map.width <= 0 || map.height <= 0 || atlasColumns <= 0 || atlasRows <= 0) return;
    m_stats.tilesInMaps += static_cast<uint32_t>(map.width) * static_cast<uint32_t>(map.height);

    // Visible tile range. A tile at grid (x, y from the top) spans world x in [x, x+1] * size and
    // y in [map.height-1-y, map.height-y] * size.
    const int x0 = std::max(0, static_cast<int>(std::floor((m_bounds.min.x - origin.x) / tileSize)));
    const int x1 = std::min(map.width - 1, static_cast<int>(std::ceil((m_bounds.max.x - origin.x) / tileSize)));
    const int bottom = static_cast<int>(std::floor((m_bounds.min.y - origin.y) / tileSize));
    const int top = static_cast<int>(std::ceil((m_bounds.max.y - origin.y) / tileSize));
    const int y0 = std::max(0, map.height - 1 - top);
    const int y1 = std::min(map.height - 1, map.height - 1 - bottom);

    const float insetU = atlas.Width() ? 0.5f / static_cast<float>(atlas.Width()) : 0.0f;
    const float insetV = atlas.Height() ? 0.5f / static_cast<float>(atlas.Height()) : 0.0f;
    const Sage::Vec4 white(1, 1, 1, 1);
    const float drawSize = tileSize * 1.002f;   // tiny overlap hides sub-pixel seams between neighbours

    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const uint16_t id = map.At(x, y);
            if (id == 0) continue;
            const int col = id % atlasColumns, row = id / atlasColumns;
            const Sage::Vec4 uv(static_cast<float>(col) / atlasColumns + insetU, static_cast<float>(row) / atlasRows + insetV,
                                static_cast<float>(col + 1) / atlasColumns - insetU, static_cast<float>(row + 1) / atlasRows - insetV);
            const Sage::Vec2 center = map.TileCenter(x, y, tileSize) + origin;
            DrawSprite(&atlas, center, Sage::Vec2(drawSize, drawSize), 0.0f, uv, white, layer);
            ++m_stats.tilesDrawn;
        }
    }
}

void Renderer2D::End() {
    if (!m_valid || !m_cmd) return;
    SAGE_ZONE();
    const auto t0 = std::chrono::steady_clock::now();

    const size_t quadCount = m_quads.size();
    if (quadCount > 0 && m_cameraSlot < kMaxCamerasPerFrame) {
        if (m_needsSort) {
            std::stable_sort(m_quads.begin(), m_quads.end(),
                             [](const QuadEntry& a, const QuadEntry& b) { return a.layer < b.layer; });
        }

        // upload all vertices of this Begin/End at once
        m_scratch.resize(quadCount * 4);
        for (size_t i = 0; i < quadCount; ++i)
            for (int k = 0; k < 4; ++k) m_scratch[i * 4 + k] = m_quads[i].v[k];
        RHI::Buffer& vb = *m_vertexBuffers[m_frameSlot];
        vb.Write(m_scratch.data(), m_scratch.size() * sizeof(SpriteVertex),
                 static_cast<uint64_t>(m_vertexCursor) * sizeof(SpriteVertex));

        CameraParams params{};
        m_camera.GetAffine(m_viewportWidth / m_viewportHeight, params.row0, params.row1);
        const uint64_t cameraOffset = static_cast<uint64_t>(m_cameraSlot) * kCameraStride;
        m_cameraBuffers[m_frameSlot]->Write(&params, sizeof(params), cameraOffset);
        ++m_cameraSlot;

        m_cmd->SetPipeline(m_pipeline.get());
        m_cmd->SetVertexBuffer(0, &vb);
        m_cmd->SetIndexBuffer(m_indexBuffer.get(), RHI::IndexType::UInt16);
        m_cmd->SetUniformBuffer(0, m_cameraBuffers[m_frameSlot].get(), cameraOffset, sizeof(CameraParams));

        // one draw call per run of quads that share a texture + sampler
        size_t i = 0;
        while (i < quadCount) {
            const QuadEntry& first = m_quads[i];
            size_t j = i + 1;
            while (j < quadCount && (j - i) < kMaxQuadsPerDraw &&
                   m_quads[j].texture == first.texture && m_quads[j].sampler == first.sampler) ++j;

            if (first.texture != m_lastTexture || first.sampler != m_lastSampler) {
                if (m_lastTexture) ++m_stats.textureSwitches;
                m_lastTexture = first.texture;
                m_lastSampler = first.sampler;
            }
            m_cmd->SetTexture(0, first.texture);
            m_cmd->SetSampler(0, first.sampler);
            m_cmd->DrawIndexed(static_cast<uint32_t>((j - i) * 6), 1, 0, static_cast<int32_t>(m_vertexCursor + i * 4));
            ++m_stats.drawCalls;
            i = j;
        }

        m_vertexCursor += static_cast<uint32_t>(quadCount * 4);
        m_quadsThisFrame += static_cast<uint32_t>(quadCount);
        m_stats.quads += static_cast<uint32_t>(quadCount);
        m_stats.vertices += static_cast<uint32_t>(quadCount * 4);
    } else if (quadCount > 0) {
        m_stats.droppedQuads += static_cast<uint32_t>(quadCount);   // more than 16 Begin/End pairs in one frame
    }

    m_quads.clear();
    m_needsSort = false;
    m_cmd = nullptr;
    m_stats.submitMs += std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();

    SAGE_PLOT("2D draw calls", m_stats.drawCalls);
    SAGE_PLOT("2D quads", m_stats.quads);
}