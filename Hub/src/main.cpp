// SAGE Hub: the launcher for the SAGE Editor. Pick or create a project anywhere on disk and it opens straight in the editor.

#include "HubApp.h"
#include "SdlRenderer.h"
#include "Theme.h"

#include "imgui.h"
#include "imgui_impl_sdl3.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "stb_image.h"

#ifndef SAGE_HUB_VERSION
#define SAGE_HUB_VERSION "0.0.1"
#endif

int main(int argc, char* argv[]) {
    // Developer options: --page <setup|projects|templates|installs|new|install-dialog|prefs>, --capture <file.png> (saves a
    // screenshot after a few frames and quits), --size <w>x<h>.
    std::string startPage, capture, openProject;
    int winW = 1280, winH = 800;
    float fakeDensity = 1.0f;            // --density 2: draw the way a Retina display does (a 2x pixel window, ImGui at half size)
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--version") { std::printf("%s\n", SAGE_HUB_VERSION); return 0; }
        if (a == "--page" && i + 1 < argc) startPage = argv[++i];
        else if (a == "--open" && i + 1 < argc) openProject = argv[++i];
        else if (a == "--capture" && i + 1 < argc) capture = argv[++i];
        else if (a == "--density" && i + 1 < argc) fakeDensity = float(std::atof(argv[++i]));
        else if (a == "--size" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &winW, &winH);
    }

    SDL_SetHint(SDL_HINT_APP_NAME, "SAGE Hub");
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError()); return 1; }

    // sized in "dp"; on Windows / Linux at 125% or 150% the window and everything in it grow with the display scale
    const float scale = std::max(1.0f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
    Hub::UI::g_scale = capture.empty() ? scale : 1.0f;

    SDL_Window* window = SDL_CreateWindow("SAGE Hub", int(float(winW) * Hub::UI::g_scale * fakeDensity), int(float(winH) * Hub::UI::g_scale * fakeDensity),
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) { std::fprintf(stderr, "Cannot create the window: %s\n", SDL_GetError()); return 1; }
    // Window and Dock icon: the Hub's own logo, from Assets/Hub next to the executable or from the source tree.
    {
        std::vector<std::string> icons;
        if (const char* base = SDL_GetBasePath()) icons.push_back(std::string(base) + "Assets/Hub/hub_256.png");
        icons.push_back(std::string(SAGE_HUB_ASSET_DIR) + "/hub_256.png");
        for (const std::string& path : icons) {
            int iw = 0, ih = 0, comp = 0;
            unsigned char* pixels = stbi_load(path.c_str(), &iw, &ih, &comp, 4);
            if (!pixels) continue;
            if (SDL_Surface* surface = SDL_CreateSurfaceFrom(iw, ih, SDL_PIXELFORMAT_RGBA32, pixels, iw * 4)) {
                SDL_SetWindowIcon(window, surface);
                SDL_DestroySurface(surface);
            }
            stbi_image_free(pixels);
            break;
        }
    }
    SDL_SetWindowMinimumSize(window, int(940 * Hub::UI::g_scale), int(600 * Hub::UI::g_scale));

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) { std::fprintf(stderr, "Cannot create the renderer: %s\n", SDL_GetError()); return 1; }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;          // the Hub keeps its own settings (hub.json)
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    HubGfx::Init(renderer);

    std::string fontProblem;
    Hub::UI::LoadFonts(&fontProblem);
    if (!fontProblem.empty()) std::fprintf(stderr, "%s\n", fontProblem.c_str());
    Hub::UI::ApplyStyle();
    ImGui::GetStyle().FontSizeBase = Hub::UI::S(14);

    Hub::HubApp app;
    app.Init(window, renderer);
    if (!startPage.empty()) app.ShowPage(startPage);
    if (!openProject.empty()) app.OpenProjectNow(openProject);

    // the window icon is the same logo the Hub shows
    int frame = 0;
    bool running = true;
    while (running && !app.WantsQuit()) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == SDL_GetWindowID(window))) running = false;
        }

        ImGui_ImplSDL3_NewFrame();
        if (fakeDensity > 1.0f) {
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(window, &pw, &ph);
            ImGui::GetIO().DisplaySize = ImVec2(float(pw) / fakeDensity, float(ph) / fakeDensity);
            ImGui::GetIO().DisplayFramebufferScale = ImVec2(fakeDensity, fakeDensity);
        }
        ImGui::NewFrame();
        app.Frame();
        ImGui::Render();

        SDL_SetRenderDrawColor(renderer, 19, 19, 19, 255);
        SDL_RenderClear(renderer);
        HubGfx::Render(ImGui::GetDrawData());

        if (!capture.empty() && ++frame == 12) {
            SDL_Surface* shot = SDL_RenderReadPixels(renderer, nullptr);
            if (shot) { SDL_SavePNG(shot, capture.c_str()); SDL_DestroySurface(shot); }
            running = false;
        }
        SDL_RenderPresent(renderer);
        if (ImGui::GetIO().WantTextInput == false && SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) SDL_Delay(50);
    }

    app.Shutdown();
    HubGfx::Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
