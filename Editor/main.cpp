#include "Application.h"
#include "Config.h"
#include "RHIDemoLayer.h"
#include "StatsOverlay.h"
#include "SceneDemoLayer.h"
#include "Game/PlatformerGame.h"
#include "UI/ActiveProject.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <string>

// ----------------------------------------------------------------------------
//  Example gameplay layer. All input *detection* is in InputManager; this only
//  asks "did it happen?" and reacts.
// ----------------------------------------------------------------------------
class GameLayer : public Layer {
public:
    GameLayer() : Layer("Game") {}

    void OnAttach() override {
        InputManager& input = GetApp().GetInput();

        m_jump = input.RegisterAction("Jump");
        m_moveX = input.RegisterAction("MoveX");
        m_moveY = input.RegisterAction("MoveY");
        m_lookX = input.RegisterAction("LookX");
        m_save = input.RegisterAction("Save");
        m_saveAs = input.RegisterAction("SaveAs");
        m_dash = input.RegisterAction("Dash");

        // One action, many devices
        input.BindAction(m_jump, InputBinding::Key(SDL_SCANCODE_SPACE));
        input.BindAction(m_jump, InputBinding::GamepadButton(SDL_GAMEPAD_BUTTON_SOUTH));
        input.BindAction(m_jump, InputBinding::JoystickButton(0));
        input.BindAction(m_jump, InputBinding::Touch(0));
        input.BindAction(m_jump, InputBinding::PenButton(1));

        input.BindAction(m_moveX, InputBinding::Key(SDL_SCANCODE_A, -1.0f));
        input.BindAction(m_moveX, InputBinding::Key(SDL_SCANCODE_D, +1.0f));
        input.BindAction(m_moveX, InputBinding::GamepadAxis(SDL_GAMEPAD_AXIS_LEFTX));
        input.BindAction(m_moveX, InputBinding::JoystickAxis(0));
        input.BindAction(m_moveX, InputBinding::JoystickHat(0, SDL_HAT_LEFT, -1.0f));
        input.BindAction(m_moveX, InputBinding::JoystickHat(0, SDL_HAT_RIGHT, +1.0f));

        input.BindAction(m_moveY, InputBinding::Key(SDL_SCANCODE_W, -1.0f));
        input.BindAction(m_moveY, InputBinding::Key(SDL_SCANCODE_S, +1.0f));
        input.BindAction(m_moveY, InputBinding::GamepadAxis(SDL_GAMEPAD_AXIS_LEFTY));
        input.BindAction(m_moveY, InputBinding::JoystickAxis(1));

        input.BindAction(m_lookX, InputBinding::MouseAxis(MouseAxisId::DeltaX, 0.1f));
        input.BindAction(m_lookX, InputBinding::GamepadAxis(SDL_GAMEPAD_AXIS_RIGHTX, 5.0f));

        input.BindAction(m_save, InputBinding::Key(SDL_SCANCODE_S).With(InputMod::Shortcut, true));
        input.BindAction(m_saveAs, InputBinding::Key(SDL_SCANCODE_S).With(InputMod::Shortcut | InputMod::Shift, true));
        input.BindAction(m_dash, InputBinding::Key(SDL_SCANCODE_Q).WithKey(SDL_SCANCODE_E));
    }

    // Held state only: a frame can run 0..N fixed steps, so never read "pressed" in here.
    void OnFixedUpdate(float /*fixedDt*/) override {
        InputManager& input = GetApp().GetInput();
        m_moveInput = { input.GetActionValue(m_moveX), input.GetActionValue(m_moveY) };
        // step physics / player movement with m_moveInput
    }

    // Once per frame: one-shot input (pressed / released / wheel) is read here.
    void OnUpdate(float /*dt*/) override {
        InputManager& input = GetApp().GetInput();

        if (input.IsMouseWheelUp())   SDL_Log("Mouse wheel up");
        if (input.IsMouseWheelDown()) SDL_Log("Mouse wheel down");

        if (input.IsActionPressed(m_jump))             SDL_Log("Jump pressed");
        if (input.IsActionHoldTriggered(m_jump, 1.0f)) SDL_Log("Jump held for 1 second (charged!)");
        if (input.IsActionTapped(m_jump))              SDL_Log("Jump tapped");
        if (input.IsActionDoubleTapped(m_jump))        SDL_Log("Jump double-tapped");

        if (input.IsActionPressed(m_save))   SDL_Log("Save");
        if (input.IsActionPressed(m_saveAs)) SDL_Log("Save As");
        if (input.IsActionPressed(m_dash))   SDL_Log("Dash (Q+E)");

        if (input.IsKeyDown(SDL_SCANCODE_W) && input.IsKeyDown(SDL_SCANCODE_D) && input.IsKeyPressed(SDL_SCANCODE_SPACE)) {
            SDL_Log("Jumped while running forward-right");
        }

        const float lookX = input.GetActionRawValue(m_lookX);
        const float zoom = input.GetMouseWheel().y;
        (void)lookX; (void)zoom;   // feed the camera
    }

