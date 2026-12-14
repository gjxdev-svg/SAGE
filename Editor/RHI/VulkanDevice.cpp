// Vulkan 1.3 backend: dynamic rendering, synchronization2, push descriptors.
// Runs on MoltenVK (macOS) through the portability extensions, and on native drivers elsewhere.

#include <volk.h>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#define NO_SDL_VULKAN_TYPEDEFS   // volk already provides the Vulkan types
#include <SDL3/SDL.h>
#include "Core/BasePath.h"
#include <SDL3/SDL_vulkan.h>

#include "RHI/RHI.h"
#include "RHI/RHIBackends.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#ifndef SAGE_VULKAN_SDK_DIR
#define SAGE_VULKAN_SDK_DIR ""
#endif

namespace RHI {

// ----------------------------------------------------------------------------
//  Loader setup (before the window is created)
// ----------------------------------------------------------------------------
bool PrepareVulkan() {
    std::vector<std::string> candidates;

#if defined(__APPLE__)
    const std::string sdk = SAGE_VULKAN_SDK_DIR;
    if (!sdk.empty()) {
        // Lets the SDK loader find MoltenVK and the validation layer without any shell setup.
        setenv("VK_ICD_FILENAMES",    (sdk + "/share/vulkan/icd.d/MoltenVK_icd.json").c_str(), 0);
        setenv("VK_DRIVER_FILES",     (sdk + "/share/vulkan/icd.d/MoltenVK_icd.json").c_str(), 0);
        setenv("VK_ADD_LAYER_PATH",   (sdk + "/share/vulkan/explicit_layer.d").c_str(), 0);
    }
    const char* base = Sage::BasePath();
    const std::string bundled = base ? (std::string(base) + "libMoltenVK.dylib") : std::string();
    const std::string loader  = sdk.empty() ? std::string() : (sdk + "/lib/libvulkan.1.dylib");

#if defined(SAGE_DEBUG)
    // Debug: SDK loader first (validation layers), bundled MoltenVK as fallback.
    candidates = { loader, bundled };
#else
    // Release: bundled MoltenVK first (no SDK needed on the user's machine).
    candidates = { bundled, loader };
#endif
#else
    candidates = { std::string() };   // default system loader
#endif

    for (const std::string& path : candidates) {
        if (path.empty() && candidates.size() > 1) continue;
        if (SDL_Vulkan_LoadLibrary(path.empty() ? nullptr : path.c_str())) {
            SDL_Log("RHI: Vulkan loader: %s", path.empty() ? "(system default)" : path.c_str());
            return true;
        }
    }
    SDL_Log("RHI: could not load a Vulkan loader: %s", SDL_GetError());
    return false;
}

namespace {

// ----------------------------------------------------------------------------
//  Helpers
// ----------------------------------------------------------------------------
bool Check(VkResult r, const char* what) {
    if (r == VK_SUCCESS) return true;
    SDL_Log("RHI/Vulkan: %s failed (VkResult %d)", what, static_cast<int>(r));
    return false;
}

VkFormat ToVk(Format f) {
    switch (f) {
        case Format::R8_UNorm:     return VK_FORMAT_R8_UNORM;
        case Format::RGBA8_UNorm:  return VK_FORMAT_R8G8B8A8_UNORM;
        case Format::RGBA8_sRGB:   return VK_FORMAT_R8G8B8A8_SRGB;
        case Format::BGRA8_UNorm:  return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::BGRA8_sRGB:   return VK_FORMAT_B8G8R8A8_SRGB;
        case Format::R32_Float:    return VK_FORMAT_R32_SFLOAT;
        case Format::RG32_Float:   return VK_FORMAT_R32G32_SFLOAT;
        case Format::RGB32_Float:  return VK_FORMAT_R32G32B32_SFLOAT;
        case Format::RGBA32_Float: return VK_FORMAT_R32G32B32A32_SFLOAT;
        case Format::RGBA16_Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
        case Format::D32_Float:    return VK_FORMAT_D32_SFLOAT;
        default:                   return VK_FORMAT_UNDEFINED;
    }
}

Format FromVk(VkFormat f) {
    switch (f) {
        case VK_FORMAT_B8G8R8A8_SRGB:  return Format::BGRA8_sRGB;
        case VK_FORMAT_B8G8R8A8_UNORM: return Format::BGRA8_UNorm;
        case VK_FORMAT_R8G8B8A8_SRGB:  return Format::RGBA8_sRGB;
        case VK_FORMAT_R8G8B8A8_UNORM: return Format::RGBA8_UNorm;
        default:                       return Format::Undefined;
    }
}

VkBlendFactor ToVk(BlendFactor f) {
    switch (f) {
        case BlendFactor::Zero:             return VK_BLEND_FACTOR_ZERO;
        case BlendFactor::One:              return VK_BLEND_FACTOR_ONE;
        case BlendFactor::SrcColor:         return VK_BLEND_FACTOR_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case BlendFactor::DstColor:         return VK_BLEND_FACTOR_DST_COLOR;
        case BlendFactor::SrcAlpha:         return VK_BLEND_FACTOR_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstAlpha:         return VK_BLEND_FACTOR_DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    }
    return VK_BLEND_FACTOR_ONE;
}

VkBlendOp ToVk(BlendOp op) {
    switch (op) {
        case BlendOp::Add:             return VK_BLEND_OP_ADD;
        case BlendOp::Subtract:        return VK_BLEND_OP_SUBTRACT;
        case BlendOp::ReverseSubtract: return VK_BLEND_OP_REVERSE_SUBTRACT;
    }
    return VK_BLEND_OP_ADD;
}

VkCompareOp ToVk(CompareOp op) {
    switch (op) {
        case CompareOp::Never:        return VK_COMPARE_OP_NEVER;
        case CompareOp::Less:         return VK_COMPARE_OP_LESS;
        case CompareOp::Equal:        return VK_COMPARE_OP_EQUAL;
        case CompareOp::LessEqual:    return VK_COMPARE_OP_LESS_OR_EQUAL;
        case CompareOp::Greater:      return VK_COMPARE_OP_GREATER;
        case CompareOp::NotEqual:     return VK_COMPARE_OP_NOT_EQUAL;
        case CompareOp::GreaterEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
        case CompareOp::Always:       return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_ALWAYS;
}

VkPrimitiveTopology ToVk(Topology t) {
    switch (t) {
        case Topology::TriangleList:  return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        case Topology::TriangleStrip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        case Topology::LineList:      return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
        case Topology::LineStrip:     return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
        case Topology::PointList:     return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    }
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

VkCullModeFlags ToVk(CullMode c) {
    switch (c) {
        case CullMode::None:  return VK_CULL_MODE_NONE;
        case CullMode::Front: return VK_CULL_MODE_FRONT_BIT;
        case CullMode::Back:  return VK_CULL_MODE_BACK_BIT;
    }
    return VK_CULL_MODE_NONE;
}

VkFilter ToVk(Filter f) { return f == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR; }

VkSamplerAddressMode ToVk(AddressMode a) {
    switch (a) {
        case AddressMode::Repeat:       return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case AddressMode::ClampToEdge:  return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case AddressMode::MirrorRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    }
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

VkAttachmentLoadOp ToVk(LoadOp op) {
    switch (op) {
        case LoadOp::Load:     return VK_ATTACHMENT_LOAD_OP_LOAD;
        case LoadOp::Clear:    return VK_ATTACHMENT_LOAD_OP_CLEAR;
        case LoadOp::DontCare: return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }
    return VK_ATTACHMENT_LOAD_OP_CLEAR;
}

VkAttachmentStoreOp ToVk(StoreOp op) {
    return op == StoreOp::Store ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
}

VkShaderStageFlags ToVk(ShaderStage s) {
    VkShaderStageFlags f = 0;
    if (Any(s & ShaderStage::Vertex))   f |= VK_SHADER_STAGE_VERTEX_BIT;
    if (Any(s & ShaderStage::Fragment)) f |= VK_SHADER_STAGE_FRAGMENT_BIT;
    return f;
}

VkDescriptorType ToVk(BindingType t) {
    switch (t) {
        case BindingType::UniformBuffer: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        case BindingType::Texture:       return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        case BindingType::Sampler:       return VK_DESCRIPTOR_TYPE_SAMPLER;
    }
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}

bool ReadSpirv(const std::string& path, std::vector<uint32_t>& out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return false;
    const std::streamsize size = file.tellg();
    if (size <= 0 || (size % 4) != 0) return false;
    out.resize(static_cast<size_t>(size) / 4);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(out.data()), size);
    return static_cast<bool>(file);
}

VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)        SDL_Log("[Vulkan ERROR] %s", data->pMessage);
    else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) SDL_Log("[Vulkan warning] %s", data->pMessage);
    return VK_FALSE;
}

// What the resource classes need from the device.
struct VkContext {
    virtual ~VkContext() = default;
    virtual VkDevice     Dev() const = 0;
    virtual VmaAllocator Allocator() const = 0;
    virtual void         Defer(std::function<void()> fn) = 0;
    virtual void         SetName(VkObjectType type, uint64_t handle, const std::string& name) = 0;
};

// ----------------------------------------------------------------------------
//  Resources
// ----------------------------------------------------------------------------
class VulkanBuffer final : public Buffer {
public:
    VulkanBuffer(VkContext* ctx, BufferDesc desc) : Buffer(std::move(desc)), m_ctx(ctx) {}
    ~VulkanBuffer() override {
        VmaAllocator a = m_ctx->Allocator();
        VkBuffer b = buffer; VmaAllocation al = alloc;
        m_ctx->Defer([a, b, al] { vmaDestroyBuffer(a, b, al); });
    }

