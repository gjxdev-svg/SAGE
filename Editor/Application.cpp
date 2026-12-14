#include "Core/BasePath.h"
#include "Application.h"
#include "Config.h"
#include "Profiler.h"
#include "Core/Log.h"

#include <algorithm>
#include <filesystem>

#include <stb_image.h>   // decode only; the implementation lives in sage_stb (Renderer2D/StbImpl.cpp)

#ifndef SAGE_SHADER_DIR
#define SAGE_SHADER_DIR "Shaders"
#endif

namespace {

// <executable folder>/Shaders when it exists (packaged builds), otherwise the build-tree path baked in by CMake.
std::string ResolveShaderDirectory(const std::string& configured) {
    if (!configured.empty()) return configured;
    if (const char* base = Sage::BasePath()) {
        const std::string local = std::string(base) + "Shaders";
        SDL_PathInfo info;
        if (SDL_GetPathInfo(local.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY) return local;
    }
    return SAGE_SHADER_DIR;
}

#ifndef SAGE_ICON_FILE
#define SAGE_ICON_FILE ""
#endif

// Window / taskbar / dock icon. Packaged builds ship <executable folder>/Icons/sage_icon_256.png;
// dev builds fall back to the repo copy baked in by CMake. Failure is never fatal (just logs).
// Windows .exe icon (Explorer, pinned taskbar) comes from the .rc resource; macOS .app icon comes from
// sage.icns in the bundle; Linux launcher icon comes from the installed .desktop + hicolor icons.
void ApplyWindowIcon(SDL_Window* window, const std::string& custom) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path iconPath;
    if (custom == "none") return;
    if (!custom.empty() && fs::exists(custom, ec)) iconPath = custom;
    else if (!custom.empty()) return;
    if (iconPath.empty()) if (const char* base = Sage::BasePath()) {
        const fs::path local = fs::path(base) / "Icons" / "sage_icon_256.png";
        if (fs::exists(local, ec)) iconPath = local;
    }
    if (iconPath.empty()) {
        const std::string dev = SAGE_ICON_FILE;
        if (!dev.empty() && fs::exists(dev, ec)) iconPath = dev;
    }
    if (iconPath.empty()) { SDL_Log("Window icon not found (Icons/sage_icon_256.png)"); return; }

    int w = 0, h = 0, channels = 0;
    unsigned char* pixels = stbi_load(iconPath.string().c_str(), &w, &h, &channels, 4);
    if (!pixels) { SDL_Log("Window icon decode failed: %s", stbi_failure_reason()); return; }
    if (SDL_Surface* surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels, w * 4)) {
        if (!SDL_SetWindowIcon(window, surface)) SDL_Log("SDL_SetWindowIcon failed: %s", SDL_GetError());
        SDL_DestroySurface(surface);   // SDL copies the pixels, so freeing them below is safe
    }
    stbi_image_free(pixels);
}

#ifndef SAGE_ASSET_DIR
#define SAGE_ASSET_DIR ""
#endif

// Dev builds edit the repo's Assets folder directly (that is what makes hot reload useful);
// a packaged build on another machine falls back to <executable folder>/Assets.
std::filesystem::path ResolveAssetDirectory(const std::string& configured) {
    namespace fs = std::filesystem;
    if (!configured.empty()) return configured;
    std::error_code ec;
    if (const std::string dev = SAGE_ASSET_DIR; !dev.empty() && fs::is_directory(dev, ec)) return dev;
    if (const char* base = Sage::BasePath()) return fs::path(base) / "Assets";
    return "Assets";
}

} // namespace

Application::Application(ApplicationConfig config)
    : m_config(std::move(config)), m_frameAllocator(m_config.frameAllocatorBytes) {
    m_time.fixedStep = m_config.fixedStep;
}

Application::~Application() {
    Shutdown();
}

// ============================================================================
//  Lifetime
// ============================================================================

