#pragma once

#include "Application.h"
#include "Layer.h"
#include "RHI/RHI.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// ----------------------------------------------------------------------------
//  RHI smoke test: a vertex-colored triangle (left) and a textured quad (right) that stays
//  square when the window is resized. Runs unchanged on Metal and Vulkan.
// ----------------------------------------------------------------------------
class RHIDemoLayer : public Layer {
public:
    RHIDemoLayer() : Layer("RHIDemo") {}

    void OnAttach() override {
        RHI::Device& device = GetApp().GetDevice();
        SDL_Log("RHIDemo: %s on '%s'", RHI::BackendName(device.GetBackend()), device.GetDeviceName());

        // ---- Triangle -------------------------------------------------------
        struct TriVertex { float pos[2]; float color[3]; };
        const TriVertex triangle[3] = {
            { { -0.5f,  0.5f }, { 1.0f, 0.0f, 0.0f } },
            { { -0.1f, -0.4f }, { 0.0f, 1.0f, 0.0f } },
            { { -0.9f, -0.4f }, { 0.0f, 0.0f, 1.0f } },
        };

        m_triShader = device.CreateShader("Triangle");
        if (!m_triShader) return;

        RHI::BufferDesc triBuf;
        triBuf.size   = sizeof(triangle);
        triBuf.usage  = RHI::BufferUsage::Vertex;
        triBuf.memory = RHI::MemoryType::Gpu;
        triBuf.name   = "TriangleVB";
        m_triVB = device.CreateBuffer(triBuf, triangle);

        RHI::PipelineDesc triPipe;
        triPipe.name   = "TrianglePipeline";
        triPipe.shader = m_triShader.get();
        triPipe.vertexBuffers    = { { sizeof(TriVertex), false } };
        triPipe.vertexAttributes = {
            { 0, RHI::Format::RG32_Float,  offsetof(TriVertex, pos),   0 },
            { 1, RHI::Format::RGB32_Float, offsetof(TriVertex, color), 0 },
        };
        triPipe.colorFormats = { device.GetBackbufferFormat() };
        m_triPipeline = device.CreatePipeline(triPipe);

        // ---- Textured quad --------------------------------------------------
        struct QuadVertex { float pos[2]; float uv[2]; };
        const QuadVertex quad[4] = {
            { { -0.4f,  0.4f }, { 0.0f, 0.0f } },
            { {  0.4f,  0.4f }, { 1.0f, 0.0f } },
            { { -0.4f, -0.4f }, { 0.0f, 1.0f } },
            { {  0.4f, -0.4f }, { 1.0f, 1.0f } },
        };
        const uint16_t indices[6] = { 0, 2, 1, 1, 2, 3 };

        m_quadShader = device.CreateShader("Textured");
        if (!m_quadShader) return;

        RHI::BufferDesc vb;
        vb.size = sizeof(quad); vb.usage = RHI::BufferUsage::Vertex; vb.memory = RHI::MemoryType::Gpu; vb.name = "QuadVB";
        m_quadVB = device.CreateBuffer(vb, quad);

        RHI::BufferDesc ib;
        ib.size = sizeof(indices); ib.usage = RHI::BufferUsage::Index; ib.memory = RHI::MemoryType::Gpu; ib.name = "QuadIB";
        m_quadIB = device.CreateBuffer(ib, indices);

        // One uniform buffer per frame in flight so the CPU never overwrites data the GPU is reading.
        for (uint32_t i = 0; i < RHI::kFramesInFlight; ++i) {
            RHI::BufferDesc ub;
            ub.size = sizeof(Params); ub.usage = RHI::BufferUsage::Uniform; ub.memory = RHI::MemoryType::Upload;
            ub.name = "QuadParams" + std::to_string(i);
            m_params[i] = device.CreateBuffer(ub);
        }

        // 64x64 checkerboard, 8 px tiles
        constexpr uint32_t kSize = 64, kTile = 8;
        std::vector<uint8_t> pixels(kSize * kSize * 4);
        for (uint32_t y = 0; y < kSize; ++y) {
            for (uint32_t x = 0; x < kSize; ++x) {
                const bool a = ((x / kTile) + (y / kTile)) % 2 == 0;
                uint8_t* p = &pixels[(y * kSize + x) * 4];
                p[0] = a ? 240 : 40;  p[1] = a ? 160 : 50;  p[2] = a ? 40 : 110;  p[3] = 255;
            }
        }
        RHI::TextureDesc td;
        td.width = kSize; td.height = kSize;
        td.format = RHI::Format::RGBA8_sRGB;
        td.usage  = RHI::TextureUsage::Sampled;
        td.name   = "Checkerboard";
        m_texture = device.CreateTexture(td, pixels.data());

        RHI::SamplerDesc sd;
        sd.minFilter = RHI::Filter::Nearest;
        sd.magFilter = RHI::Filter::Nearest;
        sd.addressU = sd.addressV = RHI::AddressMode::ClampToEdge;
        sd.name = "NearestClamp";
        m_sampler = device.CreateSampler(sd);

        RHI::PipelineDesc quadPipe;
        quadPipe.name   = "TexturedPipeline";
        quadPipe.shader = m_quadShader.get();
        quadPipe.vertexBuffers    = { { sizeof(QuadVertex), false } };
        quadPipe.vertexAttributes = {
            { 0, RHI::Format::RG32_Float, offsetof(QuadVertex, pos), 0 },
            { 1, RHI::Format::RG32_Float, offsetof(QuadVertex, uv),  0 },
        };
        quadPipe.bindings = {
            { RHI::BindingType::UniformBuffer, 0, RHI::ShaderStage::Vertex   },
            { RHI::BindingType::Texture,       0, RHI::ShaderStage::Fragment },
            { RHI::BindingType::Sampler,       0, RHI::ShaderStage::Fragment },
        };
        quadPipe.colorFormats = { device.GetBackbufferFormat() };
        m_quadPipeline = device.CreatePipeline(quadPipe);
    }

    void OnDetach() override {
        // Resources must die before the device; Application waits for the GPU first.
        m_quadPipeline.reset(); m_sampler.reset(); m_texture.reset();
        for (auto& p : m_params) p.reset();
        m_quadIB.reset(); m_quadVB.reset(); m_quadShader.reset();
        m_triPipeline.reset(); m_triVB.reset(); m_triShader.reset();
    }

    void OnRender(float /*alpha*/) override {
        RHI::CommandList* cmd = GetApp().GetCommandList();
        if (!cmd || !m_triPipeline || !m_quadPipeline) return;   // frame skipped, or resources failed to load

        RHI::Device& device = GetApp().GetDevice();

        // Keep the quad square at any window shape.
        const float w = float(std::max(1u, device.GetBackbufferWidth()));
        const float h = float(std::max(1u, device.GetBackbufferHeight()));
        const float aspect = w / h;
        Params params;
        params.scale[0] = aspect > 1.0f ? 1.0f / aspect : 1.0f;
        params.scale[1] = aspect > 1.0f ? 1.0f : aspect;
        params.offset[0] = 0.5f;
        params.offset[1] = 0.0f;
        RHI::Buffer* paramsBuffer = m_params[device.GetFrameIndex()].get();
        paramsBuffer->Write(&params, sizeof(params));

        RHI::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = device.GetBackbuffer();
        pass.colors[0].loadOp  = RHI::LoadOp::Clear;
        pass.colors[0].clearColor[0] = 0.03f;
        pass.colors[0].clearColor[1] = 0.04f;
        pass.colors[0].clearColor[2] = 0.07f;
        pass.colors[0].clearColor[3] = 1.0f;

        cmd->BeginRenderPass(pass);

        cmd->SetPipeline(m_triPipeline.get());
        cmd->SetVertexBuffer(0, m_triVB.get());
        cmd->Draw(3);

        cmd->SetPipeline(m_quadPipeline.get());
        cmd->SetVertexBuffer(0, m_quadVB.get());
        cmd->SetIndexBuffer(m_quadIB.get(), RHI::IndexType::UInt16);
        cmd->SetUniformBuffer(0, paramsBuffer);
        cmd->SetTexture(0, m_texture.get());
        cmd->SetSampler(0, m_sampler.get());
        cmd->DrawIndexed(6);


        
        cmd->EndRenderPass();
    }

private:
    struct Params { float scale[2]; float offset[2]; };   // matches Params in Textured.slang

    RHI::ShaderPtr   m_triShader, m_quadShader;
    RHI::BufferPtr   m_triVB, m_quadVB, m_quadIB;
    RHI::BufferPtr   m_params[RHI::kFramesInFlight];
    RHI::TexturePtr  m_texture;
    RHI::SamplerPtr  m_sampler;
    RHI::PipelinePtr m_triPipeline, m_quadPipeline;
};