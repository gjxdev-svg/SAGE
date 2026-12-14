cmake_minimum_required(VERSION 3.20)
# C is needed for volk.c
project(MyEngine VERSION 0.0.1 LANGUAGES C CXX)

if(WIN32)
    enable_language(RC)   # for Resources/sage.rc (the .exe icon)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Default to RelWithDebInfo for single-config generators: optimized (smooth on old laptops) but still debuggable.
# Pass -DCMAKE_BUILD_TYPE=Debug when you want to step through code line by line.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "RelWithDebInfo")
endif()

# Compiler flags that differ between MSVC (Windows) and GCC/Clang (Mac, Linux).
if(MSVC)
    add_compile_options(/MP /utf-8 /permissive-)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    set(SAGE_WARN /W3)
    set(SAGE_NOWARN /w)
    set(SAGE_WARN_TESTS /W3)
else()
    set(SAGE_WARN -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
    set(SAGE_NOWARN -w)
    set(SAGE_WARN_TESTS -Wall -Wextra -Wno-unused-parameter)
endif()

# Generate Config.h inside the build/ folder
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/Config.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/Config.h"
)

option(SAGE_ENABLE_TRACY "Compile Tracy profiler zones in (needs Library/Include/tracy)" ON)
option(SAGE_BUILD_TESTS  "Build the unit tests (run with ctest)" ON)
set(SAGE_SDL3_TAG "release-3.4.20" CACHE STRING "SDL3 tag fetched when no local SDL3.xcframework is present")

