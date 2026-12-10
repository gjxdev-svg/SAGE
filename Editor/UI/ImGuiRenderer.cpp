#include "UI/InfiniteDrag.h"
#include "UI/ImGuiRenderer.h"
#include "Profiler.h"

#include "imgui.h"
#include "imgui_internal.h"   // TeleportMousePos
#include "imgui_impl_sdl3.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {
struct Params { float scale[2]; float translate[2]; };   // matches Params in ImGui.slang
}

// A flat dark look: grey panels, thin borders, a blue accent, slightly rounded controls.
static void ApplyEditorTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 0.0f;   st.ChildRounding = 2.0f;   st.FrameRounding = 3.0f;  st.PopupRounding = 3.0f;
    st.ScrollbarRounding = 6.0f; st.GrabRounding = 3.0f;   st.TabRounding = 3.0f;
    st.WindowBorderSize = 1.0f; st.FrameBorderSize = 0.0f; st.PopupBorderSize = 1.0f;
    st.WindowPadding = ImVec2(8, 6); st.FramePadding = ImVec2(6, 3); st.ItemSpacing = ImVec2(8, 4);
    st.ScrollbarSize = 13.0f;   st.TabBarBorderSize = 1.0f; st.SeparatorTextBorderSize = 1.0f;

    auto C = [](float r, float g, float b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); };
    const ImVec4 panel = C(56, 56, 56), dark = C(40, 40, 40), darker = C(33, 33, 33), field = C(42, 42, 42), border = C(24, 24, 24);
    const ImVec4 hover = C(76, 76, 76), active = C(92, 92, 92), accent = C(44, 93, 135), accentHi = C(58, 121, 173);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = C(210, 210, 210);         c[ImGuiCol_TextDisabled] = C(128, 128, 128);
    c[ImGuiCol_WindowBg] = panel;                 c[ImGuiCol_ChildBg] = dark;           c[ImGuiCol_PopupBg] = C(46, 46, 46);
    c[ImGuiCol_Border] = border;                  c[ImGuiCol_BorderShadow] = C(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = field;                  c[ImGuiCol_FrameBgHovered] = C(52, 52, 52);  c[ImGuiCol_FrameBgActive] = C(62, 62, 62);
    c[ImGuiCol_TitleBg] = darker;                 c[ImGuiCol_TitleBgActive] = darker;   c[ImGuiCol_TitleBgCollapsed] = darker;
    c[ImGuiCol_MenuBarBg] = C(36, 36, 36);
    c[ImGuiCol_ScrollbarBg] = C(36, 36, 36);      c[ImGuiCol_ScrollbarGrab] = C(80, 80, 80);
    c[ImGuiCol_ScrollbarGrabHovered] = C(100, 100, 100); c[ImGuiCol_ScrollbarGrabActive] = C(120, 120, 120);
    c[ImGuiCol_CheckMark] = accentHi;             c[ImGuiCol_SliderGrab] = accentHi;    c[ImGuiCol_SliderGrabActive] = C(80, 150, 205);
    c[ImGuiCol_Button] = C(78, 78, 78);           c[ImGuiCol_ButtonHovered] = hover;    c[ImGuiCol_ButtonActive] = active;
    c[ImGuiCol_Header] = accent;                  c[ImGuiCol_HeaderHovered] = C(72, 72, 72); c[ImGuiCol_HeaderActive] = accentHi;
    c[ImGuiCol_Separator] = border;               c[ImGuiCol_SeparatorHovered] = accentHi; c[ImGuiCol_SeparatorActive] = accentHi;
    c[ImGuiCol_ResizeGrip] = C(0, 0, 0, 0);       c[ImGuiCol_ResizeGripHovered] = accent; c[ImGuiCol_ResizeGripActive] = accentHi;
    c[ImGuiCol_Tab] = darker;                     c[ImGuiCol_TabHovered] = C(70, 70, 70);
    c[ImGuiCol_TabSelected] = panel;              c[ImGuiCol_TabSelectedOverline] = accentHi;
    c[ImGuiCol_TabDimmed] = darker;               c[ImGuiCol_TabDimmedSelected] = C(48, 48, 48); c[ImGuiCol_TabDimmedSelectedOverline] = C(0, 0, 0, 0);
    c[ImGuiCol_DockingPreview] = C(44, 93, 135, 180); c[ImGuiCol_DockingEmptyBg] = darker;
    c[ImGuiCol_TextSelectedBg] = C(44, 93, 135, 150); c[ImGuiCol_DragDropTarget] = accentHi;
    c[ImGuiCol_NavCursor] = accentHi;
    c[ImGuiCol_TableHeaderBg] = dark;             c[ImGuiCol_TableBorderStrong] = border; c[ImGuiCol_TableBorderLight] = C(30, 30, 30);
}

