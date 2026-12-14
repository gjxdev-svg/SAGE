// SAGE player: runs an exported game. No editor, no panels; see Player/PlayerGame.h.
//
//   SagePlayer                       plays the game in <folder of the program>/Game (a packaged game)
//   SagePlayer --game <folder>       plays any game folder (project.sage, Assets/, GameScripts.dll ...), for testing
//   SagePlayer --vulkan              forces Vulkan (macOS uses Metal otherwise)

#include "Application.h"
#include "Config.h"
#include "Core/Log.h"
#include "Player/PlayerGame.h"
#include "UI/EditorProject.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>   // WinMain for the Windows GUI subsystem (a game has no command prompt)
#include "Core/BasePath.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#ifndef SAGE_SCRIPT_DIR
#define SAGE_SCRIPT_DIR ""
#endif
#ifndef SAGE_VERSION
#define SAGE_VERSION "0.0.0"
#endif

namespace fs = std::filesystem;

static void Fail(const std::string& message) {
    std::fprintf(stderr, "%s\n", message.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Cannot start the game", message.c_str(), nullptr);
}

int main(int argc, char* argv[]) {
    fs::path base;
    if (const char* b = Sage::BasePath()) base = b;

    fs::path gameRoot = base / "Game";
    bool forceVulkan = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--version") { std::printf("%s\n", SAGE_VERSION); return 0; }
        if (arg == "--game" && i + 1 < argc) gameRoot = argv[++i];
        else if (arg == "--vulkan") forceVulkan = true;
    }


    Sage::EditorProject project;
    std::string error;
    if (!Sage::EditorProject::Load(gameRoot, project, &error)) {
        Fail("The game data was not found:\n" + gameRoot.string() + "\n\n" + error);
        return 1;
    }

    Sage::PlayerPaths paths;
    paths.gameRoot = gameRoot;
    std::error_code ec;
    paths.runtimeDir = fs::exists(base / "SageScriptCore.dll", ec) ? base : fs::path(SAGE_SCRIPT_DIR);

    const Sage::PlayerSettings& ps = project.player;
    ApplicationConfig config;
    config.width = std::max(ps.width, 320);
    config.height = std::max(ps.height, 200);
    if (ps.resizable) config.windowFlags |= SDL_WINDOW_RESIZABLE; else config.windowFlags &= ~SDL_WINDOW_RESIZABLE;
    if (ps.windowMode != 0) config.windowFlags |= SDL_WINDOW_FULLSCREEN;
    if (ps.startMaximized) config.windowFlags |= SDL_WINDOW_MAXIMIZED;
    if (ps.alwaysOnTop) config.windowFlags |= SDL_WINDOW_ALWAYS_ON_TOP;
    config.captureMouse = false;
    config.vsync = ps.vsync;
    config.gpuValidation = false;
    config.fixedStep = 1.0 / static_cast<double>(std::max(ps.fixedHz, 1));
    config.maxFrameTime = ps.maxFrameTime;
    config.targetFPS = ps.targetFPS;
    config.backgroundFPS = ps.runInBackground ? 0 : 30;
    config.idleFPS = 0;
    config.assetDirectory = Sage::PathToUtf8(project.AssetsDir());
    {   // the game's own icon (icon.png next to project.sage); without one the window keeps the system default
        std::error_code ec;
        const std::filesystem::path icon = paths.gameRoot / "icon.png";
        config.windowIconFile = std::filesystem::exists(icon, ec) ? Sage::PathToUtf8(icon) : std::string("none");
    }
#ifdef SAGE_PLAYER_DEV
    config.enableImGui = true;
#else
    config.enableImGui = false;
#endif
    if (forceVulkan) config.graphicsAPI = RHI::Backend::Vulkan;
    config.title = ps.WindowTitle(project.name, Sage::PlayerSettings::PlatformName(), RHI::BackendName(config.graphicsAPI));
#ifdef SAGE_PLAYER_DEV
    config.title += " (development build)";
#endif

    Application app(config);
    app.PushLayer<PlayerGame>(std::move(project), std::move(paths));
    return app.Run();
}
