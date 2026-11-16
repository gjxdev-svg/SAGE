#include "InputManager.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace {

constexpr const char* kMouseNames[] = {
    "Mouse 0", "Left Mouse", "Middle Mouse", "Right Mouse", "Mouse X1", "Mouse X2"
};
constexpr const char* kMouseAxisNames[] = { "Mouse Delta X", "Mouse Delta Y", "Mouse Wheel X", "Mouse Wheel Y" };
constexpr float kPi = 3.14159265358979f;

// Pre-built name strings so the event list never allocates per frame.
struct NameTable {
    std::vector<std::string> names;
    const char* operator[](size_t i) const { return i < names.size() ? names[i].c_str() : ""; }
};

NameTable MakeNumbered(const char* prefix, int count) {
    NameTable t;
    t.names.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) t.names.push_back(std::string(prefix) + std::to_string(i));
    return t;
}

const NameTable& JoyButtonNames() { static const NameTable t = MakeNumbered("Joystick Button ", InputManager::kMaxJoyButtons); return t; }
const NameTable& TouchNames()     { static const NameTable t = MakeNumbered("Touch Finger ", InputManager::kMaxTouchPoints); return t; }
const NameTable& PenButtonNames() { static const NameTable t = MakeNumbered("Pen Button ", InputManager::kPenButtons); return t; }
const NameTable& HatNames() {
    static const NameTable t = [] {
        NameTable n;
        const char* dirs[] = { "Up", "Right", "Down", "Left" }; // bit order of SDL_HAT_*
        for (int h = 0; h < InputManager::kMaxJoyHats; ++h)
            for (int d = 0; d < 4; ++d)
                n.names.push_back("Hat " + std::to_string(h) + " " + dirs[d]);
        return n;
    }();
    return t;
}

inline float Normalize(Sint16 v) {
    return v < 0 ? static_cast<float>(v) / 32768.0f : static_cast<float>(v) / 32767.0f;
}

// Cuts the deadzone and rescales so output still spans 0..1 (no jump at the edge).
inline float ApplyDeadzone(float v, float dz) {
    const float a = std::fabs(v);
    if (a <= dz) return 0.0f;
    const float s = (a - dz) / (1.0f - dz);
    return v < 0.0f ? -s : s;
}

inline bool IsTrigger(int axis) {
    return axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
}

inline Uint16 ToU16(float f) { return static_cast<Uint16>(std::clamp(f, 0.0f, 1.0f) * 65535.0f); }

} // namespace

// ============================================================================
//  Lifetime
// ============================================================================

InputManager::InputManager() {
    m_activeInputs.reserve(128);
    m_actions.reserve(32);
}

InputManager::~InputManager() {
    for (GamepadSlot& g : m_pads) {
        if (g.handle) SDL_CloseGamepad(g.handle);
        g = GamepadSlot{};
    }
    for (JoystickSlot& j : m_joys) {
        if (j.handle) SDL_CloseJoystick(j.handle);
        j = JoystickSlot{};
    }
}

// ============================================================================
//  Window / mouse capture
// ============================================================================

void InputManager::AttachWindow(SDL_Window* window, bool captureMouse) {
    m_window = window;
    m_recaptureOnFocus = false;
    if (m_window && captureMouse) {
        SetMouseCaptured(true);
        // If the window isn't focused yet the capture may not stick; retry when focus arrives.
        m_recaptureOnFocus = !IsMouseCaptured();
    }
}

void InputManager::DetachWindow() {
    m_window = nullptr;
    m_recaptureOnFocus = false;
}

void InputManager::SetMouseCaptured(bool captured) {
    if (!m_window) return;
    // Grab = the cursor stays visible but is confined to the window.
    if (!SDL_SetWindowMouseGrab(m_window, captured)) {
        SDL_Log("InputManager: SDL_SetWindowMouseGrab failed: %s", SDL_GetError());
    }
}

bool InputManager::IsMouseCaptured() const {
    return m_window && SDL_GetWindowMouseGrab(m_window);
}

// ============================================================================
//  Frame
// ============================================================================

void InputManager::BeginFrame() {
    // Edge / delta state is cleared; "down" state persists across frames.
    m_keyPressed.reset();
    m_keyReleased.reset();
    m_mousePressed.reset();
    m_mouseReleased.reset();
    m_mouseClicks.fill(0);
    m_mouseDelta = {};
    m_mouseWheel = {};
    m_mouseWrapped = false;
    if (m_warpFramesLeft > 0) --m_warpFramesLeft;
    m_textInput.clear();

    for (GamepadSlot& g : m_pads) {
        g.pressed.reset();
        g.released.reset();
        g.axisPressed.reset();
    }
    for (JoystickSlot& j : m_joys) {
        j.pressed.reset();
        j.released.reset();
        j.hatPressed.fill(0);
        j.hatReleased.fill(0);
        j.ball.fill({});
    }
    for (InputTouchPoint& t : m_touch) {
        t.pressed = t.released = false;
        t.dx = t.dy = 0.0f;
    }

    m_pen.pressed = m_pen.released = false;
    m_pen.buttonsPressed.reset();
    m_pen.buttonsReleased.reset();

    m_activeInputs.clear(); // keeps capacity: no allocation in steady state
}

