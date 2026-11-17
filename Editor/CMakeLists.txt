cmake_minimum_required(VERSION 3.20)
# C is needed for volk.c
project(MyEngine VERSION 0.0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Default to Debug if no build type was explicitly set
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Generate Config.h inside the build/ folder
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/Config.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/Config.h"
)

# ============================================================================
#  Paths
# ============================================================================
set(SAGE_ROOT        "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(SAGE_LIBRARY_DIR "${SAGE_ROOT}/Library")
set(SAGE_INCLUDE_DIR "${SAGE_LIBRARY_DIR}/Include")

# ============================================================================
#  SDL3
# ============================================================================
set(SDL3_FRAMEWORK_DIR "${SAGE_LIBRARY_DIR}/Frameworks/SDL3.xcframework/macos-arm64_x86_64")
set(CMAKE_FRAMEWORK_PATH "${SDL3_FRAMEWORK_DIR}")
find_library(SDL3_FRAMEWORK SDL3 REQUIRED)

# ============================================================================
#  Vulkan runtime (LunarG SDK / MoltenVK)
# ============================================================================
if(DEFINED ENV{VULKAN_SDK} AND EXISTS "$ENV{VULKAN_SDK}/lib")
    set(SAGE_VULKAN_SDK "$ENV{VULKAN_SDK}")
else()
    file(GLOB _vk_sdks LIST_DIRECTORIES true "$ENV{HOME}/VulkanSDK/*/macOS")
    if(NOT _vk_sdks)
        message(FATAL_ERROR "Vulkan SDK not found. Install it from lunarg.com or set VULKAN_SDK.")
    endif()
    list(SORT _vk_sdks COMPARE NATURAL ORDER DESCENDING)
    list(GET _vk_sdks 0 SAGE_VULKAN_SDK)
endif()

foreach(_f lib/libMoltenVK.dylib lib/libvulkan.1.dylib share/vulkan/icd.d/MoltenVK_icd.json)
    if(NOT EXISTS "${SAGE_VULKAN_SDK}/${_f}")
        message(FATAL_ERROR "Vulkan SDK is missing ${_f} (looked in ${SAGE_VULKAN_SDK})")
    endif()
endforeach()
message(STATUS "Vulkan SDK: ${SAGE_VULKAN_SDK}")

# ============================================================================
#  Slang compiler
# ============================================================================
file(GLOB _slangc_candidates "${SAGE_LIBRARY_DIR}/Tools/slang*/bin/slangc")
list(GET _slangc_candidates 0 SAGE_SLANGC)
if(SAGE_SLANGC AND EXISTS "${SAGE_SLANGC}")
    message(STATUS "slangc: ${SAGE_SLANGC}")
else()
    set(SAGE_SLANGC "")
    message(WARNING "slangc not found in Library/Tools/slang*/bin. Shaders will not be compiled.")
endif()

find_program(SAGE_XCRUN xcrun REQUIRED)

# ============================================================================
#  volk (Vulkan loader), built as its own C library
# ============================================================================
set(SAGE_VOLK_C "${SAGE_INCLUDE_DIR}/volk/volk.c")
if(NOT EXISTS "${SAGE_VOLK_C}")
    message(FATAL_ERROR "volk.c not found at ${SAGE_VOLK_C}")
endif()

add_library(volk STATIC "${SAGE_VOLK_C}")
target_include_directories(volk PUBLIC
    "${SAGE_INCLUDE_DIR}/volk"
    "${SAGE_INCLUDE_DIR}/vulkan"
    "${SAGE_INCLUDE_DIR}"
)
target_compile_definitions(volk PUBLIC VK_USE_PLATFORM_METAL_EXT)
target_link_libraries(volk PUBLIC ${CMAKE_DL_LIBS})

# ============================================================================
#  Engine executable
# ============================================================================
file(GLOB_RECURSE SAGE_RHI_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/RHI/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/RHI/*.h"
)

add_executable(MyEngine
    main.cpp
    InputManager.cpp
    InputManager.h
    Application.h
    Application.cpp
    Layer.h
    ${SAGE_RHI_SOURCES}
)

target_include_directories(MyEngine PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"               # Config.h
    "${CMAKE_CURRENT_SOURCE_DIR}"               # so "RHI/..." resolves
    "${SDL3_FRAMEWORK_DIR}/SDL3.framework/Headers"
    "${SAGE_INCLUDE_DIR}"                       # vk_video/, etc.
    "${SAGE_INCLUDE_DIR}/metal-cpp-main"
    "${SAGE_INCLUDE_DIR}/vma"
)

target_compile_definitions(MyEngine PRIVATE
    SAGE_VULKAN_SDK_DIR="${SAGE_VULKAN_SDK}"
    SAGE_SHADER_DIR="${CMAKE_CURRENT_BINARY_DIR}/Shaders"
    $<$<CONFIG:Debug>:SAGE_DEBUG>
)

target_compile_options(MyEngine PRIVATE
    "-F${SDL3_FRAMEWORK_DIR}"
    -Wall -Wextra
    -Wno-unused-parameter
    -Wno-missing-field-initializers   # Vulkan structs: VkFoo x{ sType } is intentional
    -Wno-reorder-ctor                 # harmless member init order in the Vulkan resource classes
)

# metal-cpp requires these frameworks
find_library(METAL_FRAMEWORK      Metal      REQUIRED)
find_library(FOUNDATION_FRAMEWORK Foundation REQUIRED)
find_library(QUARTZCORE_FRAMEWORK QuartzCore REQUIRED)

target_link_libraries(MyEngine PRIVATE
    "${SDL3_FRAMEWORK}"
    volk
    "${METAL_FRAMEWORK}"
    "${FOUNDATION_FRAMEWORK}"
    "${QUARTZCORE_FRAMEWORK}"
)

set_target_properties(MyEngine PROPERTIES
    BUILD_RPATH   "${SDL3_FRAMEWORK_DIR}"
    INSTALL_RPATH "${SDL3_FRAMEWORK_DIR}"
)

# Fallback for machines without the SDK: MoltenVK next to the executable
add_custom_command(TARGET MyEngine POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SAGE_VULKAN_SDK}/lib/libMoltenVK.dylib" "$<TARGET_FILE_DIR:MyEngine>"
    VERBATIM
)

# ============================================================================
#  Shaders: Shaders/*.slang -> build/Shaders/<name>.spv  (Vulkan)
#                           -> build/Shaders/<name>.metallib (Metal)
#  Entry points must carry [shader("vertex")] / [shader("fragment")] attributes.
# ============================================================================
file(GLOB SAGE_SLANG_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/*.slang")
set(SAGE_SHADER_OUTPUTS "")

if(SAGE_SLANGC AND SAGE_SLANG_SOURCES)
    set(SAGE_SHADER_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/Shaders")
    file(MAKE_DIRECTORY "${SAGE_SHADER_OUT_DIR}")

    foreach(_src ${SAGE_SLANG_SOURCES})
        get_filename_component(_name "${_src}" NAME_WE)
        set(_spv   "${SAGE_SHADER_OUT_DIR}/${_name}.spv")
        set(_msl   "${SAGE_SHADER_OUT_DIR}/${_name}.metal")
        set(_air   "${SAGE_SHADER_OUT_DIR}/${_name}.air")
        set(_mlib  "${SAGE_SHADER_OUT_DIR}/${_name}.metallib")

        add_custom_command(
            OUTPUT "${_spv}"
            COMMAND "${SAGE_SLANGC}" "${_src}"
                    -target spirv -profile spirv_1_5 -fvk-use-entrypoint-name
                    -o "${_spv}"
            DEPENDS "${_src}"
            COMMENT "Slang -> SPIR-V: ${_name}"
            VERBATIM
        )

        add_custom_command(
            OUTPUT "${_mlib}"
            COMMAND "${SAGE_SLANGC}" "${_src}" -target metal -o "${_msl}"
            COMMAND "${SAGE_XCRUN}" -sdk macosx metal -c "${_msl}" -o "${_air}"
            COMMAND "${SAGE_XCRUN}" -sdk macosx metallib "${_air}" -o "${_mlib}"
            DEPENDS "${_src}"
            COMMENT "Slang -> MSL -> metallib: ${_name}"
            VERBATIM
        )

        list(APPEND SAGE_SHADER_OUTPUTS "${_spv}" "${_mlib}")
    endforeach()
endif()

add_custom_target(SageShaders DEPENDS ${SAGE_SHADER_OUTPUTS})
add_dependencies(MyEngine SageShaders)