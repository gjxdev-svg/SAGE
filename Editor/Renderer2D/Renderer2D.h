#pragma once

#include "Core/Math.h"
#include "Renderer2D/Font.h"
#include "Renderer2D/TextureAsset.h"
#include "RHI/RHI.h"
#include "Scene/Camera2D.h"
#include "Scene/Tilemap.h"

#include <cstdint>
#include <string_view>
#include <vector>

struct Renderer2DStats {
    uint32_t drawCalls = 0;        // GPU draw calls issued
    uint32_t quads = 0;            // quads that reached the GPU
    uint32_t vertices = 0;
    uint32_t textureSwitches = 0;  // batch boundaries caused by a texture / sampler change
    uint32_t spritesCulled = 0;    // rejected because they were outside the camera
    uint32_t tilesDrawn = 0;
    uint32_t tilesInMaps = 0;      // total tiles of the maps drawn (so drawn / total shows the culling)
    uint32_t glyphs = 0;
    uint32_t droppedQuads = 0;     // did not fit in the per-frame vertex buffer
    uint32_t vertexCapacity = 0;
    float    submitMs = 0.0f;      // CPU time spent sorting, uploading and recording draws
};

// ============================================================================
//  Renderer2D: batches quads into as few draw calls as possible.
//
//      renderer.BeginFrame();                         // once per frame
//      cmd->BeginRenderPass(...);
//      renderer.Begin(*cmd, camera, width, height);   // world camera
//        renderer.DrawSprite(...); renderer.DrawTilemap(...); renderer.DrawText(...);
//      renderer.End();                                // sorts by layer, uploads, draws
//      renderer.Begin(*cmd, hudCamera, width, height); // as many Begin/End pairs per frame as needed (up to 16)
//        ...
//      renderer.End();
//      cmd->EndRenderPass();
//
//  Quads are drawn in layer order (stable: equal layers keep submission order); consecutive quads that share a
//  texture become one draw call. Everything outside the camera is skipped on the CPU.
//  Colors are sRGB values (like web colors), straight alpha.
// ============================================================================
class Renderer2D {
public:
    explicit Renderer2D(RHI::Device& device, uint32_t maxQuadsPerFrame = 40000);
    ~Renderer2D();

    Renderer2D(const Renderer2D&) = delete;
    Renderer2D& operator=(const Renderer2D&) = delete;

    bool IsValid() const { return m_valid; }

    void BeginFrame();
    void Begin(RHI::CommandList& cmd, const Sage::Camera2D& camera, float viewportWidth, float viewportHeight);
    void End();

    // uv = (u0, v0, u1, v1), v0 is the top row of the texture. texture == nullptr draws a solid color.
    void DrawSprite(TextureAsset* texture, Sage::Vec2 center, Sage::Vec2 size, float rotation, const Sage::Vec4& uv,
                    const Sage::Vec4& color, int layer = 0, bool flipX = false, bool flipY = false);
    void DrawQuad(Sage::Vec2 center, Sage::Vec2 size, float rotation, const Sage::Vec4& color, int layer = 0);
    void DrawLine(Sage::Vec2 a, Sage::Vec2 b, float thickness, const Sage::Vec4& color, int layer = 0);
    void DrawRect(Sage::Vec2 center, Sage::Vec2 size, float rotation, float thickness, const Sage::Vec4& color, int layer = 0);

    // topLeft = top-left corner of the text block, height = line height in world units (pixels for the HUD camera).
    void DrawText(const Font& font, std::string_view text, Sage::Vec2 topLeft, float height, const Sage::Vec4& color, int layer = 0);

    // Draws only the tiles inside the camera. Tile id N is cell N of an atlasColumns x atlasRows atlas (cell 0 = empty).
    void DrawTilemap(const Sage::TilemapData& map, TextureAsset& atlas, int atlasColumns, int atlasRows,
                     Sage::Vec2 origin, float tileSize, int layer = 0);

    bool IsVisible(Sage::Vec2 center, float radius) const;

    const Renderer2DStats& GetStats() const { return m_stats; }

private:
    struct SpriteVertex { float x, y, u, v; uint32_t color; };   // 20 bytes
    struct QuadEntry {
        RHI::Texture* texture;
        RHI::Sampler* sampler;
        int           layer;
        SpriteVertex  v[4];
    };
    struct CameraParams { float row0[4]; float row1[4]; };       // 32 bytes, see Camera2D::GetAffine

    void Submit(RHI::Texture* texture, RHI::Sampler* sampler, Sage::Vec2 center, Sage::Vec2 size, float rotation,
                const Sage::Vec4& uv, const Sage::Vec4& color, int layer, bool flipX, bool flipY);

    RHI::Device& m_device;
    bool m_valid = false;

    RHI::ShaderPtr   m_shader;
    RHI::PipelinePtr m_pipeline;
    RHI::SamplerPtr  m_nearest, m_linear;
    RHI::BufferPtr   m_indexBuffer;
    RHI::BufferPtr   m_vertexBuffers[RHI::kFramesInFlight];
    RHI::BufferPtr   m_cameraBuffers[RHI::kFramesInFlight];
    TextureAsset     m_white;

    uint32_t m_maxQuads;
    uint32_t m_frameSlot = 0;
    uint32_t m_vertexCursor = 0;        // vertices already written this frame
    uint32_t m_cameraSlot = 0;          // Begin() calls this frame
    uint32_t m_quadsThisFrame = 0;

    RHI::CommandList*    m_cmd = nullptr;
    Sage::Camera2D       m_camera;
    Sage::Camera2D::Bounds m_bounds{};
    float                m_viewportWidth = 1, m_viewportHeight = 1;
    std::vector<QuadEntry>    m_quads;
    std::vector<SpriteVertex> m_scratch;
    bool                 m_needsSort = false;
    RHI::Texture*        m_lastTexture = nullptr;
    RHI::Sampler*        m_lastSampler = nullptr;
    Renderer2DStats      m_stats;
};