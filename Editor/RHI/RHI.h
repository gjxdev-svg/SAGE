#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct SDL_Window;

// ============================================================================
//  SAGE RHI: thin explicit graphics abstraction over Metal and Vulkan 1.3.
//
//  Conventions (identical on both backends, so shaders and renderers don't care):
//    * Viewport / scissor / texture origin is top-left, +Y down in pixels.
//    * Clip space is Y-up, depth 0..1 (the Vulkan backend flips the viewport to match Metal).
//    * Front face = counter-clockwise as seen on screen.
//    * Swapchain is BGRA8 sRGB. Shaders write linear colors.
//
//  Binding model (slots are per kind: uniform buffers, textures and samplers each start at 0):
//    Metal  : slot N -> [[buffer(N)]] / [[texture(N)]] / [[sampler(N)]]  (Slang numbers each kind
//             in declaration order).
//    Vulkan : one push-descriptor set 0.  uniform buffer N -> binding N,
//             texture N -> binding 16 + N, sampler N -> binding 32 + N.
//             In Slang write [[vk::binding(16 + N, 0)]] etc. (see Shaders/Textured.slang).
//    Every pipeline lists the bindings it uses in PipelineDesc::bindings.
//
//  Vertex attributes use the shader's input locations 0..N (struct field order in Slang).
//  Metal vertex buffers live at buffer indices kMetalVertexBufferBase + slot, so they never
//  collide with uniform buffers.
//
//  Lifetime: destroy GPU resources (Buffer, Texture, ...) before the Device. Destroying a
//  resource that is still in use by an in-flight frame is safe (Vulkan defers the free).
//  Not thread-safe: use from the thread that runs the main loop.
// ============================================================================

namespace RHI {

enum class Backend : uint8_t { Metal, Vulkan };
const char* BackendName(Backend backend);

constexpr uint32_t kFramesInFlight         = 2;
constexpr uint32_t kMaxColorAttachments    = 4;
constexpr uint32_t kMaxVertexBuffers       = 4;
constexpr uint32_t kMaxSlotsPerKind        = 8;
constexpr uint32_t kVulkanTextureBindingBase = 16;
constexpr uint32_t kVulkanSamplerBindingBase = 32;
constexpr uint32_t kMetalVertexBufferBase    = 24;

#define SAGE_RHI_FLAGS(T)                                                                              \
    constexpr T operator|(T a, T b) { return static_cast<T>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b)); } \
    constexpr T operator&(T a, T b) { return static_cast<T>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b)); } \
    constexpr bool Any(T v) { return static_cast<uint32_t>(v) != 0; }

// ---------------------------------------------------------------------------
//  Enums
// ---------------------------------------------------------------------------
enum class Format : uint8_t {
    Undefined,
    R8_UNorm,
    RGBA8_UNorm, RGBA8_sRGB,
    BGRA8_UNorm, BGRA8_sRGB,
    R32_Float, RG32_Float, RGB32_Float, RGBA32_Float,   // RGB32_Float: vertex data only
    RGBA16_Float,
    D32_Float
};
bool     IsDepthFormat(Format format);
uint32_t FormatSize(Format format);   // bytes per pixel / vertex element

enum class MemoryType : uint8_t {
    Upload,   // CPU-writable, persistently mapped (uniforms, dynamic data)
    Gpu       // device-local; filled once through initialData
};

enum class BufferUsage : uint32_t { None = 0, Vertex = 1, Index = 2, Uniform = 4, Storage = 8 };
SAGE_RHI_FLAGS(BufferUsage)

enum class TextureUsage : uint32_t { None = 0, Sampled = 1, RenderTarget = 2, DepthStencil = 4 };
SAGE_RHI_FLAGS(TextureUsage)

enum class ShaderStage : uint32_t { None = 0, Vertex = 1, Fragment = 2, All = 3 };
SAGE_RHI_FLAGS(ShaderStage)

enum class Filter : uint8_t { Nearest, Linear };
enum class AddressMode : uint8_t { Repeat, ClampToEdge, MirrorRepeat };
enum class Topology : uint8_t { TriangleList, TriangleStrip, LineList, LineStrip, PointList };
enum class CullMode : uint8_t { None, Front, Back };
enum class CompareOp : uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
enum class BlendFactor : uint8_t {
    Zero, One, SrcColor, OneMinusSrcColor, DstColor, SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha
};
enum class BlendOp : uint8_t { Add, Subtract, ReverseSubtract };
enum class LoadOp : uint8_t { Load, Clear, DontCare };
enum class StoreOp : uint8_t { Store, DontCare };
enum class IndexType : uint8_t { UInt16, UInt32 };
enum class BindingType : uint8_t { UniformBuffer, Texture, Sampler };