ImGuiRenderer::ImGuiRenderer(SDL_Window* window, RHI::Device& device) : m_device(device) {
    // ---- RHI resources first, so a failure leaves ImGui untouched ----------------------------
    m_shader = device.CreateShader("ImGui");
    if (!m_shader) { SDL_Log("ImGui: ImGui.spv/.metallib not found (did the shaders build?)"); return; }

    RHI::PipelineDesc pd;
    pd.name   = "ImGuiPipeline";
    pd.shader = m_shader.get();
    pd.vertexBuffers    = { { sizeof(ImDrawVert), false } };
    pd.vertexAttributes = {
        { 0, RHI::Format::RG32_Float,   uint32_t(offsetof(ImDrawVert, pos)), 0 },
        { 1, RHI::Format::RG32_Float,   uint32_t(offsetof(ImDrawVert, uv)),  0 },
        { 2, RHI::Format::RGBA8_UNorm,  uint32_t(offsetof(ImDrawVert, col)), 0 },
    };
    pd.bindings = {
        { RHI::BindingType::UniformBuffer, 0, RHI::ShaderStage::Vertex   },
        { RHI::BindingType::Texture,       0, RHI::ShaderStage::Fragment },
        { RHI::BindingType::Sampler,       0, RHI::ShaderStage::Fragment },
    };
    pd.colorFormats = { device.GetBackbufferFormat() };
    pd.blend.enable   = true;
    pd.blend.srcColor = RHI::BlendFactor::SrcAlpha;
    pd.blend.dstColor = RHI::BlendFactor::OneMinusSrcAlpha;
    pd.blend.srcAlpha = RHI::BlendFactor::One;
    pd.blend.dstAlpha = RHI::BlendFactor::OneMinusSrcAlpha;
    m_pipeline = device.CreatePipeline(pd);

    RHI::SamplerDesc sd;
    sd.addressU = sd.addressV = RHI::AddressMode::ClampToEdge;
    sd.name = "ImGuiSampler";
    m_sampler = device.CreateSampler(sd);

    if (!m_pipeline || !m_sampler) return;

    for (uint32_t i = 0; i < RHI::kFramesInFlight; ++i) {
        RHI::BufferDesc ub;
        ub.size = sizeof(Params);
        ub.usage = RHI::BufferUsage::Uniform;
        ub.memory = RHI::MemoryType::Upload;
        ub.name = "ImGuiParams" + std::to_string(i);
        m_frames[i].uniform = device.CreateBuffer(ub);
        if (!m_frames[i].uniform) return;
    }

    // ---- ImGui ------------------------------------------------------------------------------
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    io.ConfigDragClickToInputText = true;   // one click on a number field types in it (everything selected); drag still scrubs
    io.BackendRendererName = "sage_rhi";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;

    ApplyEditorTheme();
    const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (scale > 0.0f) {
        ImGui::GetStyle().ScaleAllSizes(scale);
        ImGui::GetStyle().FontScaleDpi = scale;
    }

    ImGui_ImplSDL3_InitForOther(window);
    m_valid = true;
}

