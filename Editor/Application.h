#pragma once

#include "Assets/AssetManager.h"
#include "Core/JobSystem.h"
#include "Core/Memory.h"
#include "InputManager.h"
#include "Layer.h"
#include "RHI/RHI.h"
#ifdef SAGE_NO_IMGUI
#include "UI/ImGuiRendererStub.h"   // the player: no Dear ImGui is compiled or linked
#else
#include "UI/ImGuiRenderer.h"
#endif

#include <SDL3/SDL.h>

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

struct ApplicationConfig {
    std::string title  = "SAGE";
    int         width  = 1280;
    int         height = 720;
    SDL_WindowFlags windowFlags = SDL_WINDOW_RESIZABLE;   // the backend flag and high-DPI are added automatically

    bool   captureMouse    = true;        // confine the visible mouse to the window (Escape frees it, click re-grabs)

    // Graphics
    #if defined(__APPLE__)
    RHI::Backend graphicsAPI = RHI::Backend::Metal;   // Metal on macOS (Vulkan via MoltenVK with --vulkan)
#else
    RHI::Backend graphicsAPI = RHI::Backend::Vulkan;
#endif
    bool         vsync       = false;      // off: the frame rate is whatever the machine can reach (set true to match the monitor)
#if defined(NDEBUG)
    bool         gpuValidation = false;
#else
    bool         gpuValidation = true;    // Vulkan validation layer / Metal debug layer
#endif
    std::string  shaderDirectory;         // empty = SAGE_SHADER_DIR (build/Shaders)
    std::string  windowIconFile;          // PNG for the window; empty = the engine icon (editor), "none" = leave the system default
    bool         enableImGui = true;      // Dear ImGui host (docking); layers draw in OnUI()

    // Runtime services
    unsigned     jobWorkerThreads = 0;                  // 0 = hardware threads - 1
    size_t       frameAllocatorBytes = 4u * 1024 * 1024;  // per-frame scratch arena, reset every frame
    std::string  assetDirectory;                        // empty = <repo>/Assets in dev builds, else <exe>/Assets

    double fixedStep       = 1.0 / 60.0;  // simulation step in seconds
    double maxFrameTime    = 0.25;        // longer frames (debugger, window drag) are clamped to this
    int    maxFixedSteps   = 8;           // per frame; stops the "spiral of death" when the sim can't keep up

    int    targetFPS       = 0;           // 0 = uncapped: shows whatever the machine can reach (60, 144, 240...)
    int    backgroundFPS   = 30;          // used while the window has no focus (0 = same as targetFPS)
    int    idleFPS         = 0;           // used when nothing happens: no input for idleAfterSeconds and no layer asks for
                                          // continuous frames (0 = off, always targetFPS). Any input goes back to full speed.
    double idleAfterSeconds = 1.0;
};

// Timing info, valid during the frame callbacks (Application::GetTime()).
struct FrameTime {
    double   delta     = 0.0;   // seconds the last frame took (clamped)
    double   total     = 0.0;   // seconds since Run() started
    double   fixedStep = 1.0 / 60.0;
    float    alpha     = 0.0f;  // render interpolation factor between fixed steps, 0..1
    double   fps       = 0.0;   // smoothed over ~0.5 s
    uint64_t frame     = 0;
};

// ============================================================================
//  Application: owns SDL, the window, the InputManager, the RHI device and the main loop.
//
//      ApplicationConfig cfg; cfg.title = "My Editor";
//      Application app(cfg);
//      app.PushLayer<GameLayer>();
//      app.PushOverlay<DebugLayer>();
//      return app.Run();
//
//  Rendering: Run() calls Device::BeginFrame() before the layers' OnRender and EndFrame() after
//  OnUI. Layers record into GetCommandList() (nullptr when the frame is skipped, e.g. resizing).
//  Subclass it to plug in more through the protected hooks.
// ============================================================================
class Application {
public:
    explicit Application(ApplicationConfig config = {});
    virtual ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Runs until Quit() or the window is closed. Calls Init() if you haven't. Returns an exit code.
    int  Run();
    void Quit() { m_running = false; }