void InputManager::ProcessEvent(const SDL_Event& event) {
    m_eventNs = event.common.timestamp;

    switch (event.type) {
        case SDL_EVENT_QUIT:
            m_shouldQuit = true;
            break;

        case SDL_EVENT_WINDOW_FOCUS_LOST:
            ReleaseKeyboardAndMouse(); // avoid "stuck" keys
            if (m_window && m_autoCapture) {
                // Let the user alt-tab away; give the mouse back when focus returns.
                m_recaptureOnFocus = IsMouseCaptured();
                if (m_recaptureOnFocus) SetMouseCaptured(false);
            }
            break;

        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            if (m_window && m_autoCapture && m_recaptureOnFocus) {
                m_recaptureOnFocus = false;
                SetMouseCaptured(true);
            }
            break;

        // --- Keyboard -------------------------------------------------------
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            if (!event.key.repeat) {
                // Escape frees the mouse. The key press is still reported like any other key.
                if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE &&
                    m_window && m_autoCapture && IsMouseCaptured()) {
                    SetMouseCaptured(false);
                }
                SetKey(event.key.scancode, event.key.down);
            }
            break;

        case SDL_EVENT_TEXT_INPUT:
            m_textInput += event.text.text;
            break;

        // --- Mouse ----------------------------------------------------------
        case SDL_EVENT_MOUSE_MOTION:
            HandleMouseMotion(event.motion);
            break;

        case SDL_EVENT_MOUSE_WHEEL: {
            const float dir = (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) ? -1.0f : 1.0f;
            SetMouseWheel(event.wheel.x * dir, event.wheel.y * dir);
            break;
        }

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            // A left click while the mouse is free captures it again (and is swallowed).
            if (m_window && m_autoCapture && !m_blockMouse &&
                event.button.button == SDL_BUTTON_LEFT && !IsMouseCaptured()) {
                SetMouseCaptured(true);
                break;
            }
            SetMouseButton(event.button.button, event.button.down, event.button.clicks);
            break;

        case SDL_EVENT_MOUSE_BUTTON_UP:
            SetMouseButton(event.button.button, event.button.down, event.button.clicks);
            break;

        // --- Gamepad --------------------------------------------------------
        case SDL_EVENT_GAMEPAD_ADDED:
            OnGamepadAdded(event.gdevice.which);
            break;

        case SDL_EVENT_GAMEPAD_REMOVED:
            OnGamepadRemoved(event.gdevice.which);
            break;

        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            const int pad = FindPad(event.gbutton.which);
            if (pad >= 0) SetPadButton(pad, event.gbutton.button, event.gbutton.down);
            break;
        }

        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            const int pad = FindPad(event.gaxis.which);
            if (pad >= 0) SetPadAxis(pad, event.gaxis.axis, event.gaxis.value);
            break;
        }

        case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
            HandlePadTouchpad(event.type, event.gtouchpad);
            break;

        case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: {
            const int pad = FindPad(event.gsensor.which);
            if (pad < 0) break;
            int idx = -1;
            if (event.gsensor.sensor == SDL_SENSOR_ACCEL) idx = 0;
            else if (event.gsensor.sensor == SDL_SENSOR_GYRO) idx = 1;
            if (idx >= 0) {
                m_pads[pad].sensor[idx] = { event.gsensor.data[0], event.gsensor.data[1], event.gsensor.data[2] };
            }
            break;
        }

        // --- Raw joystick ---------------------------------------------------
        case SDL_EVENT_JOYSTICK_ADDED:
            OnJoystickAdded(event.jdevice.which);
            break;

        case SDL_EVENT_JOYSTICK_REMOVED:
            OnJoystickRemoved(event.jdevice.which);
            break;

        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        case SDL_EVENT_JOYSTICK_BUTTON_UP: {
            const int joy = FindJoy(event.jbutton.which);
            if (joy >= 0) SetJoyButton(joy, event.jbutton.button, event.jbutton.down);
            break;
        }

        case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
            const int joy = FindJoy(event.jaxis.which);
            if (joy >= 0 && event.jaxis.axis < kMaxJoyAxes) {
                m_joys[joy].axes[event.jaxis.axis] = Normalize(event.jaxis.value);
            }
            break;
        }

        case SDL_EVENT_JOYSTICK_HAT_MOTION: {
            const int joy = FindJoy(event.jhat.which);
            if (joy >= 0) SetJoyHat(joy, event.jhat.hat, event.jhat.value);
            break;
        }

        case SDL_EVENT_JOYSTICK_BALL_MOTION: {
            const int joy = FindJoy(event.jball.which);
            if (joy >= 0 && event.jball.ball < kMaxJoyBalls) {
                m_joys[joy].ball[event.jball.ball].x += static_cast<float>(event.jball.xrel);
                m_joys[joy].ball[event.jball.ball].y += static_cast<float>(event.jball.yrel);
            }
            break;
        }

        // --- Touch ----------------------------------------------------------
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED:
            HandleFinger(event.type, event.tfinger);
            break;

        // --- Pen ------------------------------------------------------------
        case SDL_EVENT_PEN_PROXIMITY_IN:
            m_pen.inProximity = true;
            break;

        case SDL_EVENT_PEN_PROXIMITY_OUT:
            if (m_pen.down) SetPenTouch(false, m_pen.eraser, m_pen.x, m_pen.y);
            m_pen.inProximity = false;
            break;

        case SDL_EVENT_PEN_DOWN:
        case SDL_EVENT_PEN_UP:
            m_pen.inProximity = true;
            SetPenTouch(event.ptouch.down, event.ptouch.eraser, event.ptouch.x, event.ptouch.y);
            break;

        case SDL_EVENT_PEN_MOTION:
            m_pen.x = event.pmotion.x;
            m_pen.y = event.pmotion.y;
            break;

        case SDL_EVENT_PEN_BUTTON_DOWN:
        case SDL_EVENT_PEN_BUTTON_UP:
            SetPenButton(event.pbutton.button, event.pbutton.down);
            break;

        case SDL_EVENT_PEN_AXIS: {
            const int a = static_cast<int>(event.paxis.axis);
            m_pen.x = event.paxis.x;
            m_pen.y = event.paxis.y;
            if (a >= 0 && static_cast<size_t>(a) < kPenAxisCount) m_pen.axes[a] = event.paxis.value;
            break;
        }

        default:
            break;
    }
}

void InputManager::EndFrame() {
    m_nowNs = SDL_GetTicksNS();
    UpdateGestures();
    UpdateActions();
    if (m_collectHeld) AppendHeldInputs();
}

// ============================================================================
//  Keyboard / mouse handlers (edge detection happens once per real change)
// ============================================================================

void InputManager::SetKey(SDL_Scancode sc, bool down) {
    const size_t i = static_cast<size_t>(sc);
    if (i == 0 || i >= kKeyCount) return;
    if (m_keyDown[i] == down) return;

    m_keyDown[i] = down;
    const char* name = SDL_GetScancodeName(sc);
    if (down) {
        m_keyPressed[i] = true;
        m_keyDownNs[i]  = m_eventNs;
        Push(InputDevice::Keyboard, InputState::Pressed, name, 1.0f);
        TryCapture(InputBinding::Key(sc));
    } else {
        m_keyReleased[i] = true;
        Push(InputDevice::Keyboard, InputState::Released, name, 0.0f, -1, SecondsBetween(m_eventNs, m_keyDownNs[i]));
    }
}

void InputManager::SetMouseButton(int button, bool down, int clicks) {
    if (!IsValidMouseButton(button)) return;
    if (m_mouseDown[button] == down) return;

    m_mouseDown[button] = down;
    if (down) {
        m_mousePressed[button] = true;
        m_mouseClicks[button]  = static_cast<uint8_t>(clicks);
        m_mouseDownNs[button]  = m_eventNs;
        Push(InputDevice::Mouse, InputState::Pressed, kMouseNames[button], 1.0f);
        TryCapture(InputBinding::MouseButton(button));
    } else {
        m_mouseReleased[button] = true;
        Push(InputDevice::Mouse, InputState::Released, kMouseNames[button], 0.0f, -1,
             SecondsBetween(m_eventNs, m_mouseDownNs[button]));
    }
}

void InputManager::SetMouseWheel(float x, float y) {
    m_mouseWheel.x += x;
    m_mouseWheel.y += y;

    // The wheel has no "held" state, so every tick is reported as a one-shot Pressed event.
    if (y > 0.0f) Push(InputDevice::Mouse, InputState::Pressed, "Mouse Wheel Up",    y);
    if (y < 0.0f) Push(InputDevice::Mouse, InputState::Pressed, "Mouse Wheel Down",  y);
    if (x > 0.0f) Push(InputDevice::Mouse, InputState::Pressed, "Mouse Wheel Right", x);
    if (x < 0.0f) Push(InputDevice::Mouse, InputState::Pressed, "Mouse Wheel Left",  x);
}