// Vulkan binding number for a slot (Metal uses the slot directly).
inline uint32_t VulkanBindingIndex(BindingType type, uint32_t slot) {
    switch (type) {
        case BindingType::UniformBuffer: return slot;
        case BindingType::Texture:       return kVulkanTextureBindingBase + slot;
        case BindingType::Sampler:       return kVulkanSamplerBindingBase + slot;
    }
    return slot;
}

// ---------------------------------------------------------------------------
//  Descriptions
// ---------------------------------------------------------------------------
struct BufferDesc {
    uint64_t    size   = 0;
    BufferUsage usage  = BufferUsage::Vertex;
    MemoryType  memory = MemoryType::Upload;
    std::string name;
};

struct TextureDesc {
    uint32_t     width  = 1;
    uint32_t     height = 1;
    Format       format = Format::RGBA8_sRGB;
    TextureUsage usage  = TextureUsage::Sampled;
    std::string  name;
};

struct SamplerDesc {
    Filter      minFilter = Filter::Linear;
    Filter      magFilter = Filter::Linear;
    Filter      mipFilter = Filter::Linear;
    AddressMode addressU  = AddressMode::Repeat;
    AddressMode addressV  = AddressMode::Repeat;
    std::string name;
};

struct VertexBufferLayout {
    uint32_t stride      = 0;
    bool     perInstance = false;
};

struct VertexAttribute {
    uint32_t location   = 0;
    Format   format     = Format::Undefined;
    uint32_t offset     = 0;
    uint32_t bufferSlot = 0;
};

struct BindingDesc {
    BindingType type;
    uint32_t    slot;
    ShaderStage stages = ShaderStage::All;
};

struct BlendDesc {
    bool        enable   = false;
    BlendFactor srcColor = BlendFactor::SrcAlpha;
    BlendFactor dstColor = BlendFactor::OneMinusSrcAlpha;
    BlendOp     colorOp  = BlendOp::Add;
    BlendFactor srcAlpha = BlendFactor::One;
    BlendFactor dstAlpha = BlendFactor::OneMinusSrcAlpha;
    BlendOp     alphaOp  = BlendOp::Add;
};

class Shader;

struct PipelineDesc {
    Shader*     shader = nullptr;
    std::string vertexEntry   = "vertexMain";
    std::string fragmentEntry = "fragmentMain";

    std::vector<VertexBufferLayout> vertexBuffers;
    std::vector<VertexAttribute>    vertexAttributes;
    std::vector<BindingDesc>        bindings;

    std::vector<Format> colorFormats;            // one per color attachment of the pass it is used in
    Format              depthFormat = Format::Undefined;

    Topology  topology   = Topology::TriangleList;
    CullMode  cullMode   = CullMode::None;
    BlendDesc blend;                             // applied to every color attachment
    bool      depthTest  = false;
    bool      depthWrite = false;
    CompareOp depthCompare = CompareOp::Less;

    std::string name;
};

class Texture;

struct ColorAttachment {
    Texture* texture   = nullptr;                // Device::GetBackbuffer() for the screen
    LoadOp   loadOp    = LoadOp::Clear;
    StoreOp  storeOp   = StoreOp::Store;
    float    clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
};

struct DepthAttachment {
    Texture* texture    = nullptr;
    LoadOp   loadOp     = LoadOp::Clear;
    StoreOp  storeOp    = StoreOp::DontCare;
    float    clearDepth = 1.0f;
};

struct RenderPassDesc {
    ColorAttachment colors[kMaxColorAttachments];
    uint32_t        colorCount = 0;
    DepthAttachment depth;
};

struct Viewport { float x = 0, y = 0, width = 0, height = 0, minDepth = 0.0f, maxDepth = 1.0f; };
struct Rect     { int32_t x = 0, y = 0; uint32_t width = 0, height = 0; };

// ---------------------------------------------------------------------------
//  Resources
// ---------------------------------------------------------------------------
class Buffer {
public:
    virtual ~Buffer() = default;
    const BufferDesc& GetDesc() const { return m_desc; }
    // MemoryType::Upload only. Write per-frame data into a buffer that is not in use by the GPU
    // (keep kFramesInFlight copies and index them with Device::GetFrameIndex()).
    virtual void Write(const void* data, uint64_t size, uint64_t offset = 0) = 0;
protected:
    explicit Buffer(BufferDesc desc) : m_desc(std::move(desc)) {}
    BufferDesc m_desc;
};

class Texture {
public:
    virtual ~Texture() = default;
    const TextureDesc& GetDesc() const { return m_desc; }
protected:
    explicit Texture(TextureDesc desc) : m_desc(std::move(desc)) {}
    TextureDesc m_desc;
};

class Sampler {
public:
    virtual ~Sampler() = default;
protected:
    Sampler() = default;
};