ImGuiRenderer::~ImGuiRenderer() {
    if (!m_valid) return;

    for (ImTextureData* tex : ImGui::GetPlatformIO().Textures) {
        if (tex->BackendUserData) {
            delete static_cast<BackendTexture*>(tex->BackendUserData);
            tex->BackendUserData = nullptr;
        }
    }
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

void ImGuiRenderer::ProcessEvent(const SDL_Event& event) {
    if (m_valid) ImGui_ImplSDL3_ProcessEvent(&event);
}

void ImGuiRenderer::BeginFrame() {
    if (!m_valid) return;
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    // Infinite drag: a number field or the Scene view was being dragged last frame and the pointer is at the window edge,
    // so it jumps to the other side. TeleportMousePos moves ImGui's pointer too, so the drag does not see a jump.
    if (Sage::InfiniteDrag::g_requested) {
        ImGuiIO& io = ImGui::GetIO();
        const bool down = io.MouseDown[0] || io.MouseDown[1] || io.MouseDown[2];
        if (down && !io.WantTextInput) {
            ImVec2 p = io.MousePos;
            const ImVec2 size = io.DisplaySize;
            const float edge = 1.0f, inset = 4.0f;
            bool wrapped = false;
            if (p.x <= edge)                { p.x = size.x - inset; wrapped = true; }
            else if (p.x >= size.x - edge)  { p.x = inset;          wrapped = true; }
            if (p.y <= edge)                { p.y = size.y - inset; wrapped = true; }
            else if (p.y >= size.y - edge)  { p.y = inset;          wrapped = true; }
            if (wrapped) ImGui::TeleportMousePos(p);
        }
    }
    Sage::InfiniteDrag::g_requested = false;
}

void ImGuiRenderer::EndFrame(RHI::CommandList* cmd) {
    if (!m_valid) return;
    SAGE_ZONE_N("ImGui render");

    ImGui::Render();
    ImDrawData* data = ImGui::GetDrawData();
    if (!data) return;

    if (data->Textures) {
        for (ImTextureData* tex : *data->Textures) {
            if (tex->Status != ImTextureStatus_OK) UpdateTexture(tex);
        }
    }
    if (cmd) Render(data, cmd);
}

bool ImGuiRenderer::WantCaptureMouse() const    { return m_valid && ImGui::GetIO().WantCaptureMouse; }
bool ImGuiRenderer::WantCaptureKeyboard() const { return m_valid && ImGui::GetIO().WantCaptureKeyboard; }

// ----------------------------------------------------------------------------
//  Textures (font atlas etc.): rebuilt from ImGui's CPU copy whenever it changes
// ----------------------------------------------------------------------------
void ImGuiRenderer::UpdateTexture(ImTextureData* tex) {
    if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates) {
        const uint32_t w = uint32_t(tex->Width), h = uint32_t(tex->Height);

        std::vector<uint8_t> expanded;
        const void* pixels = tex->Pixels;
        if (tex->Format == ImTextureFormat_Alpha8) {   // expand to white RGBA with the alpha mask
            expanded.resize(size_t(w) * h * 4);
            for (size_t i = 0; i < size_t(w) * h; ++i) {
                expanded[i * 4 + 0] = expanded[i * 4 + 1] = expanded[i * 4 + 2] = 255;
                expanded[i * 4 + 3] = tex->Pixels[i];
            }
            pixels = expanded.data();
        }

        RHI::TextureDesc td;
        td.width = w; td.height = h;
        td.format = RHI::Format::RGBA8_UNorm;
        td.usage  = RHI::TextureUsage::Sampled;
        td.name   = "ImGuiTexture" + std::to_string(tex->UniqueID);

        auto* bt = static_cast<BackendTexture*>(tex->BackendUserData);
        if (!bt) { bt = new BackendTexture(); tex->BackendUserData = bt; }
        bt->texture = m_device.CreateTexture(td, pixels);   // the previous texture (if any) is released here
        if (!bt->texture) { SDL_Log("ImGui: failed to create texture %d", tex->UniqueID); return; }

        tex->SetTexID(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(bt->texture.get())));
        tex->SetStatus(ImTextureStatus_OK);
    } else if (tex->Status == ImTextureStatus_WantDestroy && tex->UnusedFrames >= int(RHI::kFramesInFlight)) {
        delete static_cast<BackendTexture*>(tex->BackendUserData);
        tex->BackendUserData = nullptr;
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
}

// ----------------------------------------------------------------------------
//  Drawing
// ----------------------------------------------------------------------------
void ImGuiRenderer::EnsureBuffer(RHI::Device& device, RHI::BufferPtr& buffer, uint64_t& capacity,
                                 uint64_t needed, RHI::BufferUsage usage, const char* name) {
    if (buffer && needed <= capacity) return;
    capacity = std::max<uint64_t>(needed + needed / 2, 64 * 1024);
    RHI::BufferDesc bd;
    bd.size = capacity;
    bd.usage = usage;
    bd.memory = RHI::MemoryType::Upload;
    bd.name = name;
    buffer = device.CreateBuffer(bd);   // the old buffer is released safely (in-flight frames keep it alive)
}