void InputManager::HandleMouseMotion(const SDL_MouseMotionEvent& m) {
    m_mousePos = { m.x, m.y };

    // The motion event caused by our own warp is not real movement: don't count its delta.
    if (m_warpFramesLeft > 0 &&
        std::fabs(m.x - m_warpTarget.x) < 1.5f && std::fabs(m.y - m_warpTarget.y) < 1.5f) {
        m_warpFramesLeft = 0;
        return;
    }

    m_mouseDelta.x += m.xrel;
    m_mouseDelta.y += m.yrel;

    // Wrap only while the mouse is captured (Escape releases it and turns wrapping off).
    if (!m_wrapMouse || !m_window || m_blockMouse || !IsMouseCaptured()) return;

    int w = 0, h = 0;
    SDL_GetWindowSize(m_window, &w, &h);
    if (w <= 0 || h <= 0) return;

    constexpr float kEdge = 1.0f;   // how close to the edge triggers the wrap
    constexpr float kLand = 3.0f;   // how far inside the opposite edge the cursor lands

    float nx = m.x, ny = m.y;
    bool wrapped = false;
    if      (m.x <= kEdge)                         { nx = static_cast<float>(w) - 1.0f - kLand; wrapped = true; }
    else if (m.x >= static_cast<float>(w) - 1.0f - kEdge) { nx = kLand;                          wrapped = true; }
    if      (m.y <= kEdge)                         { ny = static_cast<float>(h) - 1.0f - kLand; wrapped = true; }
    else if (m.y >= static_cast<float>(h) - 1.0f - kEdge) { ny = kLand;                          wrapped = true; }

    if (wrapped) {
        SDL_WarpMouseInWindow(m_window, nx, ny);
        m_warpTarget     = { nx, ny };
        m_warpFramesLeft = 2;
        m_mousePos       = { nx, ny };
        m_mouseWrapped   = true;
    }
}

void InputManager::ReleaseKeyboardAndMouse() {
    if (m_keyDown.any()) {
        for (size_t i = 0; i < kKeyCount; ++i) {
            if (m_keyDown[i]) SetKey(static_cast<SDL_Scancode>(i), false);
        }
    }
    if (m_mouseDown.any()) {
        for (int i = 1; i < kMouseButtonCount; ++i) {
            if (m_mouseDown[i]) SetMouseButton(i, false, 0);
        }
    }
}

void InputManager::GetDownKeys(std::vector<SDL_Scancode>& out) const {
    if (m_blockKeyboard || m_keyDown.none()) return;
    for (size_t i = 0; i < kKeyCount; ++i) {
        if (m_keyDown[i]) out.push_back(static_cast<SDL_Scancode>(i));
    }
}

void InputManager::GetPressedKeys(std::vector<SDL_Scancode>& out) const {
    if (m_blockKeyboard || m_keyPressed.none()) return;
    for (size_t i = 0; i < kKeyCount; ++i) {
        if (m_keyPressed[i]) out.push_back(static_cast<SDL_Scancode>(i));
    }
}

// ============================================================================
//  Gamepad
// ============================================================================

void InputManager::SetPadButton(int pad, int button, bool down) {
    if (button < 0 || static_cast<size_t>(button) >= kPadButtonCount) return;
    GamepadSlot& g = m_pads[pad];
    if (g.down[button] == down) return;

    const char* n = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(button));
    const char* name = n ? n : "Gamepad Button";

    g.down[button] = down;
    if (down) {
        g.pressed[button] = true;
        g.downNs[button]  = m_eventNs;
        Push(InputDevice::Gamepad, InputState::Pressed, name, 1.0f, pad);
        TryCapture(InputBinding::GamepadButton(static_cast<SDL_GamepadButton>(button)));
    } else {
        g.released[button] = true;
        Push(InputDevice::Gamepad, InputState::Released, name, 0.0f, pad, SecondsBetween(m_eventNs, g.downNs[button]));
    }
}

void InputManager::SetPadAxis(int pad, int axis, int16_t rawValue) {
    if (axis < 0 || static_cast<size_t>(axis) >= kPadAxisCount) return;
    GamepadSlot& g = m_pads[pad];

    const float v = Normalize(rawValue);
    g.axes[axis] = v;

    // Small hysteresis so a stick hovering at the threshold doesn't spam Pressed/Released.
    const bool  wasActive = g.axisActive[axis];
    const float threshold = wasActive ? m_pressThreshold * 0.8f : m_pressThreshold;
    const bool  active    = std::fabs(v) >= threshold;
    if (active == wasActive) return;

    g.axisActive[axis] = active;
    const char* n = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(axis));
    const char* name = n ? n : "Gamepad Axis";

    if (active) {
        g.axisPressed[axis] = true;
        Push(InputDevice::Gamepad, InputState::Pressed, name, v, pad);
        TryCapture(InputBinding::GamepadAxis(static_cast<SDL_GamepadAxis>(axis), v < 0.0f ? -1.0f : 1.0f, -1, true));
    } else {
        Push(InputDevice::Gamepad, InputState::Released, name, 0.0f, pad);
    }
}

void InputManager::HandlePadTouchpad(uint32_t type, const SDL_GamepadTouchpadEvent& e) {
    const int pad = FindPad(e.which);
    if (pad < 0) return;
    if (e.touchpad < 0 || e.touchpad >= kPadTouchpads || e.finger < 0 || e.finger >= kPadFingers) return;

    InputTouchpadFinger& f = m_pads[pad].touch[e.touchpad][e.finger];
    f.down     = (type != SDL_EVENT_GAMEPAD_TOUCHPAD_UP);
    f.x        = e.x;
    f.y        = e.y;
    f.pressure = e.pressure;
}

void InputManager::OnGamepadAdded(SDL_JoystickID id) {
    if (FindPad(id) >= 0) return;

    int slot = -1;
    for (int i = 0; i < kMaxGamepads; ++i) {
        if (!m_pads[i].handle) { slot = i; break; }
    }
    if (slot < 0) {
        SDL_Log("InputManager: gamepad ignored, all %d slots in use", kMaxGamepads);
        return;
    }

    SDL_Gamepad* handle = SDL_OpenGamepad(id);
    if (!handle) {
        SDL_Log("InputManager: SDL_OpenGamepad failed: %s", SDL_GetError());
        return;
    }

    GamepadSlot& g = m_pads[slot];
    g = GamepadSlot{};
    g.handle = handle;
    g.id     = id;
    for (size_t a = 0; a < kPadAxisCount; ++a) {
        g.axes[a] = Normalize(SDL_GetGamepadAxis(handle, static_cast<SDL_GamepadAxis>(a)));
    }
    SDL_Log("InputManager: gamepad %d connected (%s)", slot, SDL_GetGamepadName(handle));
}