    void Write(const void* data, uint64_t size, uint64_t offset) override {
        if (!mapped || !data || offset + size > m_desc.size) {
            SDL_Log("RHI/Vulkan: invalid Buffer::Write on '%s'", m_desc.name.c_str());
            return;
        }
        std::memcpy(static_cast<uint8_t*>(mapped) + offset, data, static_cast<size_t>(size));
        vmaFlushAllocation(m_ctx->Allocator(), alloc, offset, size);
    }

    VkBuffer      buffer = VK_NULL_HANDLE;
    VmaAllocation alloc  = nullptr;
    void*         mapped = nullptr;
private:
    VkContext* m_ctx;
};

class VulkanTexture final : public Texture {
public:
    VulkanTexture(VkContext* ctx, TextureDesc desc, bool ownsImage)
        : Texture(std::move(desc)), m_ctx(ctx), owned(ownsImage) {}
    ~VulkanTexture() override {
        if (!owned) return;
        VkDevice dev = m_ctx->Dev(); VmaAllocator a = m_ctx->Allocator();
        VkImageView v = view; VkImage i = image; VmaAllocation al = alloc;
        m_ctx->Defer([dev, a, v, i, al] { vkDestroyImageView(dev, v, nullptr); vmaDestroyImage(a, i, al); });
    }

    void SetExternal(VkImage img, VkImageView v, Format f, uint32_t w, uint32_t h) {
        image = img; view = v; layout = VK_IMAGE_LAYOUT_UNDEFINED;
        m_desc.format = f; m_desc.width = w; m_desc.height = h;
    }

    VkImage            image  = VK_NULL_HANDLE;
    VkImageView        view   = VK_NULL_HANDLE;
    VmaAllocation      alloc  = nullptr;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageLayout      layout = VK_IMAGE_LAYOUT_UNDEFINED;   // tracked by the command list
    bool               owned;
private:
    VkContext* m_ctx;
};

class VulkanSampler final : public Sampler {
public:
    VulkanSampler(VkContext* ctx, VkSampler s) : m_ctx(ctx), sampler(s) {}
    ~VulkanSampler() override {
        VkDevice dev = m_ctx->Dev(); VkSampler s = sampler;
        m_ctx->Defer([dev, s] { vkDestroySampler(dev, s, nullptr); });
    }
    VkSampler sampler;
private:
    VkContext* m_ctx;
};

class VulkanShader final : public Shader {
public:
    VulkanShader(VkContext* ctx, VkShaderModule m) : m_ctx(ctx), module(m) {}
    ~VulkanShader() override {
        VkDevice dev = m_ctx->Dev(); VkShaderModule m = module;
        m_ctx->Defer([dev, m] { vkDestroyShaderModule(dev, m, nullptr); });
    }
    VkShaderModule module;
private:
    VkContext* m_ctx;
};

class VulkanPipeline final : public Pipeline {
public:
    explicit VulkanPipeline(VkContext* ctx) : m_ctx(ctx) {}
    ~VulkanPipeline() override {
        VkDevice dev = m_ctx->Dev();
        VkPipeline p = pipeline; VkPipelineLayout l = layout; VkDescriptorSetLayout s = setLayout;
        m_ctx->Defer([dev, p, l, s] {
            vkDestroyPipeline(dev, p, nullptr);
            vkDestroyPipelineLayout(dev, l, nullptr);
            if (s != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, s, nullptr);
        });
    }
    VkPipeline            pipeline  = VK_NULL_HANDLE;
    VkPipelineLayout      layout    = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    std::vector<BindingDesc> bindings;
private:
    VkContext* m_ctx;
};

// Conservative full barrier: simple and always correct. Tighten per-pass later if a GPU capture says so.
void TransitionImage(VkCommandBuffer cmd, VulkanTexture& tex, VkImageLayout newLayout) {
    if (tex.layout == newLayout) return;
    VkImageMemoryBarrier2 b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    b.srcStageMask  = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask  = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = tex.layout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = tex.image;
    b.subresourceRange = { tex.aspect, 0, 1, 0, 1 };

    VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
    tex.layout = newLayout;
}

// ----------------------------------------------------------------------------
//  Command list
// ----------------------------------------------------------------------------
class VulkanCommandList final : public CommandList {
public:
    void Begin(VkCommandBuffer cmd) {
        m_cmd = cmd;
        m_pipeline = nullptr;
        m_inPass = false;
        m_dirty = false;
        m_targetCount = 0;
        m_depth = nullptr;
        m_ubo.fill({});
        m_tex.fill(nullptr);
        m_samp.fill(nullptr);
    }

    void End() { if (m_inPass) EndRenderPass(); }