// One shader module = every entry point of one .slang file (vertex + fragment together).
class Shader {
public:
    virtual ~Shader() = default;
protected:
    Shader() = default;
};

class Pipeline {
public:
    virtual ~Pipeline() = default;
protected:
    Pipeline() = default;
};

using BufferPtr   = std::unique_ptr<Buffer>;
using TexturePtr  = std::unique_ptr<Texture>;
using SamplerPtr  = std::unique_ptr<Sampler>;
using ShaderPtr   = std::unique_ptr<Shader>;
using PipelinePtr = std::unique_ptr<Pipeline>;

// ---------------------------------------------------------------------------
//  Command recording (valid between Device::BeginFrame() and Device::EndFrame())
// ---------------------------------------------------------------------------
class CommandList {
public:
    virtual ~CommandList() = default;

    // Render targets are transitioned automatically. A texture used as RenderTarget and Sampled
    // can be sampled after the pass that rendered to it has ended.
    virtual void BeginRenderPass(const RenderPassDesc& pass) = 0;
    virtual void EndRenderPass() = 0;

    // Viewport and scissor default to the full attachment at BeginRenderPass.
    virtual void SetViewport(const Viewport& viewport) = 0;
    virtual void SetScissor(const Rect& rect) = 0;

    virtual void SetPipeline(Pipeline* pipeline) = 0;
    virtual void SetVertexBuffer(uint32_t slot, Buffer* buffer, uint64_t offset = 0) = 0;
    virtual void SetIndexBuffer(Buffer* buffer, IndexType type, uint64_t offset = 0) = 0;
    virtual void SetUniformBuffer(uint32_t slot, Buffer* buffer, uint64_t offset = 0, uint64_t size = 0) = 0;
    virtual void SetTexture(uint32_t slot, Texture* texture) = 0;
    virtual void SetSampler(uint32_t slot, Sampler* sampler) = 0;

    virtual void Draw(uint32_t vertexCount, uint32_t instanceCount = 1,
                      uint32_t firstVertex = 0, uint32_t firstInstance = 0) = 0;
    virtual void DrawIndexed(uint32_t indexCount, uint32_t instanceCount = 1,
                             uint32_t firstIndex = 0, int32_t vertexOffset = 0, uint32_t firstInstance = 0) = 0;
};

// ---------------------------------------------------------------------------
//  Device: owns the GPU, the swapchain of the main window and the frame loop
// ---------------------------------------------------------------------------
struct DeviceDesc {
    SDL_Window* window    = nullptr;
    Backend     backend   = Backend::Metal;
    bool        vsync     = true;
    bool        validation = false;       // Vulkan validation layer / Metal debug layer
    std::string shaderDirectory;          // where <name>.spv / <name>.metallib live
    std::string appName   = "SAGE";
};

class Device {
public:
    virtual ~Device() = default;

    virtual Backend     GetBackend() const = 0;
    virtual const char* GetDeviceName() const = 0;

    // initialData (optional) must be exactly desc.size bytes / width*height*FormatSize bytes (tightly packed).
    virtual BufferPtr   CreateBuffer(const BufferDesc& desc, const void* initialData = nullptr) = 0;
    virtual TexturePtr  CreateTexture(const TextureDesc& desc, const void* initialData = nullptr) = 0;
    virtual SamplerPtr  CreateSampler(const SamplerDesc& desc) = 0;
    // name = file name without extension, e.g. "Triangle" -> Triangle.spv / Triangle.metallib
    virtual ShaderPtr   CreateShader(const std::string& name) = 0;
    virtual PipelinePtr CreatePipeline(const PipelineDesc& desc) = 0;

    // Returns nullptr when the frame must be skipped (minimized window, swapchain being rebuilt).
    // Resizing is handled internally. Always call EndFrame() after BeginFrame() (it is a no-op after nullptr).
    virtual CommandList* BeginFrame() = 0;
    virtual void         EndFrame() = 0;

    virtual Texture* GetBackbuffer() = 0;            // valid inside a frame
    virtual Format   GetBackbufferFormat() const = 0;
    virtual uint32_t GetBackbufferWidth() const = 0;
    virtual uint32_t GetBackbufferHeight() const = 0;
    virtual uint32_t GetFrameIndex() const = 0;      // 0 .. kFramesInFlight-1

    virtual void WaitIdle() = 0;
};

// Call before creating the window: loads what the backend needs and returns the SDL window flag
// (SDL_WINDOW_METAL / SDL_WINDOW_VULKAN) to OR into the window flags.
bool PrepareBackend(Backend backend, uint64_t& windowFlags);

// Call after the window exists. Returns nullptr (and logs) on failure.
std::unique_ptr<Device> CreateDevice(const DeviceDesc& desc);

} // namespace RHI