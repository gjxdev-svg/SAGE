#include "Application.h"

#include <algorithm>

Application::Application(ApplicationConfig config) : m_config(std::move(config)) {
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

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return false;
    }

    m_window = SDL_CreateWindow(m_config.title.c_str(), m_config.width, m_config.height, m_config.windowFlags);
    if (!m_window) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return false;
    }

    m_input = std::make_unique<InputManager>();
    if (m_config.captureMouse) m_input->AttachWindow(m_window);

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

    // Top layer first, so overlays go away before the layers they sit on.
    m_inFrame = true;
    for (auto it = m_layers.rbegin(); it != m_layers.rend(); ++it) (*it)->OnDetach();
    m_layers.clear();
    m_pendingAdds.clear();
    m_pendingRemovals.clear();
    m_overlayStart = 0;
    m_inFrame = false;

    OnShutdown();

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
    for (Layer* layer : m_pendingRemovals) {
        const auto it = std::find_if(m_layers.begin(), m_layers.end(),
                                     [layer](const std::unique_ptr<Layer>& l) { return l.get() == layer; });
        if (it == m_layers.end()) continue;

        const size_t index = static_cast<size_t>(it - m_layers.begin());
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
    m_input->BeginFrame();

    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        m_input->ProcessEvent(event);   // the manager always sees everything first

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
    const bool focused = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    int fps = m_config.targetFPS;
    if (!focused && m_config.backgroundFPS > 0) fps = m_config.backgroundFPS;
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

    m_running = true;
    ApplyPendingLayerChanges();   // layers pushed before Run() (if Init ran late)

    const double fixedStep = m_config.fixedStep;
    double   accumulator   = 0.0;
    double   fpsTimer      = 0.0;
    uint32_t fpsFrames     = 0;
    uint64_t lastNs        = SDL_GetTicksNS();

    while (m_running) {
        const uint64_t frameStartNs = SDL_GetTicksNS();
        double frameTime = static_cast<double>(frameStartNs - lastNs) * 1e-9;
        lastNs    = frameStartNs;
        frameTime = std::min(frameTime, m_config.maxFrameTime);

        // 0. Layer changes requested last frame
        ApplyPendingLayerChanges();

        // 1. Input + events
        PumpEvents();
        if (!m_running) break;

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

        // 3. Variable-step update
        for (auto& layer : m_layers) {
            if (layer->IsEnabled()) layer->OnUpdate(static_cast<float>(frameTime));
        }

        // 4. World render, then 5. UI on top
        BeginRender();
        for (auto& layer : m_layers) {
            if (layer->IsEnabled()) layer->OnRender(m_time.alpha);
        }

        BeginUI();
        for (auto& layer : m_layers) {
            if (layer->IsEnabled()) layer->OnUI();
        }
        EndUI();
        EndRender();

        m_inFrame = false;

        // 6. Pacing
        LimitFrameRate(frameStartNs);
    }

    Shutdown();
    return 0;
}