bool Application::Init() {
    if (m_initialized) return true;

    // Identity used by the OS: Linux (Wayland app-id / X11 class) matches this to sage-editor.desktop and its icon.
    SDL_SetAppMetadata("SAGE Editor", SAGE_VERSION, "com.sol.sage-editor");
    SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_TYPE_STRING, "game");

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return false;
    }

    // Backend setup must happen before the window exists (loads the Vulkan loader, picks window flags).
    uint64_t backendFlags = 0;
    if (!RHI::PrepareBackend(m_config.graphicsAPI, backendFlags)) {
        SDL_Log("RHI: %s backend is not available", RHI::BackendName(m_config.graphicsAPI));
        SDL_Quit();
        return false;
    }

    const SDL_WindowFlags flags = m_config.windowFlags | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                  static_cast<SDL_WindowFlags>(backendFlags);

    // width/height <= 0: size the window from the screen (90% x 85% of the usable area, within sane limits) so the
    // editor panels have room on both small laptops and big monitors.
    int winW = m_config.width, winH = m_config.height;
    if (winW <= 0 || winH <= 0) {
        winW = 1280; winH = 720;
        SDL_Rect usable{};
        if (SDL_DisplayID display = SDL_GetPrimaryDisplay(); display != 0 && SDL_GetDisplayUsableBounds(display, &usable) && usable.w > 0 && usable.h > 0) {
            winW = std::clamp(static_cast<int>(usable.w * 0.90), std::min(usable.w, 900), 1920);
            winH = std::clamp(static_cast<int>(usable.h * 0.85), std::min(usable.h, 600), 1200);
        }
    }
    m_window = SDL_CreateWindow(m_config.title.c_str(), winW, winH, flags);
    if (!m_window) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return false;
    }

    ApplyWindowIcon(m_window, m_config.windowIconFile);

    m_input = std::make_unique<InputManager>();
    if (m_config.captureMouse) m_input->AttachWindow(m_window);

    RHI::DeviceDesc deviceDesc;
    deviceDesc.window          = m_window;
    deviceDesc.backend         = m_config.graphicsAPI;
    deviceDesc.vsync           = m_config.vsync;
    deviceDesc.validation      = m_config.gpuValidation;
    deviceDesc.shaderDirectory = ResolveShaderDirectory(m_config.shaderDirectory);
    deviceDesc.appName         = m_config.title;
    m_device = RHI::CreateDevice(deviceDesc);
    if (!m_device) {
        SDL_Log("RHI: failed to create the %s device", RHI::BackendName(m_config.graphicsAPI));
        m_input.reset();
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
        SDL_Quit();
        return false;
    }

    if (m_config.enableImGui) {
        m_imgui = std::make_unique<ImGuiRenderer>(m_window, *m_device);
        if (!m_imgui->IsValid()) {
            SDL_Log("ImGui disabled: renderer setup failed");
            m_imgui.reset();
        }
    }

    m_jobs = std::make_unique<Sage::JobSystem>(m_config.jobWorkerThreads);
    SAGE_LOG_INFO("JobSystem: %u worker threads", m_jobs->WorkerCount());

    m_assets = std::make_unique<Sage::AssetManager>(ResolveAssetDirectory(m_config.assetDirectory));
    m_assets->RegisterLoader<Sage::TextAsset>(".txt");
    m_assets->Poll();   // creates missing .meta files and registers every asset
    SAGE_LOG_INFO("Assets: %zu assets in %s", m_assets->AssetCount(), m_assets->Root().string().c_str());

    m_initialized = true;   // set before OnInit so layers pushed from it attach immediately

    if (!OnInit()) {
        SDL_Log("Application::OnInit failed");
        Shutdown();
        return false;
    }
    return true;
}

void Application::Shutdown() {
    if (!m_initialized) return;

    if (m_device) m_device->WaitIdle();   // nothing may be in flight while layers free GPU resources

    // Top layer first, so overlays go away before the layers they sit on.
    m_inFrame = true;
    for (auto it = m_layers.rbegin(); it != m_layers.rend(); ++it) (*it)->OnDetach();
    m_layers.clear();            // layers own their RHI resources: they die here, before the device
    m_pendingAdds.clear();
    m_pendingRemovals.clear();
    m_overlayStart = 0;
    m_inFrame = false;

    OnShutdown();

    m_frameCmd = nullptr;
    m_assets.reset();
    m_jobs.reset();     // joins the worker threads
    m_imgui.reset();    // owns GPU resources: before the device
    m_device.reset();   // after every GPU resource is gone, before the window

    m_input.reset();   // closes gamepads while SDL is still alive
    SDL_DestroyWindow(m_window);
    m_window = nullptr;
    SDL_Quit();
    m_initialized = false;
}

