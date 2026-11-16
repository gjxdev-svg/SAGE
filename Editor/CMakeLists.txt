cmake_minimum_required(VERSION 3.16)
project(MyEngine VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Default to Debug if no build type was explicitly set
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Generate Config.h inside the build/ folder
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/Config.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/Config.h"
)

set(SDL3_FRAMEWORK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Library/Frameworks/SDL3.xcframework/macos-arm64_x86_64")
set(CMAKE_FRAMEWORK_PATH "${SDL3_FRAMEWORK_DIR}")

find_library(SDL3_FRAMEWORK SDL3 REQUIRED)

add_executable(MyEngine main.cpp
    InputManager.cpp
    Application.h
    Application.cpp
    Layer.h)

# Include both SDL3 headers and the build/ folder containing Config.h
target_include_directories(MyEngine PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${SDL3_FRAMEWORK_DIR}/SDL3.framework/Headers"
)

target_compile_options(MyEngine PRIVATE "-F${SDL3_FRAMEWORK_DIR}")
target_link_libraries(MyEngine PRIVATE "${SDL3_FRAMEWORK}")

set_target_properties(MyEngine PROPERTIES
    BUILD_RPATH "${SDL3_FRAMEWORK_DIR}"
    INSTALL_RPATH "${SDL3_FRAMEWORK_DIR}"
)