void InputManager::OnGamepadRemoved(SDL_JoystickID id) {
    const int pad = FindPad(id);
    if (pad < 0) return;

    GamepadSlot& g = m_pads[pad];
    for (size_t b = 0; b < kPadButtonCount; ++b) {
        if (g.down[b]) SetPadButton(pad, static_cast<int>(b), false); // emit Released
    }
    SDL_Log("InputManager: gamepad %d disconnected", pad);
    SDL_CloseGamepad(g.handle);
    g = GamepadSlot{};
}

int InputManager::FindPad(SDL_JoystickID id) const {
    for (int i = 0; i < kMaxGamepads; ++i) {
        if (m_pads[i].handle && m_pads[i].id == id) return i;
    }
    return -1;
}

int InputManager::GetGamepadCount() const {
    int n = 0;
    for (const GamepadSlot& g : m_pads) n += g.handle ? 1 : 0;
    return n;
}

const char* InputManager::GetGamepadName(int pad) const {
    if (!PadConnected(pad)) return "";
    const char* n = SDL_GetGamepadName(m_pads[pad].handle);
    return n ? n : "";
}

const char* InputManager::GetGamepadTypeName(int pad) const {
    if (!PadConnected(pad)) return "";
    const char* n = SDL_GetGamepadStringForType(SDL_GetGamepadType(m_pads[pad].handle));
    return n ? n : "";
}

int InputManager::GetGamepadBatteryPercent(int pad) const {
    if (!PadConnected(pad)) return -1;
    int percent = -1;
    SDL_GetGamepadPowerInfo(m_pads[pad].handle, &percent);
    return percent;
}

float InputManager::AxisDeadzone(int axis) const {
    return IsTrigger(axis) ? m_triggerDeadzone : m_stickDeadzone;
}

float InputManager::GetGamepadAxis(SDL_GamepadAxis axis, int pad) const {
    const int a = static_cast<int>(axis);
    if (!PadConnected(pad) || a < 0 || static_cast<size_t>(a) >= kPadAxisCount) return 0.0f;
    return ApplyDeadzone(m_pads[pad].axes[a], AxisDeadzone(a));
}

InputVec2 InputManager::GetGamepadStick(bool leftStick, int pad) const {
    if (!PadConnected(pad)) return {};

    const int ax = leftStick ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX;
    const int ay = leftStick ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY;
    const float x = m_pads[pad].axes[ax];
    const float y = m_pads[pad].axes[ay];

    const float mag = std::sqrt(x * x + y * y);
    if (mag <= m_stickDeadzone) return {};

    const float clamped = std::min(mag, 1.0f);
    const float scale   = ((clamped - m_stickDeadzone) / (1.0f - m_stickDeadzone)) / mag;
    return { x * scale, y * scale };
}

bool InputManager::GamepadHasSensor(int pad, SDL_SensorType type) const {
    return PadConnected(pad) && SDL_GamepadHasSensor(m_pads[pad].handle, type);
}

bool InputManager::SetGamepadSensorEnabled(int pad, SDL_SensorType type, bool enabled) {
    return PadConnected(pad) && SDL_SetGamepadSensorEnabled(m_pads[pad].handle, type, enabled);
}

InputVec3 InputManager::GetGamepadAccel(int pad) const {
    if (!PadConnected(pad)) return {};
    const auto& s = m_pads[pad].sensor[0];
    return { s[0], s[1], s[2] };
}

InputVec3 InputManager::GetGamepadGyro(int pad) const {
    if (!PadConnected(pad)) return {};
    const auto& s = m_pads[pad].sensor[1];
    return { s[0], s[1], s[2] };
}

int InputManager::GetGamepadTouchpadCount(int pad) const {
    return PadConnected(pad) ? SDL_GetNumGamepadTouchpads(m_pads[pad].handle) : 0;
}

InputTouchpadFinger InputManager::GetGamepadTouchpadFinger(int pad, int touchpad, int finger) const {
    if (!PadConnected(pad) || touchpad < 0 || touchpad >= kPadTouchpads || finger < 0 || finger >= kPadFingers) return {};
    return m_pads[pad].touch[touchpad][finger];
}

bool InputManager::RumbleGamepad(int pad, float low, float high, uint32_t durationMs) {
    return PadConnected(pad) && SDL_RumbleGamepad(m_pads[pad].handle, ToU16(low), ToU16(high), durationMs);
}

bool InputManager::RumbleGamepadTriggers(int pad, float left, float right, uint32_t durationMs) {
    return PadConnected(pad) && SDL_RumbleGamepadTriggers(m_pads[pad].handle, ToU16(left), ToU16(right), durationMs);
}

bool InputManager::SetGamepadLED(int pad, uint8_t r, uint8_t g, uint8_t b) {
    return PadConnected(pad) && SDL_SetGamepadLED(m_pads[pad].handle, r, g, b);
}

// ============================================================================
//  Raw joystick
// ============================================================================

void InputManager::OnJoystickAdded(SDL_JoystickID id) {
    if (SDL_IsGamepad(id)) return;     // handled by the gamepad API
    if (FindJoy(id) >= 0) return;

    int slot = -1;
    for (int i = 0; i < kMaxJoysticks; ++i) {
        if (!m_joys[i].handle) { slot = i; break; }
    }
    if (slot < 0) {
        SDL_Log("InputManager: joystick ignored, all %d slots in use", kMaxJoysticks);
        return;
    }

    SDL_Joystick* handle = SDL_OpenJoystick(id);
    if (!handle) {
        SDL_Log("InputManager: SDL_OpenJoystick failed: %s", SDL_GetError());
        return;
    }

    JoystickSlot& j = m_joys[slot];
    j = JoystickSlot{};
    j.handle = handle;
    j.id     = id;

    const int axes = std::min(SDL_GetNumJoystickAxes(handle), kMaxJoyAxes);
    for (int a = 0; a < axes; ++a) j.axes[a] = Normalize(SDL_GetJoystickAxis(handle, a));
    const int hats = std::min(SDL_GetNumJoystickHats(handle), kMaxJoyHats);
    for (int h = 0; h < hats; ++h) j.hat[h] = SDL_GetJoystickHat(handle, h);

    SDL_Log("InputManager: joystick %d connected (%s)", slot, SDL_GetJoystickName(handle));
}

void InputManager::OnJoystickRemoved(SDL_JoystickID id) {
    const int joy = FindJoy(id);
    if (joy < 0) return;

    JoystickSlot& j = m_joys[joy];
    for (int b = 0; b < kMaxJoyButtons; ++b) {
        if (j.down[b]) SetJoyButton(joy, b, false);
    }
    SDL_Log("InputManager: joystick %d disconnected", joy);
    SDL_CloseJoystick(j.handle);
    j = JoystickSlot{};
}

