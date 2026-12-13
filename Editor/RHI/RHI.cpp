#include "RHI/RHI.h"
#include "RHI/RHIBackends.h"

#include <SDL3/SDL.h>

namespace RHI {

const char* BackendName(Backend backend) {
    switch (backend) {
        case Backend::Metal:  return "Metal";
        case Backend::Vulkan: return "Vulkan";
    }
    return "Unknown";
}

bool IsDepthFormat(Format format) {
    return format == Format::D32_Float;
}

uint32_t FormatSize(Format format) {
    switch (format) {
        case Format::R8_UNorm:    return 1;
        case Format::RGBA8_UNorm:
        case Format::RGBA8_sRGB:
        case Format::BGRA8_UNorm:
        case Format::BGRA8_sRGB:
        case Format::R32_Float:
        case Format::D32_Float:   return 4;
        case Format::RG32_Float:
        case Format::RGBA16_Float: return 8;
        case Format::RGB32_Float: return 12;
        case Format::RGBA32_Float: return 16;
        case Format::Undefined:   break;
    }
    return 0;
}

bool PrepareBackend(Backend backend, uint64_t& windowFlags) {
    switch (backend) {
        case Backend::Metal:
#if defined(__APPLE__)
            windowFlags |= SDL_WINDOW_METAL;
            return true;
#else
            SDL_Log("RHI: the Metal backend is only available on macOS");
            return false;
#endif
        case Backend::Vulkan:
            if (!PrepareVulkan()) return false;
            windowFlags |= SDL_WINDOW_VULKAN;
            return true;
    }
    return false;
}

std::unique_ptr<Device> CreateDevice(const DeviceDesc& desc) {
    switch (desc.backend) {
        case Backend::Metal:
#if defined(__APPLE__)
            return CreateMetalDevice(desc);
#else
            SDL_Log("RHI: the Metal backend is only available on macOS");
            return nullptr;
#endif
        case Backend::Vulkan:
            return CreateVulkanDevice(desc);
    }
    return nullptr;
}

} // namespace RHI