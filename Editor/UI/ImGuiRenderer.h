#pragma once

#include "RHI/RHI.h"

#include <SDL3/SDL.h>

#include <cstdint>

struct ImDrawData;
struct ImTextureData;

// ============================================================================
//  Dear ImGui (docking) on SDL3 + the RHI. Owned by Application.
//
//      ProcessEvent   every SDL event
//      BeginFrame     before any ImGui:: call (Application does this before the layers' OnUI)
//      EndFrame       after the layers' OnUI: ImGui::Render + draws into the backbuffer
//
//  Needs the ImGui 1.92+ texture system (ImGuiBackendFlags_RendererHasTextures).
// ============================================================================
class ImGuiRenderer {
public:
    ImGuiRenderer(SDL_Window* window, RHI::Device& device);
    ~ImGuiRenderer();

    ImGuiRenderer(const ImGuiRenderer&) = delete;
    ImGuiRenderer& operator=(const ImGuiRenderer&) = delete;

    bool IsValid() const { return m_valid; }

    void ProcessEvent(const SDL_Event& event);
    void BeginFrame();
    void EndFrame(RHI::CommandList* cmd);   // cmd == nullptr: finish the ImGui frame without drawing

    bool WantCaptureMouse() const;
    bool WantCaptureKeyboard() const;

private:
    struct FrameBuffers {
        RHI::BufferPtr vertex, index, uniform;
        uint64_t vertexCapacity = 0, indexCapacity = 0;
    };
    struct BackendTexture { RHI::TexturePtr texture; };

    void UpdateTexture(ImTextureData* tex);
    void Render(ImDrawData* data, RHI::CommandList* cmd);
    static void EnsureBuffer(RHI::Device& device, RHI::BufferPtr& buffer, uint64_t& capacity,
                             uint64_t needed, RHI::BufferUsage usage, const char* name);

    SDL_Window*  m_window;
    RHI::Device& m_device;
    bool         m_valid = false;

    RHI::ShaderPtr   m_shader;
    RHI::PipelinePtr m_pipeline;
    RHI::SamplerPtr  m_sampler;
    FrameBuffers     m_frames[RHI::kFramesInFlight];
};