int InputManager::FindJoy(SDL_JoystickID id) const {
    for (int i = 0; i < kMaxJoysticks; ++i) {
        if (m_joys[i].handle && m_joys[i].id == id) return i;
    }
    return -1;
}

void InputManager::SetJoyButton(int joy, int button, bool down) {
    if (button < 0 || button >= kMaxJoyButtons) return;
    JoystickSlot& j = m_joys[joy];
    if (j.down[button] == down) return;

    j.down[button] = down;
    const char* name = JoyButtonNames()[static_cast<size_t>(button)];
    if (down) {
        j.pressed[button] = true;
        j.downNs[button]  = m_eventNs;
        Push(InputDevice::Joystick, InputState::Pressed, name, 1.0f, joy);
        TryCapture(InputBinding::JoystickButton(button));
    } else {
        j.released[button] = true;
        Push(InputDevice::Joystick, InputState::Released, name, 0.0f, joy, SecondsBetween(m_eventNs, j.downNs[button]));
    }
}

void InputManager::SetJoyHat(int joy, int hat, uint8_t value) {
    if (hat < 0 || hat >= kMaxJoyHats) return;
    JoystickSlot& j = m_joys[joy];

    const uint8_t old = j.hat[hat];
    if (old == value) return;

    const uint8_t pressedBits  = static_cast<uint8_t>(value & ~old);
    const uint8_t releasedBits = static_cast<uint8_t>(old & ~value);
    j.hat[hat]         = value;
    j.hatPressed[hat]  = static_cast<uint8_t>(j.hatPressed[hat] | pressedBits);
    j.hatReleased[hat] = static_cast<uint8_t>(j.hatReleased[hat] | releasedBits);

    for (int d = 0; d < 4; ++d) {
        const uint8_t bit = static_cast<uint8_t>(1u << d); // SDL_HAT_UP/RIGHT/DOWN/LEFT
        const char* name = HatNames()[static_cast<size_t>(hat * 4 + d)];
        if (pressedBits & bit) {
            Push(InputDevice::Joystick, InputState::Pressed, name, 1.0f, joy);
            TryCapture(InputBinding::JoystickHat(hat, bit));
        }
        if (releasedBits & bit) {
            Push(InputDevice::Joystick, InputState::Released, name, 0.0f, joy);
        }
    }
}

int InputManager::GetJoystickCount() const {
    int n = 0;
    for (const JoystickSlot& j : m_joys) n += j.handle ? 1 : 0;
    return n;
}

const char* InputManager::GetJoystickName(int joy) const {
    if (!JoyConnected(joy)) return "";
    const char* n = SDL_GetJoystickName(m_joys[joy].handle);
    return n ? n : "";
}

int InputManager::GetJoystickAxisCount(int joy) const   { return JoyConnected(joy) ? std::max(0, SDL_GetNumJoystickAxes(m_joys[joy].handle)) : 0; }
int InputManager::GetJoystickButtonCount(int joy) const { return JoyConnected(joy) ? std::max(0, SDL_GetNumJoystickButtons(m_joys[joy].handle)) : 0; }
int InputManager::GetJoystickHatCount(int joy) const    { return JoyConnected(joy) ? std::max(0, SDL_GetNumJoystickHats(m_joys[joy].handle)) : 0; }

float InputManager::GetJoystickAxisRaw(int axis, int joy) const {
    if (!JoyConnected(joy) || axis < 0 || axis >= kMaxJoyAxes) return 0.0f;
    return m_joys[joy].axes[axis];
}

float InputManager::GetJoystickAxis(int axis, int joy) const {
    return ApplyDeadzone(GetJoystickAxisRaw(axis, joy), m_stickDeadzone);
}

uint8_t InputManager::GetJoystickHat(int hat, int joy) const {
    if (!JoyConnected(joy) || hat < 0 || hat >= kMaxJoyHats) return 0;
    return m_joys[joy].hat[hat];
}

bool InputManager::IsJoystickHatDown(int hat, int dirMask, int joy) const {
    const uint8_t m = static_cast<uint8_t>(dirMask);
    return m != 0 && (GetJoystickHat(hat, joy) & m) == m;
}

bool InputManager::IsJoystickHatPressed(int hat, int dirMask, int joy) const {
    if (!JoyConnected(joy) || hat < 0 || hat >= kMaxJoyHats) return false;
    return (m_joys[joy].hatPressed[hat] & dirMask) != 0;
}

bool InputManager::IsJoystickHatReleased(int hat, int dirMask, int joy) const {
    if (!JoyConnected(joy) || hat < 0 || hat >= kMaxJoyHats) return false;
    return (m_joys[joy].hatReleased[hat] & dirMask) != 0;
}

InputVec2 InputManager::GetJoystickBallDelta(int ball, int joy) const {
    if (!JoyConnected(joy) || ball < 0 || ball >= kMaxJoyBalls) return {};
    return m_joys[joy].ball[ball];
}

// ============================================================================
//  Touch
// ============================================================================

void InputManager::HandleFinger(uint32_t type, const SDL_TouchFingerEvent& f) {
    int idx = -1;
    for (int i = 0; i < kMaxTouchPoints; ++i) {
        if (m_touch[i].active && m_touch[i].id == f.fingerID && m_touch[i].device == f.touchID) { idx = i; break; }
    }

    if (type == SDL_EVENT_FINGER_DOWN && idx < 0) {
        // Prefer a slot that doesn't still carry this frame's "released" flag
        for (int i = 0; i < kMaxTouchPoints && idx < 0; ++i) if (!m_touch[i].active && !m_touch[i].released) idx = i;
        for (int i = 0; i < kMaxTouchPoints && idx < 0; ++i) if (!m_touch[i].active) idx = i;
        if (idx < 0) return; // more fingers than slots

        InputTouchPoint& t = m_touch[idx];
        t = InputTouchPoint{};
        t.active   = true;
        t.pressed  = true;
        t.id       = f.fingerID;
        t.device   = f.touchID;
        t.x = t.startX = f.x;
        t.y = t.startY = f.y;
        t.pressure = f.pressure;
        t.downNs   = m_eventNs;
        Push(InputDevice::Touch, InputState::Pressed, TouchNames()[static_cast<size_t>(idx)], f.pressure, idx);
        return;
    }

    if (idx < 0) return;
    InputTouchPoint& t = m_touch[idx];

    if (type == SDL_EVENT_FINGER_UP || type == SDL_EVENT_FINGER_CANCELED) {
        t.active   = false;
        t.released = true;
        t.x = f.x;
        t.y = f.y;
        Push(InputDevice::Touch, InputState::Released, TouchNames()[static_cast<size_t>(idx)], 0.0f, idx,
             SecondsBetween(m_eventNs, t.downNs));
    } else { // motion (or a duplicate down)
        t.x = f.x;
        t.y = f.y;
        t.dx += f.dx;
        t.dy += f.dy;
        t.pressure = f.pressure;
    }
}