    void OnRender(float /*alpha*/) override {
        // draw the world; alpha = interpolation between the last two fixed steps
    }

    void OnUI() override {
        // HUD / editor panels
    }

private:
    InputManager::ActionId m_jump = InputManager::kInvalidAction, m_moveX = InputManager::kInvalidAction,
        m_moveY = InputManager::kInvalidAction, m_lookX = InputManager::kInvalidAction,
        m_save = InputManager::kInvalidAction, m_saveAs = InputManager::kInvalidAction,
        m_dash = InputManager::kInvalidAction;
    InputVec2 m_moveInput;
};

// ----------------------------------------------------------------------------
//  Overlay (always on top): prints the raw input event list. Handy for an editor console.
// ----------------------------------------------------------------------------
class InputConsoleLayer : public Layer {
public:
    InputConsoleLayer() : Layer("InputConsole") {}

    void OnUpdate(float /*dt*/) override {
        for (const InputInfo& info : GetApp().GetInput().GetActiveInputs()) {
            if (info.state == InputState::Pressed) {
                SDL_Log("[PRESSED]  %s", info.name);
            }
            else if (info.state == InputState::Released) {
                SDL_Log("[RELEASED] %s (held %.2fs)", info.name, info.duration);
            }
        }
    }
};

int main(int argc, char* argv[]) {
    // The SAGE Hub asks each editor it finds which version it is: print it and leave before anything opens.
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--version") { std::printf("%s\n", SAGE_VERSION); return 0; }

    Sage::ConsoleLog::CaptureEngineMessages();   // so the Console panel also shows what is logged during startup

    ApplicationConfig config;
#if defined(__APPLE__)
    const char* const hostPlatform = "Apple";
#elif defined(_WIN32)
    const char* const hostPlatform = "Windows";
#else
    const char* const hostPlatform = "Linux";
#endif
    config.title = std::string("SAGE Editor v") + SAGE_VERSION + " | " + hostPlatform;
    config.width = 0;    // 0 = size from the screen (see Application::Init)
    config.height = 0;

    // Default backend comes from ApplicationConfig (Metal on macOS, Vulkan elsewhere); --vulkan forces Vulkan.
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--vulkan") config.graphicsAPI = RHI::Backend::Vulkan;
    config.title += std::string(" | ") + RHI::BackendName(config.graphicsAPI);

    // Which game project is open: --project <folder>, else the last one, else a fresh "My Game". The project's Assets
    // folder is the asset root, its Scripts folder holds the C#.
    Sage::ProjectHost::g_exePath = argc > 0 ? argv[0] : "";
    {
        std::string projectError;
        if (!Sage::ProjectHost::ResolveStartupProject(argc, argv, Sage::ProjectHost::g_project, &projectError) || !projectError.empty())
            SDL_Log("Project: %s", projectError.c_str());
        if (!Sage::ProjectHost::g_project.root.empty()) {
            config.assetDirectory = Sage::PathToUtf8(Sage::ProjectHost::g_project.AssetsDir());
            const Sage::PlayerSettings& ps = Sage::ProjectHost::g_project.player;
            config.title += " - " + (ps.productName.empty() ? Sage::ProjectHost::g_project.name : ps.productName);
            config.vsync = ps.vsync;
            config.fixedStep = 1.0 / static_cast<double>(ps.fixedHz);
            config.targetFPS = ps.targetFPS;
            config.idleFPS = ps.idleFPS;
        }
    }

    Application app(config);
    bool demos = false;
    for (int i = 1; i < argc; ++i) if (std::string(argv[i]) == "--demos") demos = true;
    if (demos) {
        app.PushLayer<GameLayer>();
        app.PushLayer<RHIDemoLayer>();
        app.PushLayer<SceneDemoLayer>();
        app.PushOverlay<InputConsoleLayer>();
    }
    else {
        app.PushLayer<PlatformerGame>();
    }
    app.PushOverlay<StatsOverlayLayer>();
    return app.Run();
}