// ============================================================================
//  Layers
// ============================================================================

void Application::PopLayer(Layer* layer) {
    if (!layer) return;
    m_pendingRemovals.push_back(layer);
    if (m_initialized && !m_inFrame) ApplyPendingLayerChanges();
}

void Application::ApplyPendingLayerChanges() {
    SAGE_ZONE();
    for (Layer* layer : m_pendingRemovals) {
        const auto it = std::find_if(m_layers.begin(), m_layers.end(),
                                     [layer](const std::unique_ptr<Layer>& l) { return l.get() == layer; });
        if (it == m_layers.end()) continue;

        const size_t index = static_cast<size_t>(it - m_layers.begin());
        if (m_device) m_device->WaitIdle();   // the layer may free GPU resources in OnDetach / its destructor
        (*it)->OnDetach();
        m_layers.erase(it);
        if (index < m_overlayStart) --m_overlayStart;
    }
    m_pendingRemovals.clear();

    for (PendingAdd& add : m_pendingAdds) {
        Layer* raw = add.layer.get();
        raw->m_app = this;
        if (add.overlay) {
            m_layers.push_back(std::move(add.layer));
        } else {
            m_layers.insert(m_layers.begin() + static_cast<std::ptrdiff_t>(m_overlayStart), std::move(add.layer));
            ++m_overlayStart;
        }
        raw->OnAttach();
    }
    m_pendingAdds.clear();
}

// ============================================================================
//  Events
// ============================================================================

void Application::PumpEvents() {
    SAGE_ZONE();

    // Last frame's ImGui state decides whether the game sees keyboard / mouse this frame.
    if (m_imgui) {
        m_input->SetBlockKeyboard(m_imgui->WantCaptureKeyboard());
        m_input->SetBlockMouse(m_imgui->WantCaptureMouse());
    }

    m_input->BeginFrame();

    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        m_lastActivityNs = SDL_GetTicksNS();
        m_input->ProcessEvent(event);   // the manager always sees everything first
        if (m_imgui) m_imgui->ProcessEvent(event);

        // Top layer first; a layer can consume the event (e.g. a UI layer that wants the mouse).
        m_inFrame = true;
        for (auto it = m_layers.rbegin(); it != m_layers.rend(); ++it) {
            if ((*it)->OnEvent(event)) break;
        }
        m_inFrame = false;
    }

    m_input->EndFrame();

    if (m_input->ShouldQuit()) Quit();
}

// ============================================================================
//  Frame pacing
// ============================================================================

void Application::LimitFrameRate(uint64_t frameStartNs) const {
    SAGE_ZONE();
    const bool focused = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    int fps = m_config.targetFPS;
    if (!focused && m_config.backgroundFPS > 0) fps = m_config.backgroundFPS;

    // Nothing happening (no input for a moment, no game running): drop the frame rate. Costs nothing visible and
    // keeps a low-end laptop cool and its battery alive; the first input event returns to full speed.
    if (m_config.idleFPS > 0 && (fps <= 0 || m_config.idleFPS < fps)) {
        const double idleFor = static_cast<double>(frameStartNs - m_lastActivityNs) * 1e-9;
        if (idleFor >= m_config.idleAfterSeconds) {
            bool busy = false;
            for (const auto& layer : m_layers) {
                if (layer->IsEnabled() && layer->WantsContinuousFrames()) { busy = true; break; }
            }
            if (!busy) fps = m_config.idleFPS;
        }
    }
    if (fps <= 0) return;

    const uint64_t targetNs  = 1000000000ull / static_cast<uint64_t>(fps);
    const uint64_t elapsedNs = SDL_GetTicksNS() - frameStartNs;
    if (elapsedNs < targetNs) SDL_DelayPrecise(targetNs - elapsedNs);
}