int InputManager::GetTouchCount() const {
    if (m_blockMouse) return 0;
    int n = 0;
    for (const InputTouchPoint& t : m_touch) n += t.active ? 1 : 0;
    return n;
}

const InputTouchPoint& InputManager::GetTouchPoint(int slot) const {
    static const InputTouchPoint kEmpty;
    return TouchValid(slot) ? m_touch[slot] : kEmpty;
}

void InputManager::UpdateGestures() {
    m_pinchDelta    = 0.0f;
    m_rotationDelta = 0.0f;
    m_touchPan      = {};

    const InputTouchPoint* a = nullptr;
    const InputTouchPoint* b = nullptr;
    int   count = 0;
    float sx = 0.0f, sy = 0.0f;
    for (const InputTouchPoint& t : m_touch) {
        if (!t.active) continue;
        ++count;
        sx += t.dx;
        sy += t.dy;
        if (!a) a = &t; else if (!b) b = &t;
    }
    if (count > 0) m_touchPan = { sx / static_cast<float>(count), sy / static_cast<float>(count) };

    if (count == 2) {
        const float dx    = b->x - a->x;
        const float dy    = b->y - a->y;
        const float dist  = std::sqrt(dx * dx + dy * dy);
        const float angle = std::atan2(dy, dx);
        if (m_twoFingerValid) {
            m_pinchDelta = dist - m_prevPinchDist;
            float d = angle - m_prevAngle;
            while (d >  kPi) d -= 2.0f * kPi;
            while (d < -kPi) d += 2.0f * kPi;
            m_rotationDelta = d;
        }
        m_prevPinchDist  = dist;
        m_prevAngle      = angle;
        m_twoFingerValid = true;
    } else {
        m_twoFingerValid = false;
    }
}

// ============================================================================
//  Pen
// ============================================================================

void InputManager::SetPenTouch(bool down, bool eraser, float x, float y) {
    m_pen.x = x;
    m_pen.y = y;
    if (down == m_pen.down) return;

    m_pen.down = down;
    if (down) {
        m_pen.eraser  = eraser;
        m_pen.pressed = true;
        m_pen.downNs  = m_eventNs;
        Push(InputDevice::Pen, InputState::Pressed, eraser ? "Pen Eraser" : "Pen Tip", 1.0f);
        TryCapture(InputBinding::PenTouch());
    } else {
        m_pen.released = true;
        Push(InputDevice::Pen, InputState::Released, m_pen.eraser ? "Pen Eraser" : "Pen Tip", 0.0f, -1,
             SecondsBetween(m_eventNs, m_pen.downNs));
    }
}

void InputManager::SetPenButton(int button, bool down) {
    if (button < 0 || button >= kPenButtons) return;
    if (m_pen.buttons[button] == down) return;

    m_pen.buttons[button] = down;
    const char* name = PenButtonNames()[static_cast<size_t>(button)];
    if (down) {
        m_pen.buttonsPressed[button] = true;
        Push(InputDevice::Pen, InputState::Pressed, name, 1.0f);
        TryCapture(InputBinding::PenButton(button));
    } else {
        m_pen.buttonsReleased[button] = true;
        Push(InputDevice::Pen, InputState::Released, name, 0.0f);
    }
}

// ============================================================================
//  Actions
// ============================================================================

InputManager::ActionId InputManager::RegisterAction(std::string_view name) {
    const ActionId existing = FindAction(name);
    if (existing != kInvalidAction) return existing;

    const ActionId id = static_cast<ActionId>(m_actions.size());
    Action a;
    a.name = std::string(name);
    m_actions.push_back(std::move(a));
    m_actionLookup.emplace(std::string(name), id);
    return id;
}

InputManager::ActionId InputManager::FindAction(std::string_view name) const {
    const auto it = m_actionLookup.find(name); // transparent compare: no temporary string
    return it != m_actionLookup.end() ? it->second : kInvalidAction;
}

void InputManager::BindAction(ActionId id, const InputBinding& binding) {
    if (id < m_actions.size()) m_actions[id].bindings.push_back(binding);
}

void InputManager::ClearBindings(ActionId id) {
    if (id < m_actions.size()) m_actions[id].bindings.clear();
}

