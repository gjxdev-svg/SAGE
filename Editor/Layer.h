#pragma once

#include <SDL3/SDL.h>

#include <string>
#include <utility>

class Application;

// ============================================================================
//  Layer: one self-contained piece of the app (game world, editor panels, debug
//  overlay, ImGui host, ...). Layers are updated bottom -> top and receive events
//  top -> bottom, so overlays (pushed with PushOverlay) sit above normal layers.
//
//  Per-frame order inside Application::Run():
//      1. OnEvent       (every SDL event, top layer first, return true to consume)
//      2. OnFixedUpdate (0..N times, constant dt: physics, simulation, held input)
//      3. OnUpdate      (once, variable dt: gameplay, animation, EDGE input such as "pressed")
//      4. OnRender      (once, alpha = how far we are between two fixed steps, 0..1)
//      5. OnUI          (once, after every layer rendered: GUI / editor panels / HUD)
//
//  Input rule of thumb: pressed / released / wheel are valid for ONE frame only, so read them
//  in OnUpdate. A frame may run zero or several fixed steps, so OnFixedUpdate should only read
//  held state (IsKeyDown, GetActionValue, sticks).
// ============================================================================
class Layer {
public:
    explicit Layer(std::string name = "Layer") : m_name(std::move(name)) {}
    virtual ~Layer() = default;

    Layer(const Layer&) = delete;
    Layer& operator=(const Layer&) = delete;

    virtual void OnAttach() {}                       // GetApp() is valid here
    virtual void OnDetach() {}
    virtual bool OnEvent(const SDL_Event&) { return false; }   // true = consumed, lower layers don't see it
    virtual void OnFixedUpdate(float /*fixedDt*/) {}
    virtual void OnUpdate(float /*dt*/) {}
    virtual void OnRender(float /*alpha*/) {}
    virtual void OnUI() {}

    // True while this layer needs the full frame rate (a game is running, an animation plays ...). When no layer
    // asks for it and there was no input for a moment, the Application drops to ApplicationConfig::idleFPS to save
    // battery on laptops.
    virtual bool WantsContinuousFrames() const { return false; }

    const std::string& GetName() const { return m_name; }
    bool IsEnabled() const { return m_enabled; }
    void SetEnabled(bool enabled) { m_enabled = enabled; }   // disabled layers skip update/render/UI (not events)

protected:
    Application& GetApp() const { return *m_app; }

private:
    /// hello!
    friend class Application;
    Application* m_app = nullptr;
    std::string  m_name;
    bool         m_enabled = true;
};