# ============================================================================
#  Paths
# ============================================================================
set(SAGE_ROOT        "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(SAGE_LIBRARY_DIR "${SAGE_ROOT}/Library")
set(SAGE_INCLUDE_DIR "${SAGE_LIBRARY_DIR}/Include")

# ============================================================================
#  SDL3: local xcframework on a dev Mac, otherwise built from a pinned tag (CI, Windows, Linux)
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
#  Vulkan runtime on macOS (LunarG SDK / MoltenVK). Other platforms use the system loader.
# ============================================================================
set(SAGE_VULKAN_SDK "")
if(APPLE)
    if(DEFINED ENV{VULKAN_SDK} AND EXISTS "$ENV{VULKAN_SDK}/lib")
        set(SAGE_VULKAN_SDK "$ENV{VULKAN_SDK}")
    else()
        file(GLOB _vk_sdks LIST_DIRECTORIES true "$ENV{HOME}/VulkanSDK/*/macOS")
        if(_vk_sdks)
            list(SORT _vk_sdks COMPARE NATURAL ORDER DESCENDING)
            list(GET _vk_sdks 0 SAGE_VULKAN_SDK)
        endif()
    endif()

    if(SAGE_VULKAN_SDK AND EXISTS "${SAGE_VULKAN_SDK}/lib/libMoltenVK.dylib")
        message(STATUS "Vulkan SDK: ${SAGE_VULKAN_SDK}")
    else()
        set(SAGE_VULKAN_SDK "")
        message(STATUS "Vulkan SDK not found: the Vulkan backend on macOS (MoltenVK) will not run here")
    endif()
endif()

# ============================================================================
#  Slang compiler
# ============================================================================
file(GLOB _slangc_candidates
    "${SAGE_LIBRARY_DIR}/Tools/slang*/bin/slangc"
    "${SAGE_LIBRARY_DIR}/Tools/slang*/bin/slangc.exe")
set(SAGE_SLANGC "")
if(_slangc_candidates)   # list(GET) on an empty list is a hard CMake error, which hid the warning below
    list(GET _slangc_candidates 0 SAGE_SLANGC)
endif()
if(SAGE_SLANGC AND EXISTS "${SAGE_SLANGC}")
    message(STATUS "slangc: ${SAGE_SLANGC}")
else()
    set(SAGE_SLANGC "")
    message(WARNING "slangc not found in Library/Tools/slang*/bin. Shaders will not be compiled.")
endif()

if(APPLE)
    find_program(SAGE_XCRUN xcrun)
endif()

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
if(APPLE)
    target_compile_definitions(volk PUBLIC VK_USE_PLATFORM_METAL_EXT)
endif()
target_link_libraries(volk PUBLIC ${CMAKE_DL_LIBS})

# ============================================================================
#  Dear ImGui (docking) + SDL3 platform backend
# ============================================================================
set(SAGE_IMGUI_DIR "${SAGE_INCLUDE_DIR}/imgui")
if(NOT EXISTS "${SAGE_IMGUI_DIR}/imgui.cpp")
    message(FATAL_ERROR "ImGui not found at ${SAGE_IMGUI_DIR}")
endif()
add_library(imgui STATIC
    "${SAGE_IMGUI_DIR}/imgui.cpp"
    "${SAGE_IMGUI_DIR}/imgui_draw.cpp"
    "${SAGE_IMGUI_DIR}/imgui_tables.cpp"
    "${SAGE_IMGUI_DIR}/imgui_widgets.cpp"
    "${SAGE_IMGUI_DIR}/imgui_demo.cpp"
    "${SAGE_IMGUI_DIR}/imgui_impl_sdl3.cpp"
)
target_include_directories(imgui PUBLIC "${SAGE_IMGUI_DIR}")
target_link_libraries(imgui PUBLIC SageSDL3)
target_compile_options(imgui PRIVATE ${SAGE_NOWARN})

# ============================================================================
#  flecs (ECS), GLM (math), nlohmann/json
# ============================================================================
set(SAGE_FLECS_DIR "${SAGE_INCLUDE_DIR}/flecs")
if(NOT EXISTS "${SAGE_FLECS_DIR}/flecs.c" OR NOT EXISTS "${SAGE_FLECS_DIR}/flecs.h")
    message(FATAL_ERROR "flecs.c / flecs.h not found in ${SAGE_FLECS_DIR} (copy them from the 'distr' folder of a flecs 4.x release)")
endif()
find_package(Threads REQUIRED)
add_library(flecs STATIC "${SAGE_FLECS_DIR}/flecs.c")
target_include_directories(flecs PUBLIC "${SAGE_FLECS_DIR}")
# (flecs.h from the distr folder already defines flecs_STATIC itself)
target_compile_options(flecs PRIVATE ${SAGE_NOWARN})
target_link_libraries(flecs PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(flecs PUBLIC ws2_32 dbghelp)
elseif(NOT APPLE)
    target_link_libraries(flecs PUBLIC m)
endif()

if(NOT EXISTS "${SAGE_INCLUDE_DIR}/glm/glm/glm.hpp")
    message(FATAL_ERROR "GLM not found: expected ${SAGE_INCLUDE_DIR}/glm/glm/glm.hpp")
endif()
add_library(sage_glm INTERFACE)
target_include_directories(sage_glm INTERFACE "${SAGE_INCLUDE_DIR}/glm")

if(NOT EXISTS "${SAGE_INCLUDE_DIR}/json/nlohmann/json.hpp")
    message(FATAL_ERROR "nlohmann/json not found: expected ${SAGE_INCLUDE_DIR}/json/nlohmann/json.hpp")
endif()
add_library(sage_json INTERFACE)
target_include_directories(sage_json INTERFACE "${SAGE_INCLUDE_DIR}/json")

# ============================================================================
#  Box2D v3 (2D physics), built from a pinned tag
# ============================================================================
include(FetchContent)
set(BOX2D_SAMPLES OFF CACHE BOOL "" FORCE)
set(BOX2D_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(BOX2D_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(BOX2D_DOCS OFF CACHE BOOL "" FORCE)
set(BOX2D_PROFILE OFF CACHE BOOL "" FORCE)
set(BOX2D_VALIDATE OFF CACHE BOOL "" FORCE)
set(BOX2D_COMPILE_WARNING_AS_ERROR OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(box2d
    GIT_REPOSITORY https://github.com/erincatto/box2d.git
    GIT_TAG        v3.1.1
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(box2d)

# ============================================================================
#  stb_image + stb_truetype (single-header, implemented once in Renderer2D/StbImpl.cpp)
# ============================================================================
set(SAGE_STB_DIR "${SAGE_INCLUDE_DIR}/stb")
foreach(_f stb_image.h stb_truetype.h)
    if(NOT EXISTS "${SAGE_STB_DIR}/${_f}")
        message(FATAL_ERROR "${_f} not found in ${SAGE_STB_DIR} (download it from github.com/nothings/stb)")
    endif()
endforeach()
add_library(sage_stb STATIC "${CMAKE_CURRENT_SOURCE_DIR}/Renderer2D/StbImpl.cpp")
target_include_directories(sage_stb PUBLIC "${SAGE_STB_DIR}")
target_compile_options(sage_stb PRIVATE ${SAGE_NOWARN})

# ============================================================================
#  Tracy client (optional: skipped when the source is not in Library/Include/tracy)
# ============================================================================
set(SAGE_HAS_TRACY OFF)
set(SAGE_TRACY_DIR "${SAGE_INCLUDE_DIR}/tracy")
if(EXISTS "${SAGE_TRACY_DIR}/public/TracyClient.cpp")
    set(SAGE_TRACY_DIR "${SAGE_TRACY_DIR}/public")   # whole 'public' folder was copied as-is
endif()

if(SAGE_ENABLE_TRACY AND EXISTS "${SAGE_TRACY_DIR}/TracyClient.cpp")
    find_package(Threads REQUIRED)
    add_library(TracyClient STATIC "${SAGE_TRACY_DIR}/TracyClient.cpp")
    target_include_directories(TracyClient PUBLIC "${SAGE_TRACY_DIR}")
    target_compile_definitions(TracyClient PUBLIC TRACY_ENABLE TRACY_ON_DEMAND)
    target_link_libraries(TracyClient PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
    target_compile_options(TracyClient PRIVATE ${SAGE_NOWARN})
    set(SAGE_HAS_TRACY ON)
    message(STATUS "Tracy: enabled (${SAGE_TRACY_DIR})")
else()
    message(STATUS "Tracy: disabled (SAGE_ENABLE_TRACY=${SAGE_ENABLE_TRACY}, TracyClient.cpp ${SAGE_TRACY_DIR}/TracyClient.cpp)")
endif()

# ============================================================================
#  .NET: downloads the .NET 11 SDK + runtime into Library/Tools/dotnet, defines sage_link_dotnet()
#  and SAGE_SCRIPTING_SOURCES (Editor/Scripting/*). See cmake/SageDotnet.cmake.
# ============================================================================
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SageDotnet.cmake")

# ============================================================================
#  SageCore: everything that has no window / GPU dependency (jobs, memory, scene, assets).
#  The editor and the unit tests both link it.
# ============================================================================
file(GLOB_RECURSE SAGE_CORE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Core/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scene/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scene/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/Assets/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Assets/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/Physics2D/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Physics2D/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/Audio/AudioEngine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Audio/AudioEngine.h"
)
# ----------------------------------------------------------------------------
#  Audio: miniaudio (single header, public domain / MIT-0) in Editor/ThirdParty/miniaudio
# ----------------------------------------------------------------------------
add_library(sage_miniaudio STATIC "${CMAKE_CURRENT_SOURCE_DIR}/Audio/MiniaudioImpl.cpp")
target_include_directories(sage_miniaudio PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty")
target_compile_options(sage_miniaudio PRIVATE ${SAGE_NOWARN})
if(APPLE)
    find_library(COREAUDIO_FRAMEWORK    CoreAudio    REQUIRED)
    find_library(AUDIOTOOLBOX_FRAMEWORK AudioToolbox REQUIRED)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    target_link_libraries(sage_miniaudio PUBLIC "${COREAUDIO_FRAMEWORK}" "${AUDIOTOOLBOX_FRAMEWORK}" "${COREFOUNDATION_FRAMEWORK}")
elseif(UNIX)
    target_link_libraries(sage_miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

add_library(SageCore STATIC ${SAGE_CORE_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/Profiler.h")
target_include_directories(SageCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")   # so "Core/..." "Scene/..." "Profiler.h" resolve
target_link_libraries(SageCore PUBLIC flecs sage_glm sage_json box2d sage_miniaudio Threads::Threads)
if(SAGE_HAS_TRACY)
    target_link_libraries(SageCore PUBLIC TracyClient)
endif()
target_compile_options(SageCore PRIVATE ${SAGE_WARN})

# ============================================================================
#  Engine executable
# ============================================================================
file(GLOB_RECURSE SAGE_RHI_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/RHI/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/RHI/*.h"
)
file(GLOB_RECURSE SAGE_RENDERER2D_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer2D/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer2D/*.h"
)
list(FILTER SAGE_RENDERER2D_SOURCES EXCLUDE REGEX "StbImpl\\.cpp$")   # compiled in the sage_stb library
file(GLOB_RECURSE SAGE_UI_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/UI/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/UI/*.h"
)

# Windows: embed the icon into the .exe
set(SAGE_ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icons")
set(SAGE_WIN_RC "")
set(SAGE_PLAYER_WIN_RC "")
if(WIN32)
    set(SAGE_WIN_RC "${CMAKE_CURRENT_SOURCE_DIR}/Resources/sage.rc")
    set_source_files_properties("${SAGE_WIN_RC}" PROPERTIES OBJECT_DEPENDS "${SAGE_ICON_DIR}/sage.ico")
    # the player's icon is stored as plain bitmaps so an export can replace it with the game's own icon (Export/PeIcon.h)
    set(SAGE_PLAYER_WIN_RC "${CMAKE_CURRENT_SOURCE_DIR}/Resources/player.rc")
    set_source_files_properties("${SAGE_PLAYER_WIN_RC}" PROPERTIES OBJECT_DEPENDS "${SAGE_ICON_DIR}/player.ico")
endif()

add_executable(MyEngine
    Input/ControlsFile.cpp
    Input/ControlsFile.h
    main.cpp
    InputManager.cpp
    InputManager.h
    Application.h
    Application.cpp
    Layer.h
    Profiler.h
    StatsOverlay.h
    RHIDemoLayer.h
    SceneDemoLayer.h
    
    Game/PlaceholderArt.h
    Game/DefaultLevel.h
    ${SAGE_RHI_SOURCES}
    ${SAGE_UI_SOURCES}
    ${SAGE_RENDERER2D_SOURCES}
    ${SAGE_SCRIPTING_SOURCES}
    ${SAGE_WIN_RC}
)
if(WIN32)
    set_target_properties(MyEngine PROPERTIES WIN32_EXECUTABLE ON)   # the editor is a window app: no command prompt behind it
endif()

target_include_directories(MyEngine PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"               # Config.h
    "${CMAKE_CURRENT_SOURCE_DIR}"               # so "RHI/..." and "UI/..." resolve
    "${SAGE_INCLUDE_DIR}"                       # vk_video/, etc.
    "${SAGE_INCLUDE_DIR}/vma"
)

target_compile_definitions(MyEngine PRIVATE
    SAGE_SHADER_DIR="${CMAKE_CURRENT_BINARY_DIR}/Shaders"
    SAGE_ASSET_DIR="${SAGE_ROOT}/Assets"
    SAGE_CONTROLS_FILE="${SAGE_ROOT}/Scripts/GameScripts/controls.input"
    SAGE_ICON_FILE="${SAGE_ICON_DIR}/sage_icon_256.png"
    $<$<CONFIG:Debug>:SAGE_DEBUG>
)
if(SAGE_VULKAN_SDK)
    target_compile_definitions(MyEngine PRIVATE SAGE_VULKAN_SDK_DIR="${SAGE_VULKAN_SDK}")
endif()

target_compile_options(MyEngine PRIVATE ${SAGE_WARN})

target_link_libraries(MyEngine PRIVATE SageCore SageSDL3 volk imgui sage_stb)

# C# scripting: nethost + SAGE_SCRIPT_DIR / SAGE_DOTNET_ROOT defines + SageScripts build target + .NET copy
sage_link_dotnet(MyEngine)

# ============================================================================
#  Player: the exported game's executable. Same runtime as the editor (renderer, physics, scripts, sound, in-game UI)
#  but no editor: no panels, no undo, no asset editing, and (release) no Dear ImGui compiled or linked at all.
#    SagePlayer     release player: the engine and the game, nothing else
#    SagePlayerDev  development player: adds the debug overlay (Player/DevOverlay.h) for testing a game
# ============================================================================
function(sage_add_player name)
    set(dev FALSE)
    if("${ARGV1}" STREQUAL "DEV")
        set(dev TRUE)
    endif()
    add_executable(${name}
        Input/ControlsFile.cpp
        Input/ControlsFile.h
        InputManager.cpp
        InputManager.h
        Application.h
        Application.cpp
        Layer.h
        Profiler.h
        Game/PlaceholderArt.h
        UI/EditorProject.cpp
        UI/EditorProject.h
        UI/PlayerSettings.h
        Player/main.cpp
        Player/PlayerGame.h
        Player/DevOverlay.h
        ${SAGE_RHI_SOURCES}
        ${SAGE_RENDERER2D_SOURCES}
        ${SAGE_SCRIPTING_SOURCES}
        ${SAGE_PLAYER_WIN_RC}
    )
    target_include_directories(${name} PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${SAGE_INCLUDE_DIR}"
        "${SAGE_INCLUDE_DIR}/vma"
    )
    target_compile_definitions(${name} PRIVATE
        SAGE_SHADER_DIR="${CMAKE_CURRENT_BINARY_DIR}/Shaders"   # a packaged game finds <exeDir>/Shaders first
        $<$<CONFIG:Debug>:SAGE_DEBUG>
    )
    if(SAGE_VULKAN_SDK)
        target_compile_definitions(${name} PRIVATE SAGE_VULKAN_SDK_DIR="${SAGE_VULKAN_SDK}")
    endif()
    target_compile_options(${name} PRIVATE ${SAGE_WARN})
    target_link_libraries(${name} PRIVATE SageCore SageSDL3 volk sage_stb)
    if(WIN32 AND NOT dev)
        set_target_properties(${name} PROPERTIES WIN32_EXECUTABLE ON)   # a game opens its window only, no command prompt (the development build keeps one for its log)
    endif()
    if(dev)
        target_compile_definitions(${name} PRIVATE SAGE_PLAYER_DEV)
        target_link_libraries(${name} PRIVATE imgui)
        target_sources(${name} PRIVATE UI/ImGuiRenderer.cpp UI/ImGuiRenderer.h UI/InfiniteDrag.h)
    else()
        target_compile_definitions(${name} PRIVATE SAGE_NO_IMGUI)
    endif()
    sage_link_dotnet(${name} RUNTIME_ONLY)
    if(APPLE)
        target_include_directories(${name} PRIVATE "${SAGE_INCLUDE_DIR}/metal-cpp-main")
        find_library(METAL_FRAMEWORK      Metal      REQUIRED)
        find_library(FOUNDATION_FRAMEWORK Foundation REQUIRED)
        find_library(QUARTZCORE_FRAMEWORK QuartzCore REQUIRED)
        target_link_libraries(${name} PRIVATE "${METAL_FRAMEWORK}" "${FOUNDATION_FRAMEWORK}" "${QUARTZCORE_FRAMEWORK}")
        if(SAGE_USE_SDL3_FRAMEWORK)
            set_target_properties(${name} PROPERTIES BUILD_RPATH "${SAGE_SDL3_FRAMEWORK_DIR};@executable_path/../Frameworks" INSTALL_RPATH "@executable_path/../Frameworks")
        endif()
    endif()
    add_dependencies(${name} SageShaders)
endfunction()

if(APPLE)
    # metal-cpp + its required frameworks
    target_include_directories(MyEngine PRIVATE "${SAGE_INCLUDE_DIR}/metal-cpp-main")
    find_library(METAL_FRAMEWORK      Metal      REQUIRED)
    find_library(FOUNDATION_FRAMEWORK Foundation REQUIRED)
    find_library(QUARTZCORE_FRAMEWORK QuartzCore REQUIRED)
    target_link_libraries(MyEngine PRIVATE
        "${METAL_FRAMEWORK}" "${FOUNDATION_FRAMEWORK}" "${QUARTZCORE_FRAMEWORK}")

    if(SAGE_USE_SDL3_FRAMEWORK)
        set_target_properties(MyEngine PROPERTIES
            BUILD_RPATH   "${SAGE_SDL3_FRAMEWORK_DIR}"
            INSTALL_RPATH "${SAGE_SDL3_FRAMEWORK_DIR}")
    endif()

    # Fallback for machines without the SDK: MoltenVK next to the executable
    if(SAGE_VULKAN_SDK)
        add_custom_command(TARGET MyEngine POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${SAGE_VULKAN_SDK}/lib/libMoltenVK.dylib" "$<TARGET_FILE_DIR:MyEngine>"
            VERBATIM)
    endif()
endif()

# ============================================================================
#  App icon (all platforms)
#   Windows : Resources/sage.rc embeds sage.ico into MyEngine.exe
#   All     : window/taskbar icon is set at runtime from <exe folder>/Icons/sage_icon_256.png
#   macOS   : `cmake --build build --target SageMacApp` makes build/SAGE.app with sage.icns
#   Linux   : `cmake --install build --prefix ~/.local` installs the .desktop file + hicolor icons
# ============================================================================
add_custom_command(TARGET MyEngine POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:MyEngine>/Icons"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SAGE_ICON_DIR}/sage_icon_256.png" "${SAGE_ICON_DIR}/sage_icon_512.png"
            "$<TARGET_FILE_DIR:MyEngine>/Icons"
    VERBATIM)

if(APPLE)
    set(SAGE_PACKAGING_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Packaging")
    configure_file("${SAGE_PACKAGING_DIR}/macos/Info.plist.in" "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)
    find_program(SAGE_CODESIGN codesign)
    set(SAGE_MAC_SIGN_COMMAND ${CMAKE_COMMAND} -E echo "codesign not found: leaving SAGE.app unsigned")
    if(SAGE_CODESIGN)
        # ad-hoc signature (no developer account needed) so the bundle is consistent after the files are copied in
        set(SAGE_MAC_SIGN_COMMAND "${SAGE_CODESIGN}" --force --deep --sign - "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app")
    endif()
    add_custom_target(SageMacApp
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app/Contents/MacOS"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app/Contents/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app/Contents/Info.plist"
        COMMAND ${CMAKE_COMMAND} -E copy "${SAGE_ICON_DIR}/sage.icns" "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app/Contents/Resources/sage.icns"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:MyEngine>" "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app/Contents/MacOS/MyEngine"
        # the window icon is set at startup from <Resources>/Icons (SDL_GetBasePath() is Contents/Resources inside a bundle)
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app/Contents/Resources/Icons"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SAGE_ICON_DIR}/sage_icon_256.png" "${SAGE_ICON_DIR}/sage_icon_512.png"
                "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app/Contents/Resources/Icons"
        COMMAND ${SAGE_MAC_SIGN_COMMAND}
        COMMENT "Creating SAGE.app (with icon)"
        DEPENDS MyEngine
        VERBATIM)

    # `cmake --build build --target SageEditorInstall` copies the app to /Applications (the Applications folder in Finder) so it opens with a double click
    set(SAGE_EDITOR_APPS_DIR "/Applications" CACHE PATH "Where SageEditorInstall puts SAGE.app")
    # Earlier versions installed to ~/Applications; that copy would show up twice in Spotlight and Launchpad, so it is removed.
    add_custom_target(SageEditorInstall
        COMMAND ${CMAKE_COMMAND} -E remove_directory "$ENV{HOME}/Applications/SAGE.app"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SAGE_EDITOR_APPS_DIR}"
        COMMAND ${CMAKE_COMMAND} -E remove_directory "${SAGE_EDITOR_APPS_DIR}/SAGE.app"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app" "${SAGE_EDITOR_APPS_DIR}/SAGE.app"
        # one editor on the Mac: the copy in the build folder is only the source of the install, so it is removed again
        COMMAND ${CMAKE_COMMAND} -E remove_directory "${CMAKE_CURRENT_BINARY_DIR}/SAGE.app"
        COMMAND ${CMAKE_COMMAND} -E echo "Installed: ${SAGE_EDITOR_APPS_DIR}/SAGE.app"
        COMMENT "Installing SAGE.app"
        DEPENDS SageMacApp
        VERBATIM)
elseif(UNIX)
    include(GNUInstallDirs)
    install(TARGETS MyEngine RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY "${SAGE_ICON_DIR}/linux/hicolor/" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor")
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Packaging/linux/sage-editor.desktop"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
endif()

# ============================================================================
#  Shaders: Shaders/*.slang -> build/Shaders/<name>.spv       (Vulkan, every platform)
#                           -> build/Shaders/<name>.metallib  (Metal, macOS only)
#  Entry points must carry [shader("vertex")] / [shader("fragment")] attributes.
# ============================================================================
file(GLOB SAGE_SLANG_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/*.slang")
set(SAGE_SHADER_OUTPUTS "")

if(SAGE_SLANGC AND SAGE_SLANG_SOURCES)
    set(SAGE_SHADER_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/Shaders")
    file(MAKE_DIRECTORY "${SAGE_SHADER_OUT_DIR}")

    foreach(_src ${SAGE_SLANG_SOURCES})
        get_filename_component(_name "${_src}" NAME_WE)
        set(_spv "${SAGE_SHADER_OUT_DIR}/${_name}.spv")

        add_custom_command(
            OUTPUT "${_spv}"
            COMMAND "${SAGE_SLANGC}" "${_src}"
                    -target spirv -profile spirv_1_5 -fvk-use-entrypoint-name
                    -o "${_spv}"
            DEPENDS "${_src}"
            COMMENT "Slang -> SPIR-V: ${_name}"
            VERBATIM
        )
        list(APPEND SAGE_SHADER_OUTPUTS "${_spv}")

        if(APPLE AND SAGE_XCRUN)
            set(_msl  "${SAGE_SHADER_OUT_DIR}/${_name}.metal")
            set(_air  "${SAGE_SHADER_OUT_DIR}/${_name}.air")
            set(_mlib "${SAGE_SHADER_OUT_DIR}/${_name}.metallib")
            add_custom_command(
                OUTPUT "${_mlib}"
                COMMAND "${SAGE_SLANGC}" "${_src}" -target metal -o "${_msl}"
                COMMAND "${SAGE_XCRUN}" -sdk macosx metal -c "${_msl}" -o "${_air}"
                COMMAND "${SAGE_XCRUN}" -sdk macosx metallib "${_air}" -o "${_mlib}"
                DEPENDS "${_src}"
                COMMENT "Slang -> MSL -> metallib: ${_name}"
                VERBATIM
            )
            list(APPEND SAGE_SHADER_OUTPUTS "${_mlib}")
        endif()
    endforeach()
endif()

add_custom_target(SageShaders DEPENDS ${SAGE_SHADER_OUTPUTS})
add_dependencies(MyEngine SageShaders)

sage_add_player(SagePlayer)
sage_add_player(SagePlayerDev DEV)

# ============================================================================
#  Player kit: everything an exported game needs next to the editor, one folder per platform:
#      PlayerKit/<platform>/  SagePlayer(.exe)  SagePlayerDev(.exe)  kit.json  Shaders/  dotnet/ (runtime only)
#                             SageScriptCore.dll + .runtimeconfig.json + .deps.json  Assets/Fonts/  [Frameworks/SDL3.framework]
#  The editor's Export panel copies the kit of the chosen platform and adds the game. This build only produces the kit
#  of the machine it runs on; the other platforms' kits come from the CI build (PlayerKit-<platform> artifacts) and are
#  copied into PlayerKit/ next to this one.
# ============================================================================
string(TOLOWER "${CMAKE_SYSTEM_NAME}" _sage_os)
if(_sage_os STREQUAL "darwin")
    set(_sage_os "macos")
endif()
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _sage_cpu)
if(_sage_cpu MATCHES "^(x86_64|amd64)$")
    set(_sage_cpu "x64")
elseif(_sage_cpu MATCHES "^(aarch64|arm64)$")
    set(_sage_cpu "arm64")
endif()
set(SAGE_PLAYER_PLATFORM "${_sage_os}-${_sage_cpu}")
set(SAGE_PLAYER_KIT_ROOT "${CMAKE_CURRENT_BINARY_DIR}/PlayerKit")
set(SAGE_PLAYER_KIT_DIR  "${SAGE_PLAYER_KIT_ROOT}/${SAGE_PLAYER_PLATFORM}")
file(GENERATE OUTPUT "${SAGE_PLAYER_KIT_DIR}/kit.json" CONTENT
"{ \"platform\": \"${SAGE_PLAYER_PLATFORM}\", \"player\": \"$<TARGET_FILE_NAME:SagePlayer>\", \"playerDev\": \"$<TARGET_FILE_NAME:SagePlayerDev>\", \"layout\": \"data-folder\", \"version\": \"${PROJECT_VERSION}\" }\n")
set(SAGE_KIT_FRAMEWORK_COMMAND ${CMAKE_COMMAND} -E echo "player kit: ${SAGE_PLAYER_PLATFORM}")
if(SAGE_USE_SDL3_FRAMEWORK)
    set(SAGE_KIT_FRAMEWORK_COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${SAGE_SDL3_FRAMEWORK_DIR}/SDL3.framework" "${SAGE_PLAYER_KIT_DIR}/Frameworks/SDL3.framework")
endif()
add_custom_target(SagePlayerKit
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SagePlayer>" "$<TARGET_FILE:SagePlayerDev>" "${SAGE_PLAYER_KIT_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_BINARY_DIR}/Shaders" "${SAGE_PLAYER_KIT_DIR}/Shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_BINARY_DIR}/dotnet" "${SAGE_PLAYER_KIT_DIR}/dotnet"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_BINARY_DIR}/Scripts/SageScriptCore.dll"
            "${CMAKE_CURRENT_BINARY_DIR}/Scripts/SageScriptCore.runtimeconfig.json"
            "${CMAKE_CURRENT_BINARY_DIR}/Scripts/SageScriptCore.deps.json"
            "${SAGE_PLAYER_KIT_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${SAGE_ROOT}/Assets/Fonts" "${SAGE_PLAYER_KIT_DIR}/Assets/Fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icons/sage_icon_1024.png"
            "${SAGE_PLAYER_KIT_DIR}"
    COMMAND ${SAGE_KIT_FRAMEWORK_COMMAND}
    COMMENT "Assembling the player kit (${SAGE_PLAYER_PLATFORM})"
    DEPENDS SagePlayer SagePlayerDev SageShaders
    VERBATIM)
add_dependencies(SagePlayerKit SageScripts)
add_dependencies(MyEngine SagePlayerKit)
target_compile_definitions(MyEngine PRIVATE SAGE_PLAYER_KIT_DIR="${SAGE_PLAYER_KIT_ROOT}" SAGE_PLAYER_PLATFORM="${SAGE_PLAYER_PLATFORM}")

# ============================================================================
#  Unit tests (no GPU or window needed, so CI runs them on every platform): ctest --test-dir build
# ============================================================================
if(SAGE_BUILD_TESTS)
    enable_testing()
    file(GLOB SAGE_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Tests/*.cpp")
    add_executable(SageTests ${SAGE_TEST_SOURCES})
    target_link_libraries(SageTests PRIVATE SageCore sage_stb)
    target_compile_options(SageTests PRIVATE ${SAGE_WARN_TESTS})
    add_test(NAME SageTests COMMAND SageTests)
endif()