bool InputManager::RemoveBinding(ActionId id, size_t index) {
    if (id >= m_actions.size() || index >= m_actions[id].bindings.size()) return false;
    auto& b = m_actions[id].bindings;
    b.erase(b.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

const std::vector<InputBinding>& InputManager::GetBindings(ActionId id) const {
    static const std::vector<InputBinding> kEmpty;
    return id < m_actions.size() ? m_actions[id].bindings : kEmpty;
}

const std::string& InputManager::GetActionName(ActionId id) const {
    static const std::string kEmpty;
    return id < m_actions.size() ? m_actions[id].name : kEmpty;
}

uint8_t InputManager::HeldModifierMask() const {
    uint8_t m = 0;
    if (m_keyDown[SDL_SCANCODE_LCTRL]  || m_keyDown[SDL_SCANCODE_RCTRL])  m |= InputMod::Ctrl;
    if (m_keyDown[SDL_SCANCODE_LSHIFT] || m_keyDown[SDL_SCANCODE_RSHIFT]) m |= InputMod::Shift;
    if (m_keyDown[SDL_SCANCODE_LALT]   || m_keyDown[SDL_SCANCODE_RALT])   m |= InputMod::Alt;
    if (m_keyDown[SDL_SCANCODE_LGUI]   || m_keyDown[SDL_SCANCODE_RGUI])   m |= InputMod::Super;
    return m;
}

bool InputManager::ModifiersSatisfied(const InputBinding& b) const {
    if (b.modifiers == 0 && !b.exactMods) return true;
    if (m_blockKeyboard) return false;

    uint8_t required = b.modifiers;
    if (required & InputMod::Shortcut) {
        required = static_cast<uint8_t>(required & ~InputMod::Shortcut);
#if defined(__APPLE__)
        required |= InputMod::Super;
#else
        required |= InputMod::Ctrl;
#endif
    }
    const uint8_t held = HeldModifierMask();
    if ((held & required) != required) return false;
    if (b.exactMods && held != required) return false;
    return true;
}

float InputManager::EvaluateBinding(const InputBinding& b, bool& tapped) const {
    using T = InputBinding::Type;

    if (!ModifiersSatisfied(b)) return 0.0f;
    if (b.requireKey > 0) {
        if (m_blockKeyboard || static_cast<size_t>(b.requireKey) >= kKeyCount || !m_keyDown[b.requireKey]) return 0.0f;
    }

    switch (b.type) {
        case T::Key:
        case T::KeyCode: {
            if (m_blockKeyboard) return 0.0f;
            const int sc = (b.type == T::Key)
                ? b.code
                : static_cast<int>(SDL_GetScancodeFromKey(static_cast<SDL_Keycode>(b.code), nullptr));
            if (sc <= 0 || static_cast<size_t>(sc) >= kKeyCount) return 0.0f;
            if (m_keyDown[sc]) return b.scale;
            if (m_keyPressed[sc] && m_keyReleased[sc]) tapped = true; // pressed+released inside one frame
            return 0.0f;
        }

        case T::MouseButton: {
            if (m_blockMouse || !IsValidMouseButton(b.code)) return 0.0f;
            if (m_mouseDown[b.code]) return b.scale;
            if (m_mousePressed[b.code] && m_mouseReleased[b.code]) tapped = true;
            return 0.0f;
        }

        case T::MouseAxis: {
            if (m_blockMouse) return 0.0f;
            switch (b.code) {
                case 0: return m_mouseDelta.x * b.scale;
                case 1: return m_mouseDelta.y * b.scale;
                case 2: return m_mouseWheel.x * b.scale;
                case 3: return m_mouseWheel.y * b.scale;
                default: return 0.0f;
            }
        }

        case T::GamepadButton:
        case T::GamepadAxis:
        case T::GamepadSensor: {
            if (b.code < 0 || b.slot >= kMaxGamepads) return 0.0f;
            const int first = b.slot >= 0 ? b.slot : 0;
            const int last  = b.slot >= 0 ? b.slot : kMaxGamepads - 1;

            float best = 0.0f; // strongest contribution among matching pads
            for (int p = first; p <= last; ++p) {
                if (!PadConnected(p)) continue;
                const GamepadSlot& g = m_pads[p];
                float v = 0.0f;

                if (b.type == T::GamepadButton) {
                    if (static_cast<size_t>(b.code) >= kPadButtonCount) return 0.0f;
                    if (g.down[b.code]) v = b.scale;
                    else if (g.pressed[b.code] && g.released[b.code]) tapped = true;
                } else if (b.type == T::GamepadAxis) {
                    if (static_cast<size_t>(b.code) >= kPadAxisCount) return 0.0f;
                    const float raw = ApplyDeadzone(g.axes[b.code], AxisDeadzone(b.code));
                    if (b.halfAxis) {
                        const float sign = b.scale < 0.0f ? -1.0f : 1.0f;
                        v = std::max(0.0f, raw * sign) * b.scale;
                    } else {
                        v = raw * b.scale;
                    }
                } else { // sensor
                    if (b.code > 1 || b.aux < 0 || b.aux > 2) return 0.0f;
                    v = g.sensor[b.code][b.aux] * b.scale;
                }
                if (std::fabs(v) > std::fabs(best)) best = v;
            }
            return best;
        }

        case T::JoystickButton:
        case T::JoystickAxis:
        case T::JoystickHat: {
            if (b.code < 0 || b.slot >= kMaxJoysticks) return 0.0f;
            const int first = b.slot >= 0 ? b.slot : 0;
            const int last  = b.slot >= 0 ? b.slot : kMaxJoysticks - 1;

            float best = 0.0f;
            for (int jn = first; jn <= last; ++jn) {
                if (!JoyConnected(jn)) continue;
                const JoystickSlot& j = m_joys[jn];
                float v = 0.0f;

                if (b.type == T::JoystickButton) {
                    if (b.code >= kMaxJoyButtons) return 0.0f;
                    if (j.down[b.code]) v = b.scale;
                    else if (j.pressed[b.code] && j.released[b.code]) tapped = true;
                } else if (b.type == T::JoystickAxis) {
                    if (b.code >= kMaxJoyAxes) return 0.0f;
                    const float raw = ApplyDeadzone(j.axes[b.code], m_stickDeadzone);
                    if (b.halfAxis) {
                        const float sign = b.scale < 0.0f ? -1.0f : 1.0f;
                        v = std::max(0.0f, raw * sign) * b.scale;
                    } else {
                        v = raw * b.scale;
                    }
                } else { // hat
                    if (b.code >= kMaxJoyHats || b.aux == 0) return 0.0f;
                    const uint8_t mask = static_cast<uint8_t>(b.aux);
                    if ((j.hat[b.code] & mask) == mask) v = b.scale;
                    else if ((j.hatPressed[b.code] & mask) && (j.hatReleased[b.code] & mask)) tapped = true;
                }
                if (std::fabs(v) > std::fabs(best)) best = v;
            }
            return best;
        }

        case T::Touch: {
            if (m_blockMouse || !TouchValid(b.code)) return 0.0f;
            const InputTouchPoint& t = m_touch[b.code];
            if (t.active) return b.scale;
            if (t.pressed && t.released) tapped = true;
            return 0.0f;
        }

        case T::PenTouch: {
            if (m_blockMouse) return 0.0f;
            if (m_pen.down) return b.scale;
            if (m_pen.pressed && m_pen.released) tapped = true;
            return 0.0f;
        }

        case T::PenButton: {
            if (m_blockMouse || b.code < 0 || b.code >= kPenButtons) return 0.0f;
            if (m_pen.buttons[b.code]) return b.scale;
            if (m_pen.buttonsPressed[b.code] && m_pen.buttonsReleased[b.code]) tapped = true;
            return 0.0f;
        }

        case T::PenAxis: {
            if (m_blockMouse || b.code < 0 || static_cast<size_t>(b.code) >= kPenAxisCount) return 0.0f;
            return m_pen.inProximity ? m_pen.axes[b.code] * b.scale : 0.0f;
        }
    }
    return 0.0f;
}

void InputManager::UpdateActions() {
    const uint64_t windowNs = static_cast<uint64_t>(static_cast<double>(m_doubleTapWindow) * 1e9);

    for (Action& a : m_actions) {
        const bool wasDown = a.down;

        float sum    = 0.0f;
        bool  tapped = false;
        for (const InputBinding& b : a.bindings) sum += EvaluateBinding(b, tapped);

        a.rawValue = sum;
        a.value    = std::clamp(sum, -1.0f, 1.0f);
        a.down     = std::fabs(a.value) >= m_pressThreshold;
        a.pressed  = a.down && !wasDown;
        a.released = !a.down && wasDown;

        // A very fast tap (down+up between two EndFrame calls) must not be lost.
        const bool pureTap = tapped && !a.down && !wasDown;
        if (pureTap) {
            a.pressed  = true;
            a.released = true;
        }

        // ---- timing ----
        a.doubleTapped = false;
        a.prevHeldTime = a.heldTime;

        if (a.pressed) {
            a.doubleTapped = (a.lastPressNs != 0) && (m_nowNs - a.lastPressNs <= windowNs);
            a.lastPressNs  = a.doubleTapped ? 0 : m_nowNs; // third tap starts a new sequence
            a.pressNs      = m_nowNs;
        }

        if (a.released) {
            a.lastHeldDuration = pureTap ? 0.0f : SecondsBetween(m_nowNs, a.pressNs);
        }

        a.heldTime = a.down ? SecondsBetween(m_nowNs, a.pressNs) : 0.0f;
    }
}

// ============================================================================
//  Binding description (for settings UI)
// ============================================================================

std::string InputManager::DescribeBinding(const InputBinding& b) {
    using T = InputBinding::Type;

    std::string prefix;
    if (b.modifiers & InputMod::Shortcut) {
#if defined(__APPLE__)
        prefix += "Cmd+";
#else
        prefix += "Ctrl+";
#endif
    }
    if (b.modifiers & InputMod::Ctrl)  prefix += "Ctrl+";
    if (b.modifiers & InputMod::Shift) prefix += "Shift+";
    if (b.modifiers & InputMod::Alt)   prefix += "Alt+";
    if (b.modifiers & InputMod::Super) prefix += "Super+";
    if (b.requireKey > 0) {
        prefix += SDL_GetScancodeName(static_cast<SDL_Scancode>(b.requireKey));
        prefix += "+";
    }

    std::string base;
    switch (b.type) {
        case T::Key:
            base = SDL_GetScancodeName(static_cast<SDL_Scancode>(b.code));
            break;
        case T::KeyCode:
            base = SDL_GetKeyName(static_cast<SDL_Keycode>(b.code));
            break;
        case T::MouseButton:
            base = IsValidMouseButton(b.code) ? kMouseNames[b.code] : "Mouse";
            break;
        case T::MouseAxis:
            base = (b.code >= 0 && b.code < 4) ? kMouseAxisNames[b.code] : "Mouse Axis";
            break;
        case T::GamepadButton: {
            const char* n = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(b.code));
            base = n ? n : "Gamepad Button";
            break;
        }
        case T::GamepadAxis: {
            const char* n = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(b.code));
            base = n ? n : "Gamepad Axis";
            if (b.halfAxis) base += (b.scale < 0.0f ? "-" : "+");
            break;
        }
        case T::GamepadSensor:
            base = std::string(b.code == 1 ? "Gyro " : "Accel ") + "xyz"[std::clamp(b.aux, 0, 2)];
            break;
        case T::JoystickButton:
            base = "Joystick Button " + std::to_string(b.code);
            break;
        case T::JoystickAxis:
            base = "Joystick Axis " + std::to_string(b.code);
            if (b.halfAxis) base += (b.scale < 0.0f ? "-" : "+");
            break;
        case T::JoystickHat: {
            const char* dirs[] = { "Up", "Right", "Down", "Left" };
            base = "Hat " + std::to_string(b.code);
            for (int d = 0; d < 4; ++d) {
                if (b.aux & (1 << d)) base += std::string(" ") + dirs[d];
            }
            break;
        }
        case T::Touch:
            base = "Touch Finger " + std::to_string(b.code);
            break;
        case T::PenTouch:
            base = "Pen Tip";
            break;
        case T::PenButton:
            base = "Pen Button " + std::to_string(b.code);
            break;
        case T::PenAxis:
            base = "Pen Axis " + std::to_string(b.code);
            break;
    }
    return prefix + base;
}

