#pragma once

#include "RHI/RHI.h"

#include <memory>

// Internal: implemented by the backend .cpp files, used only by RHI.cpp.
namespace RHI {

bool PrepareVulkan();                                          // VulkanDevice.cpp
std::unique_ptr<Device> CreateVulkanDevice(const DeviceDesc&); // VulkanDevice.cpp
std::unique_ptr<Device> CreateMetalDevice(const DeviceDesc&);  // MetalDevice.cpp (macOS only)

} // namespace RHI