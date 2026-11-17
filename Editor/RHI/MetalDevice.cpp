#if defined(__APPLE__)

// metal-cpp implementation: these defines must appear in exactly ONE translation unit.
#define NS_PRIVATE_IMPLEMENTATION
#define CA_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION

#include <Foundation/Foundation.hpp>
#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>

#include "RHI/RHI.h"
#include "RHI/RHIBackends.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <semaphore>

namespace RHI {
namespace {

// ----------------------------------------------------------------------------
//  Helpers
// ----------------------------------------------------------------------------
class ScopedPool {
public:
    ScopedPool() : m_pool(NS::AutoreleasePool::alloc()->init()) {}
    ~ScopedPool() { m_pool->release(); }
    ScopedPool(const ScopedPool&) = delete;
    ScopedPool& operator=(const ScopedPool&) = delete;
private:
    NS::AutoreleasePool* m_pool;
};

NS::String* Str(const std::string& s) { return NS::String::string(s.c_str(), NS::UTF8StringEncoding); }

void LogError(const char* what, NS::Error* error) {
    SDL_Log("RHI/Metal: %s failed: %s", what,
            error ? error->localizedDescription()->utf8String() : "unknown error");
}

MTL::PixelFormat ToMTL(Format f) {
    switch (f) {
        case Format::R8_UNorm:     return MTL::PixelFormatR8Unorm;
        case Format::RGBA8_UNorm:  return MTL::PixelFormatRGBA8Unorm;
        case Format::RGBA8_sRGB:   return MTL::PixelFormatRGBA8Unorm_sRGB;
        case Format::BGRA8_UNorm:  return MTL::PixelFormatBGRA8Unorm;
        case Format::BGRA8_sRGB:   return MTL::PixelFormatBGRA8Unorm_sRGB;
        case Format::R32_Float:    return MTL::PixelFormatR32Float;
        case Format::RG32_Float:   return MTL::PixelFormatRG32Float;
        case Format::RGBA32_Float: return MTL::PixelFormatRGBA32Float;
        case Format::RGBA16_Float: return MTL::PixelFormatRGBA16Float;
        case Format::D32_Float:    return MTL::PixelFormatDepth32Float;
        default:                   return MTL::PixelFormatInvalid;
    }
}

MTL::VertexFormat ToMTLVertex(Format f) {
    switch (f) {
        case Format::R32_Float:    return MTL::VertexFormatFloat;
        case Format::RG32_Float:   return MTL::VertexFormatFloat2;
        case Format::RGB32_Float:  return MTL::VertexFormatFloat3;
        case Format::RGBA32_Float: return MTL::VertexFormatFloat4;
        case Format::RGBA8_UNorm:  return MTL::VertexFormatUChar4Normalized;
        case Format::BGRA8_UNorm:  return MTL::VertexFormatUChar4Normalized_BGRA;
        default:                   return MTL::VertexFormatInvalid;
    }
}

MTL::BlendFactor ToMTL(BlendFactor f) {
    switch (f) {
        case BlendFactor::Zero:             return MTL::BlendFactorZero;
        case BlendFactor::One:              return MTL::BlendFactorOne;
        case BlendFactor::SrcColor:         return MTL::BlendFactorSourceColor;
        case BlendFactor::OneMinusSrcColor: return MTL::BlendFactorOneMinusSourceColor;
        case BlendFactor::DstColor:         return MTL::BlendFactorDestinationColor;
        case BlendFactor::SrcAlpha:         return MTL::BlendFactorSourceAlpha;
        case BlendFactor::OneMinusSrcAlpha: return MTL::BlendFactorOneMinusSourceAlpha;
        case BlendFactor::DstAlpha:         return MTL::BlendFactorDestinationAlpha;
        case BlendFactor::OneMinusDstAlpha: return MTL::BlendFactorOneMinusDestinationAlpha;
    }
    return MTL::BlendFactorOne;
}

MTL::BlendOperation ToMTL(BlendOp op) {
    switch (op) {
        case BlendOp::Add:             return MTL::BlendOperationAdd;
        case BlendOp::Subtract:        return MTL::BlendOperationSubtract;
        case BlendOp::ReverseSubtract: return MTL::BlendOperationReverseSubtract;
    }
    return MTL::BlendOperationAdd;
}

MTL::CompareFunction ToMTL(CompareOp op) {
    switch (op) {
        case CompareOp::Never:        return MTL::CompareFunctionNever;
        case CompareOp::Less:         return MTL::CompareFunctionLess;
        case CompareOp::Equal:        return MTL::CompareFunctionEqual;
        case CompareOp::LessEqual:    return MTL::CompareFunctionLessEqual;
        case CompareOp::Greater:      return MTL::CompareFunctionGreater;
        case CompareOp::NotEqual:     return MTL::CompareFunctionNotEqual;
        case CompareOp::GreaterEqual: return MTL::CompareFunctionGreaterEqual;
        case CompareOp::Always:       return MTL::CompareFunctionAlways;
    }
    return MTL::CompareFunctionAlways;
}

MTL::PrimitiveType ToMTL(Topology t) {
    switch (t) {
        case Topology::TriangleList:  return MTL::PrimitiveTypeTriangle;
        case Topology::TriangleStrip: return MTL::PrimitiveTypeTriangleStrip;
        case Topology::LineList:      return MTL::PrimitiveTypeLine;
        case Topology::LineStrip:     return MTL::PrimitiveTypeLineStrip;
        case Topology::PointList:     return MTL::PrimitiveTypePoint;
    }
    return MTL::PrimitiveTypeTriangle;
}

MTL::CullMode ToMTL(CullMode c) {
    switch (c) {
        case CullMode::None:  return MTL::CullModeNone;
        case CullMode::Front: return MTL::CullModeFront;
        case CullMode::Back:  return MTL::CullModeBack;
    }
    return MTL::CullModeNone;
}

MTL::SamplerMinMagFilter ToMTLMinMag(Filter f) {
    return f == Filter::Nearest ? MTL::SamplerMinMagFilterNearest : MTL::SamplerMinMagFilterLinear;
}

MTL::SamplerMipFilter ToMTLMip(Filter f) {
    return f == Filter::Nearest ? MTL::SamplerMipFilterNearest : MTL::SamplerMipFilterLinear;
}

MTL::SamplerAddressMode ToMTL(AddressMode a) {
    switch (a) {
        case AddressMode::Repeat:       return MTL::SamplerAddressModeRepeat;
        case AddressMode::ClampToEdge:  return MTL::SamplerAddressModeClampToEdge;
        case AddressMode::MirrorRepeat: return MTL::SamplerAddressModeMirrorRepeat;
    }
    return MTL::SamplerAddressModeRepeat;
}

MTL::LoadAction ToMTL(LoadOp op) {
    switch (op) {
        case LoadOp::Load:     return MTL::LoadActionLoad;
        case LoadOp::Clear:    return MTL::LoadActionClear;
        case LoadOp::DontCare: return MTL::LoadActionDontCare;
    }
    return MTL::LoadActionClear;
}

MTL::StoreAction ToMTL(StoreOp op) {
    return op == StoreOp::Store ? MTL::StoreActionStore : MTL::StoreActionDontCare;
}

// ----------------------------------------------------------------------------
//  Resources
// ----------------------------------------------------------------------------
class MetalBuffer final : public Buffer {
public:
    MetalBuffer(BufferDesc desc, MTL::Buffer* buffer) : Buffer(std::move(desc)), m_buffer(buffer) {}
    ~MetalBuffer() override { if (m_buffer) m_buffer->release(); }