// ============================================================================
//  Rebinding
// ============================================================================

void InputManager::TryCapture(const InputBinding& b) {
    if (!m_capturing) return;
    m_captured       = b;
    m_capturePending = true;
    m_capturing      = false;
}

bool InputManager::PollCapture(InputBinding& out) {
    if (!m_capturePending) return false;
    out              = m_captured;
    m_capturePending = false;
    return true;
}

// ============================================================================
//  Held entries for the event list
// ============================================================================

void InputManager::AppendHeldInputs() {
    if (m_keyDown.any()) {
        for (size_t i = 0; i < kKeyCount; ++i) {
            if (m_keyDown[i] && !m_keyPressed[i]) {
                Push(InputDevice::Keyboard, InputState::Held, SDL_GetScancodeName(static_cast<SDL_Scancode>(i)),
                     1.0f, -1, SecondsSince(m_keyDownNs[i]));
            }
        }
    }

    if (m_mouseDown.any()) {
        for (int i = 1; i < kMouseButtonCount; ++i) {
            if (m_mouseDown[i] && !m_mousePressed[i]) {
                Push(InputDevice::Mouse, InputState::Held, kMouseNames[i], 1.0f, -1, SecondsSince(m_mouseDownNs[i]));
            }
        }
    }

    for (int p = 0; p < kMaxGamepads; ++p) {
        const GamepadSlot& g = m_pads[p];
        if (!g.handle) continue;

        if (g.down.any()) {
            for (size_t i = 0; i < kPadButtonCount; ++i) {
                if (g.down[i] && !g.pressed[i]) {
                    const char* n = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(i));
                    Push(InputDevice::Gamepad, InputState::Held, n ? n : "Gamepad Button", 1.0f, p, SecondsSince(g.downNs[i]));
                }
            }
        }
        if (g.axisActive.any()) {
            for (size_t i = 0; i < kPadAxisCount; ++i) {
                if (g.axisActive[i] && !g.axisPressed[i]) {
                    const char* n = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(i));
                    Push(InputDevice::Gamepad, InputState::Held, n ? n : "Gamepad Axis",
                         GetGamepadAxis(static_cast<SDL_GamepadAxis>(i), p), p);
                }
            }
        }
    }

    for (int jn = 0; jn < kMaxJoysticks; ++jn) {
        const JoystickSlot& j = m_joys[jn];
        if (!j.handle) continue;

        if (j.down.any()) {
            for (int i = 0; i < kMaxJoyButtons; ++i) {
                if (j.down[i] && !j.pressed[i]) {
                    Push(InputDevice::Joystick, InputState::Held, JoyButtonNames()[static_cast<size_t>(i)], 1.0f, jn,
                         SecondsSince(j.downNs[i]));
                }
            }
        }
        for (int h = 0; h < kMaxJoyHats; ++h) {
            const uint8_t held = static_cast<uint8_t>(j.hat[h] & ~j.hatPressed[h]);
            if (!held) continue;
            for (int d = 0; d < 4; ++d) {
                if (held & (1 << d)) {
                    Push(InputDevice::Joystick, InputState::Held, HatNames()[static_cast<size_t>(h * 4 + d)], 1.0f, jn);
                }
            }
        }
    }

    for (int i = 0; i < kMaxTouchPoints; ++i) {
        const InputTouchPoint& t = m_touch[i];
        if (t.active && !t.pressed) {
            Push(InputDevice::Touch, InputState::Held, TouchNames()[static_cast<size_t>(i)], t.pressure, i,
                 SecondsSince(t.downNs));
        }
    }

    if (m_pen.down && !m_pen.pressed) {
        Push(InputDevice::Pen, InputState::Held, m_pen.eraser ? "Pen Eraser" : "Pen Tip",
             m_pen.axes[SDL_PEN_AXIS_PRESSURE], -1, SecondsSince(m_pen.downNs));
    }
    if (m_pen.buttons.any()) {
        for (int i = 0; i < kPenButtons; ++i) {
            if (m_pen.buttons[i] && !m_pen.buttonsPressed[i]) {
                Push(InputDevice::Pen, InputState::Held, PenButtonNames()[static_cast<size_t>(i)], 1.0f);
            }
        }
    }
}