// ============================================================================
//  Main loop
// ============================================================================

int Application::Run() {
    if (!Init()) return 1;

    SAGE_THREAD_NAME("Main");
    m_running = true;
    ApplyPendingLayerChanges();   // layers pushed before Run() (if Init ran late)

    const double fixedStep = m_config.fixedStep;
    double   accumulator   = 0.0;
    double   fpsTimer      = 0.0;
    uint32_t fpsFrames     = 0;
    uint64_t lastNs        = SDL_GetTicksNS();
    m_lastActivityNs       = lastNs;

    while (m_running) {
        const uint64_t frameStartNs = SDL_GetTicksNS();
        SAGE_PLOT("FrameAllocator bytes", m_frameAllocator.Used());   // what the previous frame used
        m_frameAllocator.Reset();
        double frameTime = static_cast<double>(frameStartNs - lastNs) * 1e-9;
        lastNs    = frameStartNs;
        frameTime = std::min(frameTime, m_config.maxFrameTime);

        // 0. Layer changes requested last frame
        ApplyPendingLayerChanges();

        // 1. Input + events
        PumpEvents();
        if (!m_running) break;
        m_assets->Update(static_cast<float>(frameTime));   // hot reload: listeners run here, before the layers update

        // Minimized: keep pumping events but don't simulate or render.
        if (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) {
            accumulator = 0.0;
            SDL_Delay(50);
            continue;
        }

        // Timing
        m_time.delta = frameTime;
        m_time.total += frameTime;
        ++m_time.frame;

        fpsTimer += frameTime;
        ++fpsFrames;
        if (fpsTimer >= 0.5) {
            m_time.fps = static_cast<double>(fpsFrames) / fpsTimer;
            fpsTimer   = 0.0;
            fpsFrames  = 0;
        }

        m_inFrame = true;

        // 2. Fixed-step simulation (catches up if the frame was slow, but never more than maxFixedSteps)
        {
            SAGE_ZONE_N("FixedUpdate");
            accumulator += frameTime;
            int steps = 0;
            while (accumulator >= fixedStep && steps < m_config.maxFixedSteps) {
                for (auto& layer : m_layers) {
                    if (layer->IsEnabled()) layer->OnFixedUpdate(static_cast<float>(fixedStep));
                }
                accumulator -= fixedStep;
                ++steps;
            }
            if (steps == m_config.maxFixedSteps && accumulator >= fixedStep) {
                accumulator = 0.0;   // can't keep up: drop the backlog instead of spiralling
            }
            m_time.alpha = static_cast<float>(accumulator / fixedStep);
        }

        // 3. Variable-step update
        {
            SAGE_ZONE_N("Update");
            for (auto& layer : m_layers) {
                if (layer->IsEnabled()) layer->OnUpdate(static_cast<float>(frameTime));
            }
        }

        // 4. World render. The device may skip the frame (resize, minimized):
        //    GetCommandList() is then nullptr and layers must not record.
        {
            SAGE_ZONE_N("Render");
            m_frameCmd = m_device->BeginFrame();
            BeginRender();
            for (auto& layer : m_layers) {
                if (layer->IsEnabled()) layer->OnRender(m_time.alpha);
            }
        }

        // 5. UI on top (ImGui frame wraps every layer's OnUI)
        {
            SAGE_ZONE_N("UI");
            if (m_imgui) m_imgui->BeginFrame();
            BeginUI();
            for (auto& layer : m_layers) {
                if (layer->IsEnabled()) layer->OnUI();
            }
            EndUI();
            if (m_imgui) m_imgui->EndFrame(m_frameCmd);
            EndRender();
        }

        {
            SAGE_ZONE_N("Present");
            m_device->EndFrame();   // submit + present (no-op if the frame was skipped)
            m_frameCmd = nullptr;
        }

        m_inFrame = false;

        // 6. Pacing
        LimitFrameRate(frameStartNs);
        SAGE_FRAME_MARK();
    }

    Shutdown();
    return 0;
}