void ImGuiRenderer::Render(ImDrawData* data, RHI::CommandList* cmd) {
    const int fbWidth  = int(data->DisplaySize.x * data->FramebufferScale.x);
    const int fbHeight = int(data->DisplaySize.y * data->FramebufferScale.y);
    if (fbWidth <= 0 || fbHeight <= 0 || data->TotalVtxCount == 0) return;

    FrameBuffers& f = m_frames[m_device.GetFrameIndex()];
    EnsureBuffer(m_device, f.vertex, f.vertexCapacity, uint64_t(data->TotalVtxCount) * sizeof(ImDrawVert),
                 RHI::BufferUsage::Vertex, "ImGuiVertices");
    EnsureBuffer(m_device, f.index, f.indexCapacity, uint64_t(data->TotalIdxCount) * sizeof(ImDrawIdx),
                 RHI::BufferUsage::Index, "ImGuiIndices");
    if (!f.vertex || !f.index) return;

    uint64_t vOffset = 0, iOffset = 0;
    for (int n = 0; n < data->CmdListsCount; ++n) {
        const ImDrawList* list = data->CmdLists[n];
        const uint64_t vBytes = uint64_t(list->VtxBuffer.Size) * sizeof(ImDrawVert);
        const uint64_t iBytes = uint64_t(list->IdxBuffer.Size) * sizeof(ImDrawIdx);
        f.vertex->Write(list->VtxBuffer.Data, vBytes, vOffset);
        f.index->Write(list->IdxBuffer.Data, iBytes, iOffset);
        vOffset += vBytes;
        iOffset += iBytes;
    }

    // Orthographic projection into Y-up clip space
    const float L = data->DisplayPos.x, R = data->DisplayPos.x + data->DisplaySize.x;
    const float T = data->DisplayPos.y, B = data->DisplayPos.y + data->DisplaySize.y;
    Params params;
    params.scale[0] = 2.0f / (R - L);
    params.scale[1] = -2.0f / (B - T);
    params.translate[0] = -1.0f - L * params.scale[0];
    params.translate[1] = 1.0f - T * params.scale[1];
    f.uniform->Write(&params, sizeof(params));

    RHI::RenderPassDesc pass;
    pass.colorCount = 1;
    pass.colors[0].texture = m_device.GetBackbuffer();
    pass.colors[0].loadOp  = RHI::LoadOp::Load;   // draw on top of the world
    cmd->BeginRenderPass(pass);

    cmd->SetViewport({ 0.0f, 0.0f, float(fbWidth), float(fbHeight), 0.0f, 1.0f });
    cmd->SetPipeline(m_pipeline.get());
    cmd->SetVertexBuffer(0, f.vertex.get());
    cmd->SetIndexBuffer(f.index.get(), sizeof(ImDrawIdx) == 2 ? RHI::IndexType::UInt16 : RHI::IndexType::UInt32);
    cmd->SetUniformBuffer(0, f.uniform.get());
    cmd->SetSampler(0, m_sampler.get());

    const ImVec2 clipOff = data->DisplayPos;
    const ImVec2 clipScale = data->FramebufferScale;
    int globalVtx = 0, globalIdx = 0;
    RHI::Texture* lastTexture = nullptr;

    for (int n = 0; n < data->CmdListsCount; ++n) {
        const ImDrawList* list = data->CmdLists[n];
        for (int c = 0; c < list->CmdBuffer.Size; ++c) {
            const ImDrawCmd* pcmd = &list->CmdBuffer[c];
            if (pcmd->UserCallback) {
                if (pcmd->UserCallback != ImDrawCallback_ResetRenderState) pcmd->UserCallback(list, pcmd);
                continue;
            }

            ImVec2 cmin((pcmd->ClipRect.x - clipOff.x) * clipScale.x, (pcmd->ClipRect.y - clipOff.y) * clipScale.y);
            ImVec2 cmax((pcmd->ClipRect.z - clipOff.x) * clipScale.x, (pcmd->ClipRect.w - clipOff.y) * clipScale.y);
            cmin.x = std::max(cmin.x, 0.0f);            cmin.y = std::max(cmin.y, 0.0f);
            cmax.x = std::min(cmax.x, float(fbWidth));  cmax.y = std::min(cmax.y, float(fbHeight));
            if (cmax.x <= cmin.x || cmax.y <= cmin.y) continue;

            cmd->SetScissor({ int32_t(cmin.x), int32_t(cmin.y), uint32_t(cmax.x - cmin.x), uint32_t(cmax.y - cmin.y) });

            auto* texture = reinterpret_cast<RHI::Texture*>(static_cast<uintptr_t>(pcmd->GetTexID()));
            if (!texture) continue;
            if (texture != lastTexture) { cmd->SetTexture(0, texture); lastTexture = texture; }

            cmd->DrawIndexed(pcmd->ElemCount, 1, uint32_t(pcmd->IdxOffset + globalIdx),
                             int32_t(pcmd->VtxOffset + globalVtx));
        }
        globalIdx += list->IdxBuffer.Size;
        globalVtx += list->VtxBuffer.Size;
    }

    cmd->EndRenderPass();
}