    void BeginRenderPass(const RenderPassDesc& pass) override {
        if (m_inPass) EndRenderPass();

        std::array<VkRenderingAttachmentInfo, kMaxColorAttachments> colors{};
        uint32_t width = 0, height = 0;
        m_targetCount = std::min(pass.colorCount, kMaxColorAttachments);

        for (uint32_t i = 0; i < m_targetCount; ++i) {
            const ColorAttachment& c = pass.colors[i];
            auto* tex = static_cast<VulkanTexture*>(c.texture);
            TransitionImage(m_cmd, *tex, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            m_targets[i] = tex;

            VkRenderingAttachmentInfo& a = colors[i];
            a.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            a.imageView = tex->view;
            a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            a.loadOp = ToVk(c.loadOp);
            a.storeOp = ToVk(c.storeOp);
            for (int k = 0; k < 4; ++k) a.clearValue.color.float32[k] = c.clearColor[k];
            width = tex->GetDesc().width;
            height = tex->GetDesc().height;
        }

        VkRenderingAttachmentInfo depthInfo{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        m_depth = nullptr;
        if (pass.depth.texture) {
            auto* tex = static_cast<VulkanTexture*>(pass.depth.texture);
            TransitionImage(m_cmd, *tex, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
            m_depth = tex;
            depthInfo.imageView = tex->view;
            depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
            depthInfo.loadOp = ToVk(pass.depth.loadOp);
            depthInfo.storeOp = ToVk(pass.depth.storeOp);
            depthInfo.clearValue.depthStencil = { pass.depth.clearDepth, 0 };
            if (width == 0) { width = tex->GetDesc().width; height = tex->GetDesc().height; }
        }

        VkRenderingInfo info{ VK_STRUCTURE_TYPE_RENDERING_INFO };
        info.renderArea = { { 0, 0 }, { width, height } };
        info.layerCount = 1;
        info.colorAttachmentCount = m_targetCount;
        info.pColorAttachments = colors.data();
        info.pDepthAttachment = m_depth ? &depthInfo : nullptr;
        vkCmdBeginRendering(m_cmd, &info);
        m_inPass = true;
        m_pipeline = nullptr;

        SetViewport({ 0.0f, 0.0f, float(width), float(height), 0.0f, 1.0f });
        SetScissor({ 0, 0, width, height });
    }

    void EndRenderPass() override {
        if (!m_inPass) return;
        vkCmdEndRendering(m_cmd);
        m_inPass = false;
        m_pipeline = nullptr;

        // Render targets that are also sampled become readable once the pass is over.
        for (uint32_t i = 0; i < m_targetCount; ++i) {
            if (Any(m_targets[i]->GetDesc().usage & TextureUsage::Sampled))
                TransitionImage(m_cmd, *m_targets[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        if (m_depth && Any(m_depth->GetDesc().usage & TextureUsage::Sampled))
            TransitionImage(m_cmd, *m_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        m_targetCount = 0;
        m_depth = nullptr;
    }

    void SetViewport(const Viewport& v) override {
        // Negative height flips Y so clip space is Y-up, matching Metal.
        VkViewport vp{ v.x, v.y + v.height, v.width, -v.height, v.minDepth, v.maxDepth };
        vkCmdSetViewport(m_cmd, 0, 1, &vp);
    }

    void SetScissor(const Rect& r) override {
        VkRect2D sc{ { r.x, r.y }, { r.width, r.height } };
        vkCmdSetScissor(m_cmd, 0, 1, &sc);
    }

    void SetPipeline(Pipeline* pipeline) override {
        m_pipeline = static_cast<VulkanPipeline*>(pipeline);
        vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->pipeline);
        m_dirty = true;
    }

    void SetVertexBuffer(uint32_t slot, Buffer* buffer, uint64_t offset) override {
        VkBuffer b = static_cast<VulkanBuffer*>(buffer)->buffer;
        VkDeviceSize o = offset;
        vkCmdBindVertexBuffers(m_cmd, slot, 1, &b, &o);
    }

    void SetIndexBuffer(Buffer* buffer, IndexType type, uint64_t offset) override {
        vkCmdBindIndexBuffer(m_cmd, static_cast<VulkanBuffer*>(buffer)->buffer, offset,
                             type == IndexType::UInt32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
    }

    void SetUniformBuffer(uint32_t slot, Buffer* buffer, uint64_t offset, uint64_t size) override {
        if (slot >= kMaxSlotsPerKind) return;
        m_ubo[slot] = { static_cast<VulkanBuffer*>(buffer), offset, size };
        m_dirty = true;
    }

    void SetTexture(uint32_t slot, Texture* texture) override {
        if (slot >= kMaxSlotsPerKind) return;
        m_tex[slot] = static_cast<VulkanTexture*>(texture);
        m_dirty = true;
    }

    void SetSampler(uint32_t slot, Sampler* sampler) override {
        if (slot >= kMaxSlotsPerKind) return;
        m_samp[slot] = static_cast<VulkanSampler*>(sampler);
        m_dirty = true;
    }

    void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) override {
        if (!m_pipeline || !FlushDescriptors()) return;
        vkCmdDraw(m_cmd, vertexCount, instanceCount, firstVertex, firstInstance);
    }

    void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex,
                     int32_t vertexOffset, uint32_t firstInstance) override {
        if (!m_pipeline || !FlushDescriptors()) return;
        vkCmdDrawIndexed(m_cmd, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
    }

private:
    struct UniformBinding { VulkanBuffer* buffer = nullptr; uint64_t offset = 0; uint64_t size = 0; };

    // Push every descriptor the bound pipeline declares. Returns false (draw skipped) if one is unbound.
    bool FlushDescriptors() {
        if (!m_dirty) return true;
        const auto& decls = m_pipeline->bindings;
        if (decls.empty()) { m_dirty = false; return true; }

        constexpr size_t kMax = kMaxSlotsPerKind * 3;
        std::array<VkWriteDescriptorSet, kMax>   writes{};
        std::array<VkDescriptorBufferInfo, kMax> bufInfos{};
        std::array<VkDescriptorImageInfo, kMax>  imgInfos{};
        uint32_t n = 0;

        for (const BindingDesc& d : decls) {
            VkWriteDescriptorSet& w = writes[n];
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstBinding = VulkanBindingIndex(d.type, d.slot);
            w.descriptorCount = 1;
            w.descriptorType = ToVk(d.type);

            switch (d.type) {
                case BindingType::UniformBuffer: {
                    const UniformBinding& u = m_ubo[d.slot];
                    if (!u.buffer) { SDL_Log("RHI/Vulkan: uniform buffer slot %u not bound, draw skipped", d.slot); return false; }
                    bufInfos[n] = { u.buffer->buffer, u.offset, u.size ? u.size : VK_WHOLE_SIZE };
                    w.pBufferInfo = &bufInfos[n];
                    break;
                }
                case BindingType::Texture: {
                    VulkanTexture* t = m_tex[d.slot];
                    if (!t) { SDL_Log("RHI/Vulkan: texture slot %u not bound, draw skipped", d.slot); return false; }
                    imgInfos[n] = { VK_NULL_HANDLE, t->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
                    w.pImageInfo = &imgInfos[n];
                    break;
                }
                case BindingType::Sampler: {
                    VulkanSampler* s = m_samp[d.slot];
                    if (!s) { SDL_Log("RHI/Vulkan: sampler slot %u not bound, draw skipped", d.slot); return false; }
                    imgInfos[n] = { s->sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
                    w.pImageInfo = &imgInfos[n];
                    break;
                }
            }
            ++n;
        }

        vkCmdPushDescriptorSetKHR(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->layout, 0, n, writes.data());
        m_dirty = false;
        return true;
    }

    VkCommandBuffer m_cmd = VK_NULL_HANDLE;
    VulkanPipeline* m_pipeline = nullptr;
    bool            m_inPass = false;
    bool            m_dirty = false;

    std::array<VulkanTexture*, kMaxColorAttachments> m_targets{};
    uint32_t       m_targetCount = 0;
    VulkanTexture* m_depth = nullptr;

    std::array<UniformBinding, kMaxSlotsPerKind>  m_ubo{};
    std::array<VulkanTexture*, kMaxSlotsPerKind>  m_tex{};
    std::array<VulkanSampler*, kMaxSlotsPerKind>  m_samp{};
};

// ----------------------------------------------------------------------------
//  Device
// ----------------------------------------------------------------------------
class VulkanDevice final : public Device, public VkContext {
public:
    explicit VulkanDevice(const DeviceDesc& desc)
        : m_desc(desc), m_backbuffer(this, TextureDesc{ 1, 1, Format::BGRA8_sRGB, TextureUsage::RenderTarget, "Backbuffer" }, false) {}

    ~VulkanDevice() override { Destroy(); }

    // ---- VkContext ----------------------------------------------------------
    VkDevice     Dev() const override { return m_device; }
    VmaAllocator Allocator() const override { return m_allocator; }

    void Defer(std::function<void()> fn) override {
        if (m_serial <= m_completed) fn();   // nothing in flight can be using it
        else m_deferred.emplace_back(m_serial, std::move(fn));
    }

    void SetName(VkObjectType type, uint64_t handle, const std::string& name) override {
        if (!m_debugUtils || name.empty() || !vkSetDebugUtilsObjectNameEXT) return;
        VkDebugUtilsObjectNameInfoEXT info{ VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT };
        info.objectType = type;
        info.objectHandle = handle;
        info.pObjectName = name.c_str();
        vkSetDebugUtilsObjectNameEXT(m_device, &info);
    }

    // ---- Init ---------------------------------------------------------------
    bool Init() {
        if (!m_desc.window) { SDL_Log("RHI/Vulkan: no window"); return false; }

        auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
        if (!gipa) { SDL_Log("RHI/Vulkan: SDL has no Vulkan loader (PrepareBackend not called?)"); return false; }
        volkInitializeCustom(gipa);

        return CreateInstance() && CreateSurface() && PickPhysicalDevice() && CreateLogicalDevice() &&
               CreateAllocator() && CreateFrameResources() && CreateSwapchain();
    }

    Backend     GetBackend() const override { return Backend::Vulkan; }
    const char* GetDeviceName() const override { return m_deviceName.c_str(); }

    // ---- Resources ----------------------------------------------------------
    BufferPtr CreateBuffer(const BufferDesc& desc, const void* initialData) override {
        const bool upload = desc.memory == MemoryType::Upload;

        VkBufferUsageFlags usage = 0;
        if (Any(desc.usage & BufferUsage::Vertex))  usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        if (Any(desc.usage & BufferUsage::Index))   usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        if (Any(desc.usage & BufferUsage::Uniform)) usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        if (Any(desc.usage & BufferUsage::Storage)) usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (!upload) usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;

        VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bi.size = desc.size;
        bi.usage = usage;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VmaAllocationCreateInfo ai{};
        if (upload) {
            ai.usage = VMA_MEMORY_USAGE_AUTO;
            ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        } else {
            ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        }

        auto result = std::make_unique<VulkanBuffer>(this, desc);
        VmaAllocationInfo info{};
        if (!Check(vmaCreateBuffer(m_allocator, &bi, &ai, &result->buffer, &result->alloc, &info), "vmaCreateBuffer")) {
            result->buffer = VK_NULL_HANDLE; result->alloc = nullptr;   // nothing to free
            return nullptr;
        }
        result->mapped = upload ? info.pMappedData : nullptr;
        SetName(VK_OBJECT_TYPE_BUFFER, reinterpret_cast<uint64_t>(result->buffer), desc.name);

        if (initialData) {
            if (upload) {
                result->Write(initialData, desc.size, 0);
            } else {
                Staging st = CreateStaging(initialData, desc.size);
                ImmediateSubmit([&](VkCommandBuffer cmd) {
                    VkBufferCopy region{ 0, 0, desc.size };
                    vkCmdCopyBuffer(cmd, st.buffer, result->buffer, 1, &region);
                });
                vmaDestroyBuffer(m_allocator, st.buffer, st.alloc);
            }
        }
        return result;
    }

    TexturePtr CreateTexture(const TextureDesc& desc, const void* initialData) override {
        const VkFormat format = ToVk(desc.format);
        if (format == VK_FORMAT_UNDEFINED) { SDL_Log("RHI/Vulkan: unsupported texture format"); return nullptr; }
        const bool depth = IsDepthFormat(desc.format);

        VkImageUsageFlags usage = 0;
        if (Any(desc.usage & TextureUsage::Sampled))      usage |= VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (Any(desc.usage & TextureUsage::RenderTarget)) usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (Any(desc.usage & TextureUsage::DepthStencil)) usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (initialData) usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;

        VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = format;
        ii.extent = { desc.width, desc.height, 1 };
        ii.mipLevels = 1;
        ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = usage;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VmaAllocationCreateInfo ai{};
        ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

        auto tex = std::make_unique<VulkanTexture>(this, desc, true);
        tex->aspect = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        if (!Check(vmaCreateImage(m_allocator, &ii, &ai, &tex->image, &tex->alloc, nullptr), "vmaCreateImage")) {
            tex->owned = false;
            return nullptr;
        }

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = tex->image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = format;
        vi.subresourceRange = { tex->aspect, 0, 1, 0, 1 };
        if (!Check(vkCreateImageView(m_device, &vi, nullptr, &tex->view), "vkCreateImageView")) return nullptr;
        SetName(VK_OBJECT_TYPE_IMAGE, reinterpret_cast<uint64_t>(tex->image), desc.name);

        if (initialData) {
            const uint64_t bytes = uint64_t(desc.width) * desc.height * FormatSize(desc.format);
            Staging st = CreateStaging(initialData, bytes);
            ImmediateSubmit([&](VkCommandBuffer cmd) {
                TransitionImage(cmd, *tex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                VkBufferImageCopy region{};
                region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                region.imageExtent = { desc.width, desc.height, 1 };
                vkCmdCopyBufferToImage(cmd, st.buffer, tex->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                if (Any(desc.usage & TextureUsage::Sampled))
                    TransitionImage(cmd, *tex, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            });
            vmaDestroyBuffer(m_allocator, st.buffer, st.alloc);
        }
        return tex;
    }

    SamplerPtr CreateSampler(const SamplerDesc& desc) override {
        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = ToVk(desc.magFilter);
        si.minFilter = ToVk(desc.minFilter);
        si.mipmapMode = desc.mipFilter == Filter::Nearest ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.addressModeU = ToVk(desc.addressU);
        si.addressModeV = ToVk(desc.addressV);
        si.addressModeW = ToVk(desc.addressU);
        si.minLod = 0.0f;
        si.maxLod = VK_LOD_CLAMP_NONE;
        si.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;

        VkSampler s = VK_NULL_HANDLE;
        if (!Check(vkCreateSampler(m_device, &si, nullptr, &s), "vkCreateSampler")) return nullptr;
        SetName(VK_OBJECT_TYPE_SAMPLER, reinterpret_cast<uint64_t>(s), desc.name);
        return std::make_unique<VulkanSampler>(this, s);
    }

    ShaderPtr CreateShader(const std::string& name) override {
        const std::string path = m_desc.shaderDirectory + "/" + name + ".spv";
        std::vector<uint32_t> code;
        if (!ReadSpirv(path, code)) { SDL_Log("RHI/Vulkan: cannot read %s", path.c_str()); return nullptr; }

        VkShaderModuleCreateInfo mi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        mi.codeSize = code.size() * sizeof(uint32_t);
        mi.pCode = code.data();
        VkShaderModule module = VK_NULL_HANDLE;
        if (!Check(vkCreateShaderModule(m_device, &mi, nullptr, &module), "vkCreateShaderModule")) return nullptr;
        SetName(VK_OBJECT_TYPE_SHADER_MODULE, reinterpret_cast<uint64_t>(module), name);
        return std::make_unique<VulkanShader>(this, module);
    }

    PipelinePtr CreatePipeline(const PipelineDesc& desc) override {
        auto* shader = static_cast<VulkanShader*>(desc.shader);
        if (!shader) { SDL_Log("RHI/Vulkan: pipeline '%s' has no shader", desc.name.c_str()); return nullptr; }
        if (desc.bindings.size() > kMaxSlotsPerKind * 3) { SDL_Log("RHI/Vulkan: too many bindings"); return nullptr; }

        auto pipe = std::make_unique<VulkanPipeline>(this);
        pipe->bindings = desc.bindings;

        // Push-descriptor set layout (set 0)
        std::vector<VkDescriptorSetLayoutBinding> setBindings;
        for (const BindingDesc& b : desc.bindings) {
            VkDescriptorSetLayoutBinding lb{};
            lb.binding = VulkanBindingIndex(b.type, b.slot);
            lb.descriptorType = ToVk(b.type);
            lb.descriptorCount = 1;
            lb.stageFlags = ToVk(b.stages);
            setBindings.push_back(lb);
        }
        if (!setBindings.empty()) {
            VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
            li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
            li.bindingCount = static_cast<uint32_t>(setBindings.size());
            li.pBindings = setBindings.data();
            if (!Check(vkCreateDescriptorSetLayout(m_device, &li, nullptr, &pipe->setLayout), "vkCreateDescriptorSetLayout")) return nullptr;
        }

        VkPipelineLayoutCreateInfo pl{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pl.setLayoutCount = pipe->setLayout ? 1 : 0;
        pl.pSetLayouts = pipe->setLayout ? &pipe->setLayout : nullptr;
        if (!Check(vkCreatePipelineLayout(m_device, &pl, nullptr, &pipe->layout), "vkCreatePipelineLayout")) return nullptr;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = shader->module;
        stages[0].pName = desc.vertexEntry.c_str();
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = shader->module;
        stages[1].pName = desc.fragmentEntry.c_str();

        std::vector<VkVertexInputBindingDescription> vbs;
        for (size_t i = 0; i < desc.vertexBuffers.size(); ++i)
            vbs.push_back({ uint32_t(i), desc.vertexBuffers[i].stride,
                            desc.vertexBuffers[i].perInstance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX });
        std::vector<VkVertexInputAttributeDescription> vas;
        for (const VertexAttribute& a : desc.vertexAttributes)
            vas.push_back({ a.location, a.bufferSlot, ToVk(a.format), a.offset });

        VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        vi.vertexBindingDescriptionCount = static_cast<uint32_t>(vbs.size());
        vi.pVertexBindingDescriptions = vbs.data();
        vi.vertexAttributeDescriptionCount = static_cast<uint32_t>(vas.size());
        vi.pVertexAttributeDescriptions = vas.data();

        VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
        ia.topology = ToVk(desc.topology);

        VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
        vp.viewportCount = 1;
        vp.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = ToVk(desc.cullMode);
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;   // with the flipped viewport: CCW on screen
        rs.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
        ds.depthTestEnable = desc.depthTest ? VK_TRUE : VK_FALSE;
        ds.depthWriteEnable = (desc.depthTest && desc.depthWrite) ? VK_TRUE : VK_FALSE;
        ds.depthCompareOp = ToVk(desc.depthCompare);

        VkPipelineColorBlendAttachmentState cba{};
        cba.blendEnable = desc.blend.enable ? VK_TRUE : VK_FALSE;
        cba.srcColorBlendFactor = ToVk(desc.blend.srcColor);
        cba.dstColorBlendFactor = ToVk(desc.blend.dstColor);
        cba.colorBlendOp = ToVk(desc.blend.colorOp);
        cba.srcAlphaBlendFactor = ToVk(desc.blend.srcAlpha);
        cba.dstAlphaBlendFactor = ToVk(desc.blend.dstAlpha);
        cba.alphaBlendOp = ToVk(desc.blend.alphaOp);
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        std::vector<VkPipelineColorBlendAttachmentState> blendAtts(desc.colorFormats.size(), cba);

        VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
        cb.attachmentCount = static_cast<uint32_t>(blendAtts.size());
        cb.pAttachments = blendAtts.data();

        const VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dyn{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynamicStates;

        std::vector<VkFormat> colorFormats;
        for (Format f : desc.colorFormats) colorFormats.push_back(ToVk(f));
        VkPipelineRenderingCreateInfo rendering{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
        rendering.colorAttachmentCount = static_cast<uint32_t>(colorFormats.size());
        rendering.pColorAttachmentFormats = colorFormats.data();
        rendering.depthAttachmentFormat = desc.depthFormat != Format::Undefined ? ToVk(desc.depthFormat) : VK_FORMAT_UNDEFINED;

        VkGraphicsPipelineCreateInfo gp{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
        gp.pNext = &rendering;
        gp.stageCount = 2;
        gp.pStages = stages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &ia;
        gp.pViewportState = &vp;
        gp.pRasterizationState = &rs;
        gp.pMultisampleState = &ms;
        gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &dyn;
        gp.layout = pipe->layout;
        gp.renderPass = VK_NULL_HANDLE;   // dynamic rendering

        if (!Check(vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &gp, nullptr, &pipe->pipeline), "vkCreateGraphicsPipelines"))
            return nullptr;
        SetName(VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<uint64_t>(pipe->pipeline), desc.name);
        return pipe;
    }

    // ---- Frame --------------------------------------------------------------
    CommandList* BeginFrame() override {
        if (m_frameActive) return &m_cmdList;
        if (!EnsureSwapchain()) return nullptr;

        Frame& f = m_frames[m_frameIndex];
        vkWaitForFences(m_device, 1, &f.fence, VK_TRUE, UINT64_MAX);
        m_completed = std::max(m_completed, m_slotSerial[m_frameIndex]);
        CollectGarbage();

        uint32_t imageIndex = 0;
        VkResult r = vkAcquireNextImageKHR(m_device, m_swapchain, UINT64_MAX, f.acquire, VK_NULL_HANDLE, &imageIndex);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) { m_swapchainDirty = true; return nullptr; }
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { Check(r, "vkAcquireNextImageKHR"); return nullptr; }
        if (r == VK_SUBOPTIMAL_KHR) m_swapchainDirty = true;   // rebuild next frame

        vkResetFences(m_device, 1, &f.fence);
        vkResetCommandPool(m_device, f.pool, 0);

        VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(f.cmd, &bi);

        ++m_serial;
        m_slotSerial[m_frameIndex] = m_serial;

        m_imageIndex = imageIndex;
        m_backbuffer.SetExternal(m_swapImages[imageIndex], m_swapViews[imageIndex], m_backbufferFormat,
                                 m_extent.width, m_extent.height);
        m_cmdList.Begin(f.cmd);
        m_frameActive = true;
        return &m_cmdList;
    }

    void EndFrame() override {
        if (!m_frameActive) return;
        Frame& f = m_frames[m_frameIndex];

        m_cmdList.End();
        TransitionImage(f.cmd, m_backbuffer, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        vkEndCommandBuffer(f.cmd);

        VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
        wait.semaphore = f.acquire;
        wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSemaphoreSubmitInfo signal{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
        signal.semaphore = m_renderFinished[m_imageIndex];
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkCommandBufferSubmitInfo cbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
        cbi.commandBuffer = f.cmd;

        VkSubmitInfo2 si{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
        si.waitSemaphoreInfoCount = 1;
        si.pWaitSemaphoreInfos = &wait;
        si.commandBufferInfoCount = 1;
        si.pCommandBufferInfos = &cbi;
        si.signalSemaphoreInfoCount = 1;
        si.pSignalSemaphoreInfos = &signal;
        Check(vkQueueSubmit2(m_queue, 1, &si, f.fence), "vkQueueSubmit2");

        VkPresentInfoKHR pi{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &m_renderFinished[m_imageIndex];
        pi.swapchainCount = 1;
        pi.pSwapchains = &m_swapchain;
        pi.pImageIndices = &m_imageIndex;
        VkResult r = vkQueuePresentKHR(m_queue, &pi);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) m_swapchainDirty = true;
        else if (r != VK_SUCCESS) Check(r, "vkQueuePresentKHR");

        m_frameIndex = (m_frameIndex + 1) % kFramesInFlight;
        m_frameActive = false;
    }

    Texture* GetBackbuffer() override { return &m_backbuffer; }
    Format   GetBackbufferFormat() const override { return m_backbufferFormat; }
    uint32_t GetBackbufferWidth() const override { return m_extent.width; }
    uint32_t GetBackbufferHeight() const override { return m_extent.height; }
    uint32_t GetFrameIndex() const override { return m_frameIndex; }

    void WaitIdle() override {
        if (!m_device) return;
        vkDeviceWaitIdle(m_device);
        m_completed = m_serial;
        CollectGarbage();
    }

private:
    struct Frame {
        VkCommandPool   pool    = VK_NULL_HANDLE;
        VkCommandBuffer cmd     = VK_NULL_HANDLE;
        VkFence         fence   = VK_NULL_HANDLE;
        VkSemaphore     acquire = VK_NULL_HANDLE;
    };
    struct Staging { VkBuffer buffer = VK_NULL_HANDLE; VmaAllocation alloc = nullptr; };

    void CollectGarbage() {
        for (size_t i = 0; i < m_deferred.size();) {
            if (m_deferred[i].first <= m_completed) {
                m_deferred[i].second();
                m_deferred.erase(m_deferred.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }

    // ---- Creation steps -----------------------------------------------------
    bool CreateInstance() {
        uint32_t count = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
        auto hasExt = [&](const char* n) {
            for (const auto& p : available) if (!std::strcmp(p.extensionName, n)) return true;
            return false;
        };

        Uint32 sdlCount = 0;
        const char* const* sdlExts = SDL_Vulkan_GetInstanceExtensions(&sdlCount);
        if (!sdlExts) { SDL_Log("RHI/Vulkan: SDL_Vulkan_GetInstanceExtensions failed: %s", SDL_GetError()); return false; }
        std::vector<const char*> extensions(sdlExts, sdlExts + sdlCount);
        auto addExt = [&](const char* n) {
            for (const char* e : extensions) if (!std::strcmp(e, n)) return;
            extensions.push_back(n);
        };

        VkInstanceCreateFlags flags = 0;
        if (hasExt(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {   // required to see MoltenVK
            addExt(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }
        if (hasExt(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            addExt(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            m_debugUtils = true;
        }

        std::vector<const char*> layers;
        if (m_desc.validation) {
            uint32_t lc = 0;
            vkEnumerateInstanceLayerProperties(&lc, nullptr);
            std::vector<VkLayerProperties> lp(lc);
            vkEnumerateInstanceLayerProperties(&lc, lp.data());
            for (const auto& l : lp) {
                if (!std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation")) { layers.push_back("VK_LAYER_KHRONOS_validation"); break; }
            }
            if (layers.empty()) SDL_Log("RHI/Vulkan: validation requested but VK_LAYER_KHRONOS_validation not found");
        }

        VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
        app.pApplicationName = m_desc.appName.c_str();
        app.pEngineName = "SAGE";
        app.apiVersion = VK_API_VERSION_1_3;

        VkInstanceCreateInfo ci{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
        ci.flags = flags;
        ci.pApplicationInfo = &app;
        ci.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        ci.ppEnabledExtensionNames = extensions.data();
        ci.enabledLayerCount = static_cast<uint32_t>(layers.size());
        ci.ppEnabledLayerNames = layers.data();
        if (!Check(vkCreateInstance(&ci, nullptr, &m_instance), "vkCreateInstance")) return false;
        volkLoadInstance(m_instance);

        if (!layers.empty() && m_debugUtils) {
            VkDebugUtilsMessengerCreateInfoEXT mi{ VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
            mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            mi.pfnUserCallback = DebugCallback;
            vkCreateDebugUtilsMessengerEXT(m_instance, &mi, nullptr, &m_messenger);
            SDL_Log("RHI/Vulkan: validation layer enabled");
        }
        return true;
    }

    bool CreateSurface() {
        if (!SDL_Vulkan_CreateSurface(m_desc.window, m_instance, nullptr, &m_surface)) {
            SDL_Log("RHI/Vulkan: SDL_Vulkan_CreateSurface failed: %s (is SDL_WINDOW_VULKAN set?)", SDL_GetError());
            return false;
        }
        return true;
    }

    bool PickPhysicalDevice() {
        uint32_t count = 0;
        vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
        if (count == 0) { SDL_Log("RHI/Vulkan: no Vulkan devices found"); return false; }
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(m_instance, &count, devices.data());

        int bestScore = -1;
        for (VkPhysicalDevice pd : devices) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(pd, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) continue;

            uint32_t ec = 0;
            vkEnumerateDeviceExtensionProperties(pd, nullptr, &ec, nullptr);
            std::vector<VkExtensionProperties> exts(ec);
            vkEnumerateDeviceExtensionProperties(pd, nullptr, &ec, exts.data());
            auto has = [&](const char* n) {
                for (const auto& e : exts) if (!std::strcmp(e.extensionName, n)) return true;
                return false;
            };
            if (!has(VK_KHR_SWAPCHAIN_EXTENSION_NAME) || !has(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME)) continue;

            VkPhysicalDeviceVulkan13Features f13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
            VkPhysicalDeviceFeatures2 f2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
            f2.pNext = &f13;
            vkGetPhysicalDeviceFeatures2(pd, &f2);
            if (!f13.dynamicRendering || !f13.synchronization2) continue;

            uint32_t qc = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &qc, nullptr);
            std::vector<VkQueueFamilyProperties> qprops(qc);
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &qc, qprops.data());
            int family = -1;
            for (uint32_t i = 0; i < qc; ++i) {
                VkBool32 present = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, m_surface, &present);
                if ((qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) { family = int(i); break; }
            }
            if (family < 0) continue;

            int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 1000
                      : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 100 : 10;
            if (score > bestScore) {
                bestScore = score;
                m_phys = pd;
                m_queueFamily = static_cast<uint32_t>(family);
                m_deviceName = props.deviceName;
                m_hasPortabilitySubset = has("VK_KHR_portability_subset");
            }
        }
        if (!m_phys) { SDL_Log("RHI/Vulkan: no device with Vulkan 1.3 (dynamic rendering, synchronization2, push descriptors)"); return false; }
        SDL_Log("RHI: Vulkan device '%s'", m_deviceName.c_str());
        return true;
    }

    bool CreateLogicalDevice() {
        std::vector<const char*> exts = { VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME };
        if (m_hasPortabilitySubset) exts.push_back("VK_KHR_portability_subset");   // mandatory when present

        VkPhysicalDeviceVulkan13Features f13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
        f13.dynamicRendering = VK_TRUE;
        f13.synchronization2 = VK_TRUE;
        VkPhysicalDeviceFeatures2 f2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
        f2.pNext = &f13;

        const float priority = 1.0f;
        VkDeviceQueueCreateInfo qi{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
        qi.queueFamilyIndex = m_queueFamily;
        qi.queueCount = 1;
        qi.pQueuePriorities = &priority;

        VkDeviceCreateInfo di{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
        di.pNext = &f2;
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &qi;
        di.enabledExtensionCount = static_cast<uint32_t>(exts.size());
        di.ppEnabledExtensionNames = exts.data();
        if (!Check(vkCreateDevice(m_phys, &di, nullptr, &m_device), "vkCreateDevice")) return false;

        volkLoadDevice(m_device);
        vkGetDeviceQueue(m_device, m_queueFamily, 0, &m_queue);
        return true;
    }

    bool CreateAllocator() {
        VmaVulkanFunctions fn{};
        fn.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
        fn.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

        VmaAllocatorCreateInfo ai{};
        ai.physicalDevice = m_phys;
        ai.device = m_device;
        ai.instance = m_instance;
        ai.vulkanApiVersion = VK_API_VERSION_1_3;
        ai.pVulkanFunctions = &fn;
        return Check(vmaCreateAllocator(&ai, &m_allocator), "vmaCreateAllocator");
    }

    bool CreateFrameResources() {
        for (Frame& f : m_frames) {
            VkCommandPoolCreateInfo pi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
            pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
            pi.queueFamilyIndex = m_queueFamily;
            if (!Check(vkCreateCommandPool(m_device, &pi, nullptr, &f.pool), "vkCreateCommandPool")) return false;

            VkCommandBufferAllocateInfo ai{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
            ai.commandPool = f.pool;
            ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            ai.commandBufferCount = 1;
            if (!Check(vkAllocateCommandBuffers(m_device, &ai, &f.cmd), "vkAllocateCommandBuffers")) return false;

            VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
            fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (!Check(vkCreateFence(m_device, &fi, nullptr, &f.fence), "vkCreateFence")) return false;

            VkSemaphoreCreateInfo si{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            if (!Check(vkCreateSemaphore(m_device, &si, nullptr, &f.acquire), "vkCreateSemaphore")) return false;
        }

        VkCommandPoolCreateInfo pi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pi.queueFamilyIndex = m_queueFamily;
        if (!Check(vkCreateCommandPool(m_device, &pi, nullptr, &m_immPool), "vkCreateCommandPool")) return false;
        VkCommandBufferAllocateInfo ai{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        ai.commandPool = m_immPool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (!Check(vkAllocateCommandBuffers(m_device, &ai, &m_immCmd), "vkAllocateCommandBuffers")) return false;
        VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        return Check(vkCreateFence(m_device, &fi, nullptr, &m_immFence), "vkCreateFence");
    }

    // ---- Swapchain ----------------------------------------------------------
    void DestroySwapchainViews() {
        for (VkImageView v : m_swapViews) vkDestroyImageView(m_device, v, nullptr);
        m_swapViews.clear();
        for (VkSemaphore s : m_renderFinished) vkDestroySemaphore(m_device, s, nullptr);
        m_renderFinished.clear();
    }

    bool CreateSwapchain() {
        VkSurfaceCapabilitiesKHR caps{};
        if (!Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_phys, m_surface, &caps), "surface capabilities")) return false;

        // Format first, so GetBackbufferFormat() is valid even while the window is minimized.
        uint32_t fc = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(m_phys, m_surface, &fc, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(fc);
        vkGetPhysicalDeviceSurfaceFormatsKHR(m_phys, m_surface, &fc, formats.data());

        const VkFormat preferred[] = { VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB,
                                       VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
        VkSurfaceFormatKHR chosen{};
        bool found = false;
        for (VkFormat p : preferred) {
            for (const auto& f : formats) {
                if (f.format == p && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { chosen = f; found = true; break; }
            }
            if (found) break;
        }
        if (!found) { SDL_Log("RHI/Vulkan: no supported swapchain format"); return false; }
        m_backbufferFormat = FromVk(chosen.format);

        VkExtent2D extent = caps.currentExtent;
        if (extent.width == 0xFFFFFFFFu) {
            int w = 0, h = 0;
            SDL_GetWindowSizeInPixels(m_desc.window, &w, &h);
            extent.width  = std::clamp(uint32_t(std::max(w, 0)), caps.minImageExtent.width,  caps.maxImageExtent.width);
            extent.height = std::clamp(uint32_t(std::max(h, 0)), caps.minImageExtent.height, caps.maxImageExtent.height);
        }
        if (extent.width == 0 || extent.height == 0) {   // minimized
            m_swapchainUsable = false;
            return true;
        }

        uint32_t pc = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(m_phys, m_surface, &pc, nullptr);
        std::vector<VkPresentModeKHR> modes(pc);
        vkGetPhysicalDeviceSurfacePresentModesKHR(m_phys, m_surface, &pc, modes.data());
        auto hasMode = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
        VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
        if (!m_desc.vsync) {
            if (hasMode(VK_PRESENT_MODE_MAILBOX_KHR))        mode = VK_PRESENT_MODE_MAILBOX_KHR;
            else if (hasMode(VK_PRESENT_MODE_IMMEDIATE_KHR)) mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
        }

        vkDeviceWaitIdle(m_device);
        DestroySwapchainViews();

        uint32_t imageCount = caps.minImageCount + 1;
        if (caps.maxImageCount > 0) imageCount = std::min(imageCount, caps.maxImageCount);

        VkSwapchainCreateInfoKHR si{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
        si.surface = m_surface;
        si.minImageCount = imageCount;
        si.imageFormat = chosen.format;
        si.imageColorSpace = chosen.colorSpace;
        si.imageExtent = extent;
        si.imageArrayLayers = 1;
        si.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        si.preTransform = caps.currentTransform;
        si.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        si.presentMode = mode;
        si.clipped = VK_TRUE;
        si.oldSwapchain = m_swapchain;

        VkSwapchainKHR newChain = VK_NULL_HANDLE;
        if (!Check(vkCreateSwapchainKHR(m_device, &si, nullptr, &newChain), "vkCreateSwapchainKHR")) return false;
        if (m_swapchain != VK_NULL_HANDLE) vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
        m_swapchain = newChain;
        m_extent = extent;

        uint32_t n = 0;
        vkGetSwapchainImagesKHR(m_device, m_swapchain, &n, nullptr);
        m_swapImages.resize(n);
        vkGetSwapchainImagesKHR(m_device, m_swapchain, &n, m_swapImages.data());

        for (VkImage img : m_swapImages) {
            VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
            vi.image = img;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = chosen.format;
            vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            VkImageView view = VK_NULL_HANDLE;
            if (!Check(vkCreateImageView(m_device, &vi, nullptr, &view), "swapchain image view")) return false;
            m_swapViews.push_back(view);

            VkSemaphoreCreateInfo sci{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            VkSemaphore sem = VK_NULL_HANDLE;
            if (!Check(vkCreateSemaphore(m_device, &sci, nullptr, &sem), "vkCreateSemaphore")) return false;
            m_renderFinished.push_back(sem);
        }

        m_swapchainDirty = false;
        m_swapchainUsable = true;
        return true;
    }

    bool EnsureSwapchain() {
        bool need = (m_swapchain == VK_NULL_HANDLE) || m_swapchainDirty;
        if (!need) {
            VkSurfaceCapabilitiesKHR caps{};
            vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_phys, m_surface, &caps);
            if (caps.currentExtent.width != 0xFFFFFFFFu &&
                (caps.currentExtent.width != m_extent.width || caps.currentExtent.height != m_extent.height))
                need = true;   // window was resized
        }
        if (need && !CreateSwapchain()) return false;
        return m_swapchain != VK_NULL_HANDLE && m_swapchainUsable;
    }

    // ---- Immediate uploads --------------------------------------------------
    Staging CreateStaging(const void* data, uint64_t size) {
        VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bi.size = size;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo ai{};
        ai.usage = VMA_MEMORY_USAGE_AUTO;
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

        Staging st;
        VmaAllocationInfo info{};
        Check(vmaCreateBuffer(m_allocator, &bi, &ai, &st.buffer, &st.alloc, &info), "staging buffer");
        std::memcpy(info.pMappedData, data, static_cast<size_t>(size));
        vmaFlushAllocation(m_allocator, st.alloc, 0, VK_WHOLE_SIZE);
        return st;
    }

    template <class F>
    void ImmediateSubmit(F&& record) {
        vkResetFences(m_device, 1, &m_immFence);
        vkResetCommandPool(m_device, m_immPool, 0);

        VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(m_immCmd, &bi);
        record(m_immCmd);
        vkEndCommandBuffer(m_immCmd);

        VkCommandBufferSubmitInfo cbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
        cbi.commandBuffer = m_immCmd;
        VkSubmitInfo2 si{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
        si.commandBufferInfoCount = 1;
        si.pCommandBufferInfos = &cbi;
        Check(vkQueueSubmit2(m_queue, 1, &si, m_immFence), "vkQueueSubmit2 (upload)");
        vkWaitForFences(m_device, 1, &m_immFence, VK_TRUE, UINT64_MAX);
    }

    // ---- Teardown -----------------------------------------------------------
    void Destroy() {
        if (m_device) {
            WaitIdle();
            DestroySwapchainViews();
            if (m_swapchain) vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
            for (Frame& f : m_frames) {
                if (f.fence)   vkDestroyFence(m_device, f.fence, nullptr);
                if (f.acquire) vkDestroySemaphore(m_device, f.acquire, nullptr);
                if (f.pool)    vkDestroyCommandPool(m_device, f.pool, nullptr);
            }
            if (m_immFence) vkDestroyFence(m_device, m_immFence, nullptr);
            if (m_immPool)  vkDestroyCommandPool(m_device, m_immPool, nullptr);
            if (m_allocator) vmaDestroyAllocator(m_allocator);
            vkDestroyDevice(m_device, nullptr);
        }
        if (m_instance) {
            if (m_surface) SDL_Vulkan_DestroySurface(m_instance, m_surface, nullptr);
            if (m_messenger) vkDestroyDebugUtilsMessengerEXT(m_instance, m_messenger, nullptr);
            vkDestroyInstance(m_instance, nullptr);
        }
        m_device = VK_NULL_HANDLE;
        m_instance = VK_NULL_HANDLE;
    }

    DeviceDesc m_desc;
    std::string m_deviceName;

    VkInstance       m_instance  = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
    VkSurfaceKHR     m_surface   = VK_NULL_HANDLE;
    VkPhysicalDevice m_phys      = VK_NULL_HANDLE;
    VkDevice         m_device    = VK_NULL_HANDLE;
    VkQueue          m_queue     = VK_NULL_HANDLE;
    uint32_t         m_queueFamily = 0;
    VmaAllocator     m_allocator = nullptr;
    bool             m_debugUtils = false;
    bool             m_hasPortabilitySubset = false;

    VkSwapchainKHR           m_swapchain = VK_NULL_HANDLE;
    VkExtent2D               m_extent{ 0, 0 };
    Format                   m_backbufferFormat = Format::BGRA8_sRGB;
    std::vector<VkImage>     m_swapImages;
    std::vector<VkImageView> m_swapViews;
    std::vector<VkSemaphore> m_renderFinished;
    bool                     m_swapchainDirty = false;
    bool                     m_swapchainUsable = false;
    uint32_t                 m_imageIndex = 0;

    std::array<Frame, kFramesInFlight> m_frames;
    uint32_t m_frameIndex = 0;
    bool     m_frameActive = false;

    VkCommandPool   m_immPool  = VK_NULL_HANDLE;
    VkCommandBuffer m_immCmd   = VK_NULL_HANDLE;
    VkFence         m_immFence = VK_NULL_HANDLE;

    // Deferred destruction: an entry is freed once the frame with that serial has finished on the GPU.
    uint64_t m_serial = 0;       // serial of the newest frame that was started
    uint64_t m_completed = 0;    // newest frame known to be finished
    std::array<uint64_t, kFramesInFlight> m_slotSerial{};
    std::vector<std::pair<uint64_t, std::function<void()>>> m_deferred;

    VulkanTexture    m_backbuffer;
    VulkanCommandList m_cmdList;
};

} // namespace

std::unique_ptr<Device> CreateVulkanDevice(const DeviceDesc& desc) {
    auto device = std::make_unique<VulkanDevice>(desc);
    if (!device->Init()) return nullptr;
    return device;
}

} // namespace RHI