    // Layers. Safe to call at any time (even from inside a layer callback): changes made while
    // the frame is being processed are applied at the start of the next frame.
    template <class T, class... Args>
    T& PushLayer(Args&&... args) { return Push<T>(false, std::forward<Args>(args)...); }
    template <class T, class... Args>
    T& PushOverlay(Args&&... args) { return Push<T>(true, std::forward<Args>(args)...); }
    void PopLayer(Layer* layer);

    InputManager&            GetInput()  { return *m_input; }
    RHI::Device&             GetDevice() { return *m_device; }
    Sage::JobSystem&         GetJobs()   { return *m_jobs; }
    Sage::AssetManager&      GetAssets() { return *m_assets; }
    Sage::FrameAllocator&    GetFrameAllocator() { return m_frameAllocator; }   // valid until the next frame starts
    RHI::CommandList*        GetCommandList() const { return m_frameCmd; }   // valid in OnRender / OnUI
    SDL_Window*              GetWindow() const { return m_window; }
    const FrameTime&         GetTime() const { return m_time; }
    const ApplicationConfig& GetConfig() const { return m_config; }
    ApplicationConfig& MutableConfig() { return m_config; }   // the frame-rate limits can be changed while running
    bool IsRunning() const { return m_running; }

protected:
    // Hooks for a renderer / UI backend. All optional.
    virtual bool OnInit()       { return true; }   // after SDL, window, input and device exist
    virtual void OnShutdown()   {}                 // after layers detached, before the device is destroyed
    virtual void BeginRender()  {}                 // after Device::BeginFrame, before the layers' OnRender
    virtual void BeginUI()      {}                 // before the layers' OnUI    (e.g. ImGui::NewFrame)
    virtual void EndUI()        {}                 // after  the layers' OnUI    (e.g. ImGui::Render)
    virtual void EndRender()    {}                 // before Device::EndFrame (present)

private:
    struct PendingAdd { std::unique_ptr<Layer> layer; bool overlay; };

    template <class T, class... Args>
    T& Push(bool overlay, Args&&... args) {
        static_assert(std::is_base_of<Layer, T>::value, "T must derive from Layer");
        auto layer = std::make_unique<T>(std::forward<Args>(args)...);
        T& ref = *layer;
        m_pendingAdds.push_back({ std::move(layer), overlay });
        if (m_initialized && !m_inFrame) ApplyPendingLayerChanges();   // outside the loop: attach right away
        return ref;
    }

    bool Init();
    void Shutdown();
    void PumpEvents();
    void ApplyPendingLayerChanges();
    void LimitFrameRate(uint64_t frameStartNs) const;

    ApplicationConfig m_config;
    SDL_Window*       m_window = nullptr;
    std::unique_ptr<InputManager> m_input;
    std::unique_ptr<RHI::Device>  m_device;
    std::unique_ptr<ImGuiRenderer> m_imgui;
    std::unique_ptr<Sage::JobSystem>    m_jobs;
    std::unique_ptr<Sage::AssetManager> m_assets;
    Sage::FrameAllocator                m_frameAllocator;
    RHI::CommandList*             m_frameCmd = nullptr;

    // Bottom -> top. Indices [0, m_overlayStart) are layers, the rest are overlays.
    std::vector<std::unique_ptr<Layer>> m_layers;
    size_t                              m_overlayStart = 0;
    std::vector<PendingAdd>             m_pendingAdds;
    std::vector<Layer*>                 m_pendingRemovals;

    FrameTime m_time;
    bool m_initialized = false;
    bool m_running     = false;
    bool m_inFrame     = false;   // true while layer callbacks run (layer list must not change)
    uint64_t m_lastActivityNs = 0;   // last time an input event arrived (for the idle frame-rate drop)
};