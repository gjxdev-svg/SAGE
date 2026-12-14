cmake_minimum_required(VERSION 3.20)

# The Hub is versioned together with the editor it ships with: read it from Editor/CMakeLists.txt.
set(SAGE_HUB_VERSION "0.0.1")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../Editor/CMakeLists.txt" _sage_editor_cmake)
string(REGEX MATCH "project\\(MyEngine VERSION ([0-9][0-9.]*)" _sage_ver_match "${_sage_editor_cmake}")
if(CMAKE_MATCH_1)
    set(SAGE_HUB_VERSION "${CMAKE_MATCH_1}")
endif()

project(SAGEHub VERSION ${SAGE_HUB_VERSION} LANGUAGES C CXX)
if(WIN32)
    enable_language(RC)   # Resources.rc embeds hub.ico into SAGEHub.exe
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "RelWithDebInfo")
endif()

if(MSVC)
    add_compile_options(/MP /utf-8 /permissive-)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    set(SAGE_WARN /W3)
    set(SAGE_NOWARN /w)
else()
    set(SAGE_WARN -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
    set(SAGE_NOWARN -w)
endif()

# ============================================================================
#  Paths: same layout the editor uses
# ============================================================================
set(SAGE_ROOT        "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(SAGE_EDITOR_DIR  "${SAGE_ROOT}/Editor")
set(SAGE_LIBRARY_DIR "${SAGE_ROOT}/Library")
set(SAGE_INCLUDE_DIR "${SAGE_LIBRARY_DIR}/Include")
set(SAGE_IMGUI_DIR   "${SAGE_INCLUDE_DIR}/imgui")
set(SAGE_SDL3_TAG "release-3.4.20" CACHE STRING "SDL3 tag fetched when no local SDL3.xcframework is present")

# ============================================================================
#  SDL3: the local xcframework on a dev Mac, otherwise built from the same pinned tag as the editor
# ============================================================================
set(SAGE_SDL3_FRAMEWORK_DIR "${SAGE_LIBRARY_DIR}/Frameworks/SDL3.xcframework/macos-arm64_x86_64")
set(SAGE_USE_SDL3_FRAMEWORK OFF)
add_library(SageSDL3 INTERFACE)

if(APPLE AND EXISTS "${SAGE_SDL3_FRAMEWORK_DIR}/SDL3.framework")
    set(SAGE_USE_SDL3_FRAMEWORK ON)
    set(CMAKE_FRAMEWORK_PATH "${SAGE_SDL3_FRAMEWORK_DIR}")
    find_library(SDL3_FRAMEWORK SDL3 REQUIRED)
    target_include_directories(SageSDL3 INTERFACE "${SAGE_SDL3_FRAMEWORK_DIR}/SDL3.framework/Headers")
    target_compile_options(SageSDL3 INTERFACE "-F${SAGE_SDL3_FRAMEWORK_DIR}")
    target_link_libraries(SageSDL3 INTERFACE "${SDL3_FRAMEWORK}")
    message(STATUS "SDL3: local xcframework")
else()
    include(FetchContent)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON  CACHE BOOL "" FORCE)
    set(SDL_TESTS  OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        ${SAGE_SDL3_TAG}
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(SDL3)
    target_link_libraries(SageSDL3 INTERFACE SDL3::SDL3-static)
    message(STATUS "SDL3: built from ${SAGE_SDL3_TAG}")
endif()

# ============================================================================
#  Dear ImGui + SDL3 platform backend (the renderer backend is Hub/src/SdlRenderer.cpp)
# ============================================================================
add_library(hub_imgui STATIC
    "${SAGE_IMGUI_DIR}/imgui.cpp"
    "${SAGE_IMGUI_DIR}/imgui_draw.cpp"
    "${SAGE_IMGUI_DIR}/imgui_tables.cpp"
    "${SAGE_IMGUI_DIR}/imgui_widgets.cpp"
    "${SAGE_IMGUI_DIR}/imgui_impl_sdl3.cpp"
)
target_include_directories(hub_imgui PUBLIC "${SAGE_IMGUI_DIR}")
target_link_libraries(hub_imgui PUBLIC SageSDL3)
target_compile_options(hub_imgui PRIVATE ${SAGE_NOWARN})

# stb_image loads the logo
add_library(hub_stb STATIC "${CMAKE_CURRENT_SOURCE_DIR}/src/StbImpl.cpp")
target_include_directories(hub_stb PUBLIC "${SAGE_INCLUDE_DIR}/stb")
target_compile_options(hub_stb PRIVATE ${SAGE_NOWARN})

# ============================================================================
#  The Hub. Project files are read and written by the engine's own code (EditorProject, ProjectRegistry, CreateProject),
#  so the Hub and the editor can never disagree about what a project is.
# ============================================================================
set(SAGE_HUB_EXE_OPTIONS "")
set(SAGE_HUB_RC "")
if(WIN32)
    set(SAGE_HUB_EXE_OPTIONS WIN32)
    set(SAGE_HUB_RC "${CMAKE_CURRENT_SOURCE_DIR}/Resources.rc")   # the exe icon: Explorer, taskbar, Alt-Tab, pinned shortcuts
    set_source_files_properties("${SAGE_HUB_RC}" PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Assets/hub.ico")
endif()

add_executable(SAGEHub ${SAGE_HUB_EXE_OPTIONS}
    src/main.cpp
    src/SdlRenderer.cpp
    src/SdlRenderer.h
    src/Theme.cpp
    src/Theme.h
    src/Store.cpp
    src/Store.h
    src/HubApp.cpp
    src/HubApp.h
    "${SAGE_EDITOR_DIR}/UI/EditorProject.cpp"
    "${SAGE_EDITOR_DIR}/Core/Log.cpp"
    ${SAGE_HUB_RC}
)

target_include_directories(SAGEHub PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${SAGE_EDITOR_DIR}"                 # "UI/EditorProject.h", "Core/Log.h"
    "${SAGE_INCLUDE_DIR}/json"
)

target_compile_definitions(SAGEHub PRIVATE
    SAGE_HUB_VERSION="${SAGE_HUB_VERSION}"
    SAGE_ASSET_DIR="${SAGE_ROOT}/Assets"
    SAGE_HUB_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets"
    SAGE_SAMPLES_DIR="${SAGE_ROOT}/Samples"
    SAGE_EDITOR_ICON_DIR="${SAGE_EDITOR_DIR}/Resources/Icons"
    SAGE_EDITOR_BUILD_HINT="${SAGE_EDITOR_DIR}/build"
)
target_compile_options(SAGEHub PRIVATE ${SAGE_WARN})
target_link_libraries(SAGEHub PRIVATE hub_imgui hub_stb SageSDL3)

if(APPLE)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    target_link_libraries(SAGEHub PRIVATE "${COREFOUNDATION_FRAMEWORK}")
    if(SAGE_USE_SDL3_FRAMEWORK)
        set_target_properties(SAGEHub PROPERTIES
            BUILD_RPATH   "${SAGE_SDL3_FRAMEWORK_DIR}"
            INSTALL_RPATH "${SAGE_SDL3_FRAMEWORK_DIR}")
    endif()
endif()

# Fonts (shared with the editor) and Hub assets (logo.png ...) next to the executable
add_custom_command(TARGET SAGEHub POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:SAGEHub>/Assets/Fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SAGE_ROOT}/Assets/Fonts/Roboto-Medium.ttf" "${SAGE_ROOT}/Assets/Fonts/DroidSans.ttf"
            "$<TARGET_FILE_DIR:SAGEHub>/Assets/Fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/Assets" "$<TARGET_FILE_DIR:SAGEHub>/Assets/Hub"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SAGE_EDITOR_DIR}/Resources/Icons/sage_icon_256.png" "$<TARGET_FILE_DIR:SAGEHub>/Assets/Hub"
    VERBATIM)

# ============================================================================
#  macOS app bundle
#    cmake --build Hub/build --target SageHubApp       -> Hub/build/SAGE Hub.app
#    cmake --build Hub/build --target SageHubInstall   -> also copies it to /Applications
#
#  Inside a bundle SDL_GetBasePath() is Contents/Resources/, and the Hub looks for "Assets/Fonts", "Assets/Hub" (hub_256.png,
#  logo.png, sage_icon_256.png) and "Samples" relative to it. So everything the Hub needs goes there, and the app does not
#  need the source tree: it can be moved or installed anywhere.
# ============================================================================
if(APPLE)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/Resources/Info.plist.in" "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)
    set(SAGE_HUB_APP "${CMAKE_CURRENT_BINARY_DIR}/SAGE Hub.app")
    set(SAGE_HUB_RES "${SAGE_HUB_APP}/Contents/Resources")
    find_program(SAGE_CODESIGN codesign)

    set(SAGE_HUB_SIGN_COMMAND ${CMAKE_COMMAND} -E echo "codesign not found: leaving the app unsigned")
    if(SAGE_CODESIGN)
        # ad-hoc signature, so the sealed bundle is consistent after the files were copied in (no developer account needed)
        set(SAGE_HUB_SIGN_COMMAND "${SAGE_CODESIGN}" --force --deep --sign - "${SAGE_HUB_APP}")
    endif()

    add_custom_target(SageHubApp
        # start the resources from scratch so a file removed from Assets/ does not linger in the app
        COMMAND ${CMAKE_COMMAND} -E remove_directory "${SAGE_HUB_RES}/Assets"
        COMMAND ${CMAKE_COMMAND} -E remove_directory "${SAGE_HUB_RES}/Samples"
        COMMAND ${CMAKE_COMMAND} -E remove_directory "${SAGE_HUB_APP}/Contents/MacOS/Assets"   # where older builds put them
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SAGE_HUB_APP}/Contents/MacOS" "${SAGE_HUB_RES}"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" "${SAGE_HUB_APP}/Contents/Info.plist"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/Assets/hub.icns" "${SAGE_HUB_RES}/hub.icns"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SAGEHub>" "${SAGE_HUB_APP}/Contents/MacOS/SAGEHub"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_FILE_DIR:SAGEHub>/Assets" "${SAGE_HUB_RES}/Assets"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${SAGE_ROOT}/Samples" "${SAGE_HUB_RES}/Samples"
        COMMAND ${SAGE_HUB_SIGN_COMMAND}
        COMMENT "Creating SAGE Hub.app"
        DEPENDS SAGEHub
        VERBATIM)

    # Copies the app to /Applications (the Applications folder in Finder; override with -DSAGE_HUB_APPS_DIR=...). Only the old "SAGE Hub.app" at
    # that exact path is replaced; nothing else in the folder is touched.
    set(SAGE_HUB_APPS_DIR "/Applications" CACHE PATH "Where SageHubInstall puts SAGE Hub.app")
    # Earlier versions installed to ~/Applications; that copy would show up twice in Spotlight and Launchpad, so it is removed.
    add_custom_target(SageHubInstall
        COMMAND ${CMAKE_COMMAND} -E remove_directory "$ENV{HOME}/Applications/SAGE Hub.app"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SAGE_HUB_APPS_DIR}"
        COMMAND ${CMAKE_COMMAND} -E remove_directory "${SAGE_HUB_APPS_DIR}/SAGE Hub.app"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${SAGE_HUB_APP}" "${SAGE_HUB_APPS_DIR}/SAGE Hub.app"
        COMMAND ${CMAKE_COMMAND} -E remove_directory "${SAGE_HUB_APP}"
        COMMAND ${CMAKE_COMMAND} -E echo "Installed: ${SAGE_HUB_APPS_DIR}/SAGE Hub.app"
        COMMENT "Installing SAGE Hub.app"
        DEPENDS SageHubApp
        VERBATIM)
endif()