    void Write(const void* data, uint64_t size, uint64_t offset) override {
        if (m_desc.memory != MemoryType::Upload || !data || offset + size > m_desc.size) {
            SDL_Log("RHI/Metal: invalid Buffer::Write on '%s'", m_desc.name.c_str());
            return;
        }
        std::memcpy(static_cast<uint8_t*>(m_buffer->contents()) + offset, data, static_cast<size_t>(size));
    }

    MTL::Buffer* Get() const { return m_buffer; }
private:
    MTL::Buffer* m_buffer;
};

class MetalTexture final : public Texture {
public:
    MetalTexture(TextureDesc desc, MTL::Texture* texture, bool owned)
        : Texture(std::move(desc)), m_texture(texture), m_owned(owned) {}
    ~MetalTexture() override { if (m_owned && m_texture) m_texture->release(); }

    // The backbuffer wrapper points at a different drawable texture each frame.
    void SetExternal(MTL::Texture* texture) {
        m_texture = texture;
        m_desc.width  = static_cast<uint32_t>(texture->width());
        m_desc.height = static_cast<uint32_t>(texture->height());
    }
    void SetFormat(Format f) { m_desc.format = f; }

    MTL::Texture* Get() const { return m_texture; }
private:
    MTL::Texture* m_texture;
    bool          m_owned;
};

class MetalSampler final : public Sampler {
public:
    explicit MetalSampler(MTL::SamplerState* s) : m_sampler(s) {}
    ~MetalSampler() override { if (m_sampler) m_sampler->release(); }
    MTL::SamplerState* Get() const { return m_sampler; }
private:
    MTL::SamplerState* m_sampler;
};

class MetalShader final : public Shader {
public:
    explicit MetalShader(MTL::Library* lib) : m_library(lib) {}
    ~MetalShader() override { if (m_library) m_library->release(); }
    MTL::Library* Get() const { return m_library; }
private:
    MTL::Library* m_library;
};

class MetalPipeline final : public Pipeline {
public:
    MetalPipeline(MTL::RenderPipelineState* pso, MTL::DepthStencilState* dss, MTL::PrimitiveType prim, MTL::CullMode cull)
        : m_pso(pso), m_dss(dss), m_primitive(prim), m_cull(cull) {}
    ~MetalPipeline() override {
        if (m_pso) m_pso->release();
        if (m_dss) m_dss->release();
    }
    MTL::RenderPipelineState* pso() const { return m_pso; }
    MTL::DepthStencilState*   dss() const { return m_dss; }
    MTL::PrimitiveType        primitive() const { return m_primitive; }
    MTL::CullMode             cull() const { return m_cull; }
private:
    MTL::RenderPipelineState* m_pso;
    MTL::DepthStencilState*   m_dss;
    MTL::PrimitiveType        m_primitive;
    MTL::CullMode             m_cull;
};

// ----------------------------------------------------------------------------
//  Command list
// ----------------------------------------------------------------------------
class MetalCommandList final : public CommandList {
public:
    void Begin(MTL::CommandBuffer* cmd) {
        m_cmd = cmd;
        m_enc = nullptr;
        m_pipeline = nullptr;
        m_indexBuffer = nullptr;
    }

    void End() { if (m_enc) EndRenderPass(); }

    void BeginRenderPass(const RenderPassDesc& pass) override {
        if (m_enc) EndRenderPass();

        MTL::RenderPassDescriptor* desc = MTL::RenderPassDescriptor::renderPassDescriptor();
        uint32_t width = 0, height = 0;

        for (uint32_t i = 0; i < pass.colorCount && i < kMaxColorAttachments; ++i) {
            const ColorAttachment& c = pass.colors[i];
            auto* tex = static_cast<MetalTexture*>(c.texture);
            MTL::RenderPassColorAttachmentDescriptor* a = desc->colorAttachments()->object(i);
            a->setTexture(tex->Get());
            a->setLoadAction(ToMTL(c.loadOp));
            a->setStoreAction(ToMTL(c.storeOp));
            a->setClearColor(MTL::ClearColor::Make(c.clearColor[0], c.clearColor[1], c.clearColor[2], c.clearColor[3]));
            width  = tex->GetDesc().width;
            height = tex->GetDesc().height;
        }

        if (pass.depth.texture) {
            auto* tex = static_cast<MetalTexture*>(pass.depth.texture);
            MTL::RenderPassDepthAttachmentDescriptor* d = desc->depthAttachment();
            d->setTexture(tex->Get());
            d->setLoadAction(ToMTL(pass.depth.loadOp));
            d->setStoreAction(ToMTL(pass.depth.storeOp));
            d->setClearDepth(pass.depth.clearDepth);
            if (width == 0) { width = tex->GetDesc().width; height = tex->GetDesc().height; }
        }

        m_enc = m_cmd->renderCommandEncoder(desc);
        m_pipeline = nullptr;
        m_indexBuffer = nullptr;

        m_enc->setViewport(MTL::Viewport{ 0.0, 0.0, double(width), double(height), 0.0, 1.0 });
        m_enc->setScissorRect(MTL::ScissorRect{ 0, 0, width, height });
    }

    void EndRenderPass() override {
        if (!m_enc) return;
        m_enc->endEncoding();
        m_enc = nullptr;
        m_pipeline = nullptr;
    }

    void SetViewport(const Viewport& v) override {
        m_enc->setViewport(MTL::Viewport{ v.x, v.y, v.width, v.height, v.minDepth, v.maxDepth });
    }

    void SetScissor(const Rect& r) override {
        m_enc->setScissorRect(MTL::ScissorRect{ NS::UInteger(r.x < 0 ? 0 : r.x), NS::UInteger(r.y < 0 ? 0 : r.y),
                                                r.width, r.height });
    }

    void SetPipeline(Pipeline* pipeline) override {
        m_pipeline = static_cast<MetalPipeline*>(pipeline);
        m_enc->setRenderPipelineState(m_pipeline->pso());
        m_enc->setDepthStencilState(m_pipeline->dss());
        m_enc->setCullMode(m_pipeline->cull());
        m_enc->setFrontFacingWinding(MTL::WindingCounterClockwise);
    }

    void SetVertexBuffer(uint32_t slot, Buffer* buffer, uint64_t offset) override {
        m_enc->setVertexBuffer(static_cast<MetalBuffer*>(buffer)->Get(), offset, kMetalVertexBufferBase + slot);
    }

    void SetIndexBuffer(Buffer* buffer, IndexType type, uint64_t offset) override {
        m_indexBuffer = static_cast<MetalBuffer*>(buffer);
        m_indexType   = type;
        m_indexOffset = offset;
    }

    void SetUniformBuffer(uint32_t slot, Buffer* buffer, uint64_t offset, uint64_t /*size*/) override {
        MTL::Buffer* b = static_cast<MetalBuffer*>(buffer)->Get();
        m_enc->setVertexBuffer(b, offset, slot);
        m_enc->setFragmentBuffer(b, offset, slot);
    }

    void SetTexture(uint32_t slot, Texture* texture) override {
        MTL::Texture* t = static_cast<MetalTexture*>(texture)->Get();
        m_enc->setVertexTexture(t, slot);
        m_enc->setFragmentTexture(t, slot);
    }

    void SetSampler(uint32_t slot, Sampler* sampler) override {
        MTL::SamplerState* s = static_cast<MetalSampler*>(sampler)->Get();
        m_enc->setVertexSamplerState(s, slot);
        m_enc->setFragmentSamplerState(s, slot);
    }

    void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) override {
        if (!m_pipeline) return;
        m_enc->drawPrimitives(m_pipeline->primitive(), firstVertex, vertexCount, instanceCount, firstInstance);
    }

    void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex,
                     int32_t vertexOffset, uint32_t firstInstance) override {
        if (!m_pipeline || !m_indexBuffer) return;
        const bool     is32 = (m_indexType == IndexType::UInt32);
        const uint64_t offset = m_indexOffset + uint64_t(firstIndex) * (is32 ? 4u : 2u);
        m_enc->drawIndexedPrimitives(m_pipeline->primitive(), indexCount,
                                     is32 ? MTL::IndexTypeUInt32 : MTL::IndexTypeUInt16,
                                     m_indexBuffer->Get(), offset, instanceCount, vertexOffset, firstInstance);
    }

private:
    MTL::CommandBuffer*        m_cmd = nullptr;
    MTL::RenderCommandEncoder* m_enc = nullptr;
    MetalPipeline*             m_pipeline = nullptr;
    MetalBuffer*               m_indexBuffer = nullptr;
    IndexType                  m_indexType = IndexType::UInt16;
    uint64_t                   m_indexOffset = 0;
};

// ----------------------------------------------------------------------------
//  Device
// ----------------------------------------------------------------------------
class MetalDevice final : public Device {
public:
    explicit MetalDevice(const DeviceDesc& desc)
        : m_desc(desc),
          m_backbuffer(TextureDesc{ 1, 1, Format::BGRA8_sRGB, TextureUsage::RenderTarget, "Backbuffer" }, nullptr, false),
          m_inFlight(std::make_shared<std::counting_semaphore<kFramesInFlight>>(kFramesInFlight)) {}

    ~MetalDevice() override {
        if (m_queue) {
            WaitIdle();
            // Make sure every completion handler has run before the semaphore goes away.
            for (uint32_t i = 0; i < kFramesInFlight; ++i) m_inFlight->acquire();
        }
        if (m_view)   SDL_Metal_DestroyView(m_view);
        if (m_queue)  m_queue->release();
        if (m_device) m_device->release();
    }

    bool Init() {
        if (!m_desc.window) { SDL_Log("RHI/Metal: no window"); return false; }
        if (m_desc.validation) setenv("MTL_DEBUG_LAYER", "1", 0);

        ScopedPool pool;
        m_device = MTL::CreateSystemDefaultDevice();
        if (!m_device) { SDL_Log("RHI/Metal: no Metal device"); return false; }
        m_queue = m_device->newCommandQueue();

        m_view = SDL_Metal_CreateView(m_desc.window);
        if (!m_view) { SDL_Log("RHI/Metal: SDL_Metal_CreateView failed: %s (is SDL_WINDOW_METAL set?)", SDL_GetError()); return false; }
        m_layer = static_cast<CA::MetalLayer*>(SDL_Metal_GetLayer(m_view));
        if (!m_layer) { SDL_Log("RHI/Metal: SDL_Metal_GetLayer failed: %s", SDL_GetError()); return false; }

        m_format = Format::BGRA8_sRGB;
        m_layer->setDevice(m_device);
        m_layer->setPixelFormat(ToMTL(m_format));
        m_layer->setFramebufferOnly(true);
        m_layer->setMaximumDrawableCount(3);
        m_layer->setDisplaySyncEnabled(m_desc.vsync);
        m_backbuffer.SetFormat(m_format);

        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(m_desc.window, &w, &h);
        m_width  = w > 0 ? uint32_t(w) : 0;
        m_height = h > 0 ? uint32_t(h) : 0;
        if (w > 0 && h > 0) m_layer->setDrawableSize(CGSize{ CGFloat(w), CGFloat(h) });

        m_deviceName = m_device->name()->utf8String();
        SDL_Log("RHI: Metal device '%s'", m_deviceName.c_str());
        return true;
    }

    Backend     GetBackend() const override { return Backend::Metal; }
    const char* GetDeviceName() const override { return m_deviceName.c_str(); }

    // ---- Resources ----------------------------------------------------------
    BufferPtr CreateBuffer(const BufferDesc& desc, const void* initialData) override {
        ScopedPool pool;
        const bool upload = desc.memory == MemoryType::Upload;
        MTL::Buffer* b = m_device->newBuffer(desc.size, upload ? MTL::ResourceStorageModeShared
                                                               : MTL::ResourceStorageModePrivate);
        if (!b) { SDL_Log("RHI/Metal: newBuffer failed (%s)", desc.name.c_str()); return nullptr; }
        if (!desc.name.empty()) b->setLabel(Str(desc.name));

        auto result = std::make_unique<MetalBuffer>(desc, b);
        if (initialData) {
            if (upload) {
                result->Write(initialData, desc.size, 0);
            } else {
                MTL::Buffer* staging = m_device->newBuffer(initialData, desc.size, MTL::ResourceStorageModeShared);
                ImmediateBlit([&](MTL::BlitCommandEncoder* blit) { blit->copyFromBuffer(staging, 0, b, 0, desc.size); });
                staging->release();
            }
        }
        return result;
    }

    TexturePtr CreateTexture(const TextureDesc& desc, const void* initialData) override {
        ScopedPool pool;
        MTL::PixelFormat fmt = ToMTL(desc.format);
        if (fmt == MTL::PixelFormatInvalid) { SDL_Log("RHI/Metal: unsupported texture format"); return nullptr; }

        MTL::TextureDescriptor* td = MTL::TextureDescriptor::texture2DDescriptor(fmt, desc.width, desc.height, false);
        NS::UInteger usage = 0;
        if (Any(desc.usage & TextureUsage::Sampled))                                    usage |= MTL::TextureUsageShaderRead;
        if (Any(desc.usage & (TextureUsage::RenderTarget | TextureUsage::DepthStencil))) usage |= MTL::TextureUsageRenderTarget;
        td->setUsage(static_cast<MTL::TextureUsage>(usage));
        td->setStorageMode(MTL::StorageModePrivate);

        MTL::Texture* tex = m_device->newTexture(td);
        if (!tex) { SDL_Log("RHI/Metal: newTexture failed (%s)", desc.name.c_str()); return nullptr; }
        if (!desc.name.empty()) tex->setLabel(Str(desc.name));

        if (initialData) {
            const NS::UInteger bytesPerRow = NS::UInteger(desc.width) * FormatSize(desc.format);
            const NS::UInteger bytes       = bytesPerRow * desc.height;
            MTL::Buffer* staging = m_device->newBuffer(initialData, bytes, MTL::ResourceStorageModeShared);
            ImmediateBlit([&](MTL::BlitCommandEncoder* blit) {
                blit->copyFromBuffer(staging, 0, bytesPerRow, bytes,
                                     MTL::Size::Make(desc.width, desc.height, 1),
                                     tex, 0, 0, MTL::Origin::Make(0, 0, 0));
            });
            staging->release();
        }
        return std::make_unique<MetalTexture>(desc, tex, true);
    }

    SamplerPtr CreateSampler(const SamplerDesc& desc) override {
        ScopedPool pool;
        MTL::SamplerDescriptor* sd = MTL::SamplerDescriptor::alloc()->init();
        sd->setMinFilter(ToMTLMinMag(desc.minFilter));
        sd->setMagFilter(ToMTLMinMag(desc.magFilter));
        sd->setMipFilter(ToMTLMip(desc.mipFilter));
        sd->setSAddressMode(ToMTL(desc.addressU));
        sd->setTAddressMode(ToMTL(desc.addressV));
        if (!desc.name.empty()) sd->setLabel(Str(desc.name));
        MTL::SamplerState* s = m_device->newSamplerState(sd);
        sd->release();
        if (!s) { SDL_Log("RHI/Metal: newSamplerState failed"); return nullptr; }
        return std::make_unique<MetalSampler>(s);
    }

    ShaderPtr CreateShader(const std::string& name) override {
        ScopedPool pool;
        const std::string path = m_desc.shaderDirectory + "/" + name + ".metallib";
        NS::URL*   url = NS::URL::fileURLWithPath(Str(path));
        NS::Error* err = nullptr;
        MTL::Library* lib = m_device->newLibrary(url, &err);
        if (!lib) { SDL_Log("RHI/Metal: cannot load %s", path.c_str()); LogError("newLibrary", err); return nullptr; }
        return std::make_unique<MetalShader>(lib);
    }

    PipelinePtr CreatePipeline(const PipelineDesc& desc) override {
        ScopedPool pool;
        auto* shader = static_cast<MetalShader*>(desc.shader);
        if (!shader) { SDL_Log("RHI/Metal: pipeline '%s' has no shader", desc.name.c_str()); return nullptr; }

        MTL::Function* vf = shader->Get()->newFunction(Str(desc.vertexEntry));
        MTL::Function* ff = shader->Get()->newFunction(Str(desc.fragmentEntry));
        if (!vf || !ff) {
            SDL_Log("RHI/Metal: pipeline '%s': entry point '%s' or '%s' not found in the metallib",
                    desc.name.c_str(), desc.vertexEntry.c_str(), desc.fragmentEntry.c_str());
            if (vf) vf->release();
            if (ff) ff->release();
            return nullptr;
        }

        MTL::RenderPipelineDescriptor* pd = MTL::RenderPipelineDescriptor::alloc()->init();
        pd->setVertexFunction(vf);
        pd->setFragmentFunction(ff);
        if (!desc.name.empty()) pd->setLabel(Str(desc.name));

        if (!desc.vertexAttributes.empty()) {
            MTL::VertexDescriptor* vd = MTL::VertexDescriptor::vertexDescriptor();
            for (const VertexAttribute& a : desc.vertexAttributes) {
                MTL::VertexAttributeDescriptor* ad = vd->attributes()->object(a.location);
                ad->setFormat(ToMTLVertex(a.format));
                ad->setOffset(a.offset);
                ad->setBufferIndex(kMetalVertexBufferBase + a.bufferSlot);
            }
            for (size_t i = 0; i < desc.vertexBuffers.size(); ++i) {
                MTL::VertexBufferLayoutDescriptor* ld = vd->layouts()->object(kMetalVertexBufferBase + i);
                ld->setStride(desc.vertexBuffers[i].stride);
                ld->setStepFunction(desc.vertexBuffers[i].perInstance ? MTL::VertexStepFunctionPerInstance
                                                                       : MTL::VertexStepFunctionPerVertex);
                ld->setStepRate(1);
            }
            pd->setVertexDescriptor(vd);
        }

        for (size_t i = 0; i < desc.colorFormats.size(); ++i) {
            MTL::RenderPipelineColorAttachmentDescriptor* ca = pd->colorAttachments()->object(i);
            ca->setPixelFormat(ToMTL(desc.colorFormats[i]));
            ca->setBlendingEnabled(desc.blend.enable);
            if (desc.blend.enable) {
                ca->setSourceRGBBlendFactor(ToMTL(desc.blend.srcColor));
                ca->setDestinationRGBBlendFactor(ToMTL(desc.blend.dstColor));
                ca->setRgbBlendOperation(ToMTL(desc.blend.colorOp));
                ca->setSourceAlphaBlendFactor(ToMTL(desc.blend.srcAlpha));
                ca->setDestinationAlphaBlendFactor(ToMTL(desc.blend.dstAlpha));
                ca->setAlphaBlendOperation(ToMTL(desc.blend.alphaOp));
            }
        }
        if (desc.depthFormat != Format::Undefined) pd->setDepthAttachmentPixelFormat(ToMTL(desc.depthFormat));

        NS::Error* err = nullptr;
        MTL::RenderPipelineState* pso = m_device->newRenderPipelineState(pd, &err);
        pd->release();
        vf->release();
        ff->release();
        if (!pso) { LogError("newRenderPipelineState", err); return nullptr; }

        MTL::DepthStencilDescriptor* dd = MTL::DepthStencilDescriptor::alloc()->init();
        dd->setDepthCompareFunction(desc.depthTest ? ToMTL(desc.depthCompare) : MTL::CompareFunctionAlways);
        dd->setDepthWriteEnabled(desc.depthTest && desc.depthWrite);
        MTL::DepthStencilState* dss = m_device->newDepthStencilState(dd);
        dd->release();

        return std::make_unique<MetalPipeline>(pso, dss, ToMTL(desc.topology), ToMTL(desc.cullMode));
    }

    // ---- Frame --------------------------------------------------------------
    CommandList* BeginFrame() override {
        if (m_frameActive) return &m_cmdList;

        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(m_desc.window, &w, &h);
        if (w <= 0 || h <= 0) return nullptr;

        m_framePool = NS::AutoreleasePool::alloc()->init();

        if (uint32_t(w) != m_width || uint32_t(h) != m_height) {
            m_width  = uint32_t(w);
            m_height = uint32_t(h);
            m_layer->setDrawableSize(CGSize{ CGFloat(w), CGFloat(h) });
        }

        m_inFlight->acquire();
        m_drawable = m_layer->nextDrawable();
        if (!m_drawable) {
            m_inFlight->release();
            m_framePool->release();
            m_framePool = nullptr;
            return nullptr;
        }

        m_backbuffer.SetExternal(m_drawable->texture());
        m_cmd = m_queue->commandBuffer();
        m_cmdList.Begin(m_cmd);
        m_frameActive = true;
        return &m_cmdList;
    }

    void EndFrame() override {
        if (!m_frameActive) return;
        m_cmdList.End();

        auto sem = m_inFlight;
        m_cmd->addCompletedHandler([sem](MTL::CommandBuffer*) { sem->release(); });
        m_cmd->presentDrawable(m_drawable);
        m_cmd->commit();

        m_cmd = nullptr;
        m_drawable = nullptr;
        m_frameActive = false;
        m_frameIndex = (m_frameIndex + 1) % kFramesInFlight;

        m_framePool->release();
        m_framePool = nullptr;
    }

    Texture* GetBackbuffer() override { return &m_backbuffer; }
    Format   GetBackbufferFormat() const override { return m_format; }
    uint32_t GetBackbufferWidth() const override { return m_width; }
    uint32_t GetBackbufferHeight() const override { return m_height; }
    uint32_t GetFrameIndex() const override { return m_frameIndex; }

    void WaitIdle() override {
        ScopedPool pool;
        MTL::CommandBuffer* cb = m_queue->commandBuffer();
        cb->commit();
        cb->waitUntilCompleted();
    }

private:
    template <class F>
    void ImmediateBlit(F&& record) {
        ScopedPool pool;
        MTL::CommandBuffer* cb = m_queue->commandBuffer();
        MTL::BlitCommandEncoder* blit = cb->blitCommandEncoder();
        record(blit);
        blit->endEncoding();
        cb->commit();
        cb->waitUntilCompleted();
    }

    DeviceDesc          m_desc;
    std::string         m_deviceName;
    MTL::Device*        m_device = nullptr;
    MTL::CommandQueue*  m_queue  = nullptr;
    SDL_MetalView       m_view   = nullptr;
    CA::MetalLayer*     m_layer  = nullptr;

    Format   m_format = Format::BGRA8_sRGB;
    uint32_t m_width = 0, m_height = 0;
    uint32_t m_frameIndex = 0;
    bool     m_frameActive = false;

    MetalTexture        m_backbuffer;
    MetalCommandList    m_cmdList;
    NS::AutoreleasePool* m_framePool = nullptr;
    CA::MetalDrawable*   m_drawable = nullptr;
    MTL::CommandBuffer*  m_cmd = nullptr;

    std::shared_ptr<std::counting_semaphore<kFramesInFlight>> m_inFlight;
};

} // namespace

std::unique_ptr<Device> CreateMetalDevice(const DeviceDesc& desc) {
    auto device = std::make_unique<MetalDevice>(desc);
    if (!device->Init()) return nullptr;
    return device;
}

} // namespace RHI

#endif // __APPLE__