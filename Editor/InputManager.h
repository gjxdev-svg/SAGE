#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <bitset>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// ============================================================================
//  SAGE InputManager  (requires SDL 3.2 or newer)
//
//  Frame flow:
//      input.BeginFrame();
//      while (SDL_PollEvent(&e)) input.ProcessEvent(e);
//      input.EndFrame();
//
//  Window / mouse capture (handled entirely inside the manager):
//      input.AttachWindow(window);   // confines the (visible) mouse to the window
//      Escape        -> releases the mouse so it can leave the window
//      Left click    -> captures it again (the click itself is swallowed)
//      Alt-tab       -> released on focus loss, restored on focus gain
//      Query with IsMouseCaptured(), or turn it all off with SetAutoMouseCapture(false).
//
//  Supported devices
//      Keyboard (scancodes + layout-aware keycodes, any number of keys at once)
//      Mouse (buttons, position, delta, wheel, relative mode)
//      Gamepad (buttons, sticks, triggers, touchpad, gyro/accel, rumble, LED)
//      Joystick (raw joysticks / HOTAS / wheels / pedals: axes, buttons, hats, balls)
//      Touch (multi-touch fingers, pinch / rotate / pan)
//      Pen (tip, eraser, buttons, pressure, tilt, rotation, distance, ...)
//
//  Three ways to read input
//      1. Direct polling   : IsKeyDown / IsMouseWheelUp / GetJoystickAxis ...
//      2. Action mapping   : named, rebindable actions with hold/tap/double-tap
//      3. Event list       : GetActiveInputs() (Pressed / Held / Released + duration)
//
//  Not thread-safe: use from the thread that pumps SDL events.
// ============================================================================

enum class InputDevice : uint8_t { Keyboard, Mouse, Gamepad, Joystick, Touch, Pen };

enum class InputState : uint8_t {
    Pressed,   // Triggered once on initial press
    Held,      // Reported every frame while down (duration = seconds held so far)
    Released   // Triggered once when let go (duration = how long it was held)
};

struct InputVec2 { float x = 0.0f; float y = 0.0f; };
struct InputVec3 { float x = 0.0f; float y = 0.0f; float z = 0.0f; };

struct InputInfo {
    InputDevice device;
    InputState  state;
    const char* name;           // static / SDL-owned string, never allocated per frame
    float       value    = 0.0f; // 1 for buttons, -1..1 sticks, 0..1 triggers/pressure
    int         slot     = -1;   // gamepad / joystick / touch-finger slot, -1 otherwise
    float       duration = 0.0f; // seconds held (Held / Released)
};

// Modifier flags for bindings. "Shortcut" = Cmd on macOS, Ctrl everywhere else.
namespace InputMod {
    constexpr uint8_t None     = 0;
    constexpr uint8_t Ctrl     = 1;
    constexpr uint8_t Shift    = 2;
    constexpr uint8_t Alt      = 4;
    constexpr uint8_t Super    = 8;   // Win / Cmd key
    constexpr uint8_t Shortcut = 16;
}

enum class MouseAxisId : uint8_t { DeltaX, DeltaY, WheelX, WheelY };

struct InputTouchPoint {
    bool          active = false;
    bool          pressed = false;   // went down this frame
    bool          released = false;  // lifted this frame
    SDL_FingerID  id = 0;
    SDL_TouchID   device = 0;
    float x = 0, y = 0;              // normalized 0..1 of the window
    float dx = 0, dy = 0;            // movement this frame
    float startX = 0, startY = 0;    // where the finger first landed
    float pressure = 0;
    uint64_t downNs = 0;
};

struct InputTouchpadFinger { bool down = false; float x = 0, y = 0, pressure = 0; };

// One physical input feeding an action.
//   scale      : signed contribution, e.g. Key(A,-1) + Key(D,+1) + GamepadAxis(LEFTX)
//   halfAxis   : analog axis acts like a button in the direction of sign(scale)
//   modifiers  : required modifier flags (InputMod::*), e.g. Ctrl+S
//   exactMods  : no OTHER modifiers may be held (so Ctrl+S != Ctrl+Shift+S)
//   requireKey : an extra key that must also be held (arbitrary 2-key chords)
//   slot       : device slot (gamepad / joystick), -1 = any connected device
struct InputBinding {
    enum class Type : uint8_t {
        Key, KeyCode,
        MouseButton, MouseAxis,
        GamepadButton, GamepadAxis, GamepadSensor,
        JoystickButton, JoystickAxis, JoystickHat,
        Touch,
        PenTouch, PenButton, PenAxis
    };

    Type    type       = Type::Key;
    int     code       = 0;
    int     aux        = 0;      // hat direction mask / sensor component
    float   scale      = 1.0f;
    int     slot       = -1;
    bool    halfAxis   = false;
    uint8_t modifiers  = 0;
    bool    exactMods  = false;
    int     requireKey = 0;      // SDL_Scancode, 0 = none

    // ---- Keyboard ----
    static InputBinding Key(SDL_Scancode sc, float scale = 1.0f) {
        InputBinding b; b.type = Type::Key; b.code = static_cast<int>(sc); b.scale = scale; return b;
    }
    // Layout-aware (follows what is printed on the key, e.g. AZERTY users)
    static InputBinding KeyCode(SDL_Keycode kc, float scale = 1.0f) {
        InputBinding b; b.type = Type::KeyCode; b.code = static_cast<int>(kc); b.scale = scale; return b;
    }
    // ---- Mouse ----
    static InputBinding MouseButton(int button, float scale = 1.0f) {
        InputBinding b; b.type = Type::MouseButton; b.code = button; b.scale = scale; return b;
    }
    // Motion / wheel. Use GetActionRawValue() for these (the normal value is clamped to -1..1).
    static InputBinding MouseAxis(MouseAxisId axis, float scale = 1.0f) {
        InputBinding b; b.type = Type::MouseAxis; b.code = static_cast<int>(axis); b.scale = scale; return b;
    }
    // ---- Gamepad ----
    static InputBinding GamepadButton(SDL_GamepadButton btn, float scale = 1.0f, int pad = -1) {
        InputBinding b; b.type = Type::GamepadButton; b.code = static_cast<int>(btn); b.scale = scale; b.slot = pad; return b;
    }
    static InputBinding GamepadAxis(SDL_GamepadAxis axis, float scale = 1.0f, int pad = -1, bool half = false) {
        InputBinding b; b.type = Type::GamepadAxis; b.code = static_cast<int>(axis); b.scale = scale; b.slot = pad; b.halfAxis = half; return b;
    }
    // component 0..2 (x,y,z). Needs SetGamepadSensorEnabled(). Use scale to normalize (gyro rad/s, accel m/s^2).
    static InputBinding GamepadSensor(bool gyro, int component, float scale = 1.0f, int pad = -1) {
        InputBinding b; b.type = Type::GamepadSensor; b.code = gyro ? 1 : 0; b.aux = component; b.scale = scale; b.slot = pad; return b;
    }
    // ---- Raw joystick ----
    static InputBinding JoystickButton(int button, float scale = 1.0f, int joy = -1) {
        InputBinding b; b.type = Type::JoystickButton; b.code = button; b.scale = scale; b.slot = joy; return b;
    }
    static InputBinding JoystickAxis(int axis, float scale = 1.0f, int joy = -1, bool half = false) {
        InputBinding b; b.type = Type::JoystickAxis; b.code = axis; b.scale = scale; b.slot = joy; b.halfAxis = half; return b;
    }
    // dirMask: SDL_HAT_UP / RIGHT / DOWN / LEFT (can be OR'd, e.g. SDL_HAT_UP | SDL_HAT_RIGHT)
    static InputBinding JoystickHat(int hat, int dirMask, float scale = 1.0f, int joy = -1) {
        InputBinding b; b.type = Type::JoystickHat; b.code = hat; b.aux = dirMask; b.scale = scale; b.slot = joy; return b;
    }
    // ---- Touch (slot = finger slot 0..9, stable for the life of the finger) ----
    static InputBinding Touch(int fingerSlot, float scale = 1.0f) {
        InputBinding b; b.type = Type::Touch; b.code = fingerSlot; b.scale = scale; return b;
    }
    // ---- Pen ----
    static InputBinding PenTouch(float scale = 1.0f) {
        InputBinding b; b.type = Type::PenTouch; b.scale = scale; return b;
    }
    static InputBinding PenButton(int button, float scale = 1.0f) {
        InputBinding b; b.type = Type::PenButton; b.code = button; b.scale = scale; return b;
    }
    static InputBinding PenAxis(SDL_PenAxis axis, float scale = 1.0f) {
        InputBinding b; b.type = Type::PenAxis; b.code = static_cast<int>(axis); b.scale = scale; return b;
    }

    // ---- Chaining helpers ----
    // Key(S).With(InputMod::Shortcut, true)  => Ctrl/Cmd+S only
    InputBinding With(uint8_t mods, bool exact = false) const {
        InputBinding b = *this; b.modifiers |= mods; b.exactMods = b.exactMods || exact; return b;
    }
    // Key(Q).WithKey(SDL_SCANCODE_E) => Q only counts while E is also held
    InputBinding WithKey(SDL_Scancode sc) const {
        InputBinding b = *this; b.requireKey = static_cast<int>(sc); return b;
    }
};

class InputManager {
public:
    static constexpr int kMaxGamepads      = 4;
    static constexpr int kMaxJoysticks     = 4;
    static constexpr int kMaxTouchPoints   = 10;
    static constexpr int kMouseButtonCount = 6;   // indices 1..5 valid (SDL_BUTTON_LEFT..X2)
    static constexpr int kMaxJoyAxes       = 16;
    static constexpr int kMaxJoyButtons    = 64;
    static constexpr int kMaxJoyHats       = 4;
    static constexpr int kMaxJoyBalls      = 2;
    static constexpr int kPadTouchpads     = 2;
    static constexpr int kPadFingers       = 2;
    static constexpr int kPenButtons       = 8;

    using ActionId = uint32_t;
    static constexpr ActionId kInvalidAction = 0xFFFFFFFFu;

    InputManager();
    ~InputManager();
    InputManager(const InputManager&) = delete;
    InputManager& operator=(const InputManager&) = delete;

    // ---- Frame -------------------------------------------------------------
    void BeginFrame();
    void ProcessEvent(const SDL_Event& event);
    void EndFrame();

    bool ShouldQuit() const { return m_shouldQuit; }

    // ---- Window / mouse capture ---------------------------------------------
    // Give the manager the window once. With captureMouse the mouse is confined to the window
    // right away (the cursor stays visible). From then on the manager handles it by itself:
    //   Escape      -> releases the mouse (it can leave the window)
    //   Left click  -> captures it again (the click is not reported as a press)
    //   Focus lost  -> released, focus gained -> captured again if it was before
    // The window must outlive its attachment (call DetachWindow before destroying it if the
    // manager lives longer than the window).
    void AttachWindow(SDL_Window* window, bool captureMouse = true);
    void DetachWindow();
    void SetMouseCaptured(bool captured);
    bool IsMouseCaptured() const;
    void SetAutoMouseCapture(bool enable) { m_autoCapture = enable; }   // false = Escape/click do nothing special
    bool IsAutoMouseCapture() const       { return m_autoCapture; }

    // Edge wrapping (like Snake without walls): while the mouse is captured, pushing the cursor
    // against a window edge puts it on the opposite edge and it keeps moving. GetMouseDelta()
    // stays continuous across the wrap (no jump). Off when the mouse is released with Escape.
    void SetMouseWrap(bool enable)        { m_wrapMouse = enable; }
    bool IsMouseWrapEnabled() const       { return m_wrapMouse; }
    bool IsMouseWrapped() const           { return !m_blockMouse && m_mouseWrapped; }   // wrapped this frame

    // ---- Event list (editor console / debugging) ---------------------------
    // Pressed/Released are always recorded (nearly free); Held entries only if enabled.
    const std::vector<InputInfo>& GetActiveInputs() const { return m_activeInputs; }
    void SetCollectHeldInputs(bool enable) { m_collectHeld = enable; }

    // ---- Editor integration ------------------------------------------------
    // Hook to ImGui WantCaptureKeyboard / WantCaptureMouse. State is still tracked;
    // queries just report nothing. "Mouse" blocks all pointer devices (mouse, touch, pen).
    void SetBlockKeyboard(bool block) { m_blockKeyboard = block; }
    void SetBlockMouse(bool block)    { m_blockMouse = block; }
    bool IsKeyboardBlocked() const    { return m_blockKeyboard; }
    bool IsMouseBlocked() const       { return m_blockMouse; }

    // ========================================================================
    //  Keyboard
    // ========================================================================
    bool IsKeyDown(SDL_Scancode k) const     { return !m_blockKeyboard && Test(m_keyDown, static_cast<int>(k)); }
    bool IsKeyPressed(SDL_Scancode k) const  { return !m_blockKeyboard && Test(m_keyPressed, static_cast<int>(k)); }
    bool IsKeyReleased(SDL_Scancode k) const { return !m_blockKeyboard && Test(m_keyReleased, static_cast<int>(k)); }
    // Seconds the key has been held (0 if not down)
    float GetKeyHeldTime(SDL_Scancode k) const { return IsKeyDown(k) ? SecondsSince(m_keyDownNs[static_cast<size_t>(k)]) : 0.0f; }

    // Layout-aware variants (SDLK_a etc.)
    bool IsKeyCodeDown(SDL_Keycode kc) const     { return IsKeyDown(SDL_GetScancodeFromKey(kc, nullptr)); }
    bool IsKeyCodePressed(SDL_Keycode kc) const  { return IsKeyPressed(SDL_GetScancodeFromKey(kc, nullptr)); }
    bool IsKeyCodeReleased(SDL_Keycode kc) const { return IsKeyReleased(SDL_GetScancodeFromKey(kc, nullptr)); }

    // Multiple keys at once
    bool   AnyKeyDown() const        { return !m_blockKeyboard && m_keyDown.any(); }
    bool   AnyKeyPressed() const     { return !m_blockKeyboard && m_keyPressed.any(); }
    size_t GetDownKeyCount() const   { return m_blockKeyboard ? 0 : m_keyDown.count(); }
    void   GetDownKeys(std::vector<SDL_Scancode>& out) const;     // appends every key currently down
    void   GetPressedKeys(std::vector<SDL_Scancode>& out) const;  // keys pressed this frame

    bool IsShiftDown() const { return IsKeyDown(SDL_SCANCODE_LSHIFT) || IsKeyDown(SDL_SCANCODE_RSHIFT); }
    bool IsCtrlDown()  const { return IsKeyDown(SDL_SCANCODE_LCTRL)  || IsKeyDown(SDL_SCANCODE_RCTRL); }
    bool IsAltDown()   const { return IsKeyDown(SDL_SCANCODE_LALT)   || IsKeyDown(SDL_SCANCODE_RALT); }
    bool IsSuperDown() const { return IsKeyDown(SDL_SCANCODE_LGUI)   || IsKeyDown(SDL_SCANCODE_RGUI); }
    bool IsShortcutDown() const {
#if defined(__APPLE__)
        return IsSuperDown();
#else
        return IsCtrlDown();
#endif
    }

    // Text input (editor fields, console, chat)
    void StartTextInput(SDL_Window* window) { SDL_StartTextInput(window); }
    void StopTextInput(SDL_Window* window)  { SDL_StopTextInput(window); }
    const std::string& GetTextInput() const { return m_textInput; }   // UTF-8, this frame only

    // ========================================================================
    //  Mouse   (button: SDL_BUTTON_LEFT / MIDDLE / RIGHT / X1 / X2)
    // ========================================================================
    bool  IsMouseDown(int b) const       { return !m_blockMouse && Test(m_mouseDown, b); }
    bool  IsMousePressed(int b) const    { return !m_blockMouse && Test(m_mousePressed, b); }
    bool  IsMouseReleased(int b) const   { return !m_blockMouse && Test(m_mouseReleased, b); }
    float GetMouseHeldTime(int b) const  { return IsMouseDown(b) ? SecondsSince(m_mouseDownNs[b]) : 0.0f; }
    bool  IsMouseDoubleClicked(int b) const { return IsMousePressed(b) && m_mouseClicks[b] >= 2; }
    int   GetMouseClickCount(int b) const { return (!m_blockMouse && IsValidMouseButton(b)) ? m_mouseClicks[b] : 0; }

    InputVec2 GetMousePosition() const { return m_mousePos; }
    InputVec2 GetMouseDelta() const    { return m_blockMouse ? InputVec2{} : m_mouseDelta; }
    InputVec2 GetMouseWheel() const    { return m_blockMouse ? InputVec2{} : m_mouseWheel; }

    // Wheel ticks this frame (true on any frame the wheel moved in that direction).
    // Works for notched wheels and for smooth trackpads (fractional values).
    bool IsMouseWheelUp() const    { return !m_blockMouse && m_mouseWheel.y > 0.0f; }   // scrolled away from the user
    bool IsMouseWheelDown() const  { return !m_blockMouse && m_mouseWheel.y < 0.0f; }
    bool IsMouseWheelRight() const { return !m_blockMouse && m_mouseWheel.x > 0.0f; }
    bool IsMouseWheelLeft() const  { return !m_blockMouse && m_mouseWheel.x < 0.0f; }
    bool IsMouseWheelMoved() const { return IsMouseWheelUp() || IsMouseWheelDown() || IsMouseWheelLeft() || IsMouseWheelRight(); }

    bool SetRelativeMouseMode(SDL_Window* window, bool enabled) { return SDL_SetWindowRelativeMouseMode(window, enabled); }

    // ========================================================================
    //  Gamepad (slots 0..3 in connection order)
    // ========================================================================
    int         GetGamepadCount() const;
    bool        IsGamepadConnected(int pad) const { return PadConnected(pad); }
    const char* GetGamepadName(int pad) const;
    const char* GetGamepadTypeName(int pad) const;   // "ps5", "xbox360", "switchpro", ...
    int         GetGamepadBatteryPercent(int pad) const; // -1 if unknown / wired

    bool  IsGamepadButtonDown(SDL_GamepadButton b, int pad = 0) const     { return PadConnected(pad) && Test(m_pads[pad].down, static_cast<int>(b)); }
    bool  IsGamepadButtonPressed(SDL_GamepadButton b, int pad = 0) const  { return PadConnected(pad) && Test(m_pads[pad].pressed, static_cast<int>(b)); }
    bool  IsGamepadButtonReleased(SDL_GamepadButton b, int pad = 0) const { return PadConnected(pad) && Test(m_pads[pad].released, static_cast<int>(b)); }
    float GetGamepadButtonHeldTime(SDL_GamepadButton b, int pad = 0) const {
        return IsGamepadButtonDown(b, pad) ? SecondsSince(m_pads[pad].downNs[static_cast<size_t>(b)]) : 0.0f;
    }

    float     GetGamepadAxis(SDL_GamepadAxis axis, int pad = 0) const;  // deadzone + rescale applied
    float     GetGamepadTrigger(bool left, int pad = 0) const { return GetGamepadAxis(left ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, pad); }
    InputVec2 GetGamepadStick(bool leftStick, int pad = 0) const;       // radial deadzone, +Y = down (SDL)

    // Motion sensors (off by default, they generate a lot of events)
    bool      GamepadHasSensor(int pad, SDL_SensorType type) const;
    bool      SetGamepadSensorEnabled(int pad, SDL_SensorType type, bool enabled);
    InputVec3 GetGamepadAccel(int pad = 0) const;   // m/s^2
    InputVec3 GetGamepadGyro(int pad = 0) const;    // rad/s

    // Touchpad (PS4/PS5 pads)
    int                 GetGamepadTouchpadCount(int pad) const;
    InputTouchpadFinger GetGamepadTouchpadFinger(int pad, int touchpad = 0, int finger = 0) const;

    // Output
    bool RumbleGamepad(int pad, float low, float high, uint32_t durationMs);
    bool RumbleGamepadTriggers(int pad, float left, float right, uint32_t durationMs);
    bool SetGamepadLED(int pad, uint8_t r, uint8_t g, uint8_t b);

    // ========================================================================
    //  Raw joysticks (flight sticks, HOTAS, wheels, pedals, arcade sticks, odd devices)
    //  Devices SDL recognizes as gamepads are NOT listed here (use the gamepad API).
    //  Note: SDL can't know a throttle's resting position; axes start at the device's
    //  current value on connect and are reported as-is (-1..1).
    // ========================================================================
    int         GetJoystickCount() const;
    bool        IsJoystickConnected(int joy) const { return JoyConnected(joy); }
    const char* GetJoystickName(int joy) const;
    int         GetJoystickAxisCount(int joy) const;
    int         GetJoystickButtonCount(int joy) const;
    int         GetJoystickHatCount(int joy) const;

    bool  IsJoystickButtonDown(int button, int joy = 0) const     { return JoyConnected(joy) && Test(m_joys[joy].down, button); }
    bool  IsJoystickButtonPressed(int button, int joy = 0) const  { return JoyConnected(joy) && Test(m_joys[joy].pressed, button); }
    bool  IsJoystickButtonReleased(int button, int joy = 0) const { return JoyConnected(joy) && Test(m_joys[joy].released, button); }
    float GetJoystickButtonHeldTime(int button, int joy = 0) const {
        return IsJoystickButtonDown(button, joy) ? SecondsSince(m_joys[joy].downNs[button]) : 0.0f;
    }

    float GetJoystickAxis(int axis, int joy = 0) const;      // deadzone + rescale applied
    float GetJoystickAxisRaw(int axis, int joy = 0) const;   // -1..1 untouched

    // Hat = d-pad / POV. Returns SDL_HAT_* bitmask (0 = centered)
    uint8_t GetJoystickHat(int hat, int joy = 0) const;
    bool    IsJoystickHatDown(int hat, int dirMask, int joy = 0) const;
    bool    IsJoystickHatPressed(int hat, int dirMask, int joy = 0) const;
    bool    IsJoystickHatReleased(int hat, int dirMask, int joy = 0) const;

    InputVec2 GetJoystickBallDelta(int ball, int joy = 0) const; // trackballs, this frame

    // ========================================================================
    //  Touch
    // ========================================================================
    int  GetTouchCount() const;                                   // fingers currently down
    const std::array<InputTouchPoint, kMaxTouchPoints>& GetTouchPoints() const { return m_touch; }
    const InputTouchPoint& GetTouchPoint(int slot) const;         // check .active
    bool  IsTouchDown(int slot) const     { return !m_blockMouse && TouchValid(slot) && m_touch[slot].active; }
    bool  IsTouchPressed(int slot) const  { return !m_blockMouse && TouchValid(slot) && m_touch[slot].pressed; }
    bool  IsTouchReleased(int slot) const { return !m_blockMouse && TouchValid(slot) && m_touch[slot].released; }
    float GetTouchHeldTime(int slot) const { return IsTouchDown(slot) ? SecondsSince(m_touch[slot].downNs) : 0.0f; }

    // Two-finger gestures (normalized window units / radians), valid for this frame
    float     GetPinchDelta() const    { return m_blockMouse ? 0.0f : m_pinchDelta; }    // >0 = fingers spreading
    float     GetRotationDelta() const { return m_blockMouse ? 0.0f : m_rotationDelta; }
    InputVec2 GetTouchPan() const      { return m_blockMouse ? InputVec2{} : m_touchPan; } // avg finger movement

    // ========================================================================
    //  Pen / stylus / drawing tablet
    // ========================================================================
    bool  IsPenInProximity() const { return m_pen.inProximity; }
    bool  IsPenDown() const        { return !m_blockMouse && m_pen.down; }
    bool  IsPenPressed() const     { return !m_blockMouse && m_pen.pressed; }
    bool  IsPenReleased() const    { return !m_blockMouse && m_pen.released; }
    bool  IsPenEraser() const      { return m_pen.eraser; }
    float GetPenHeldTime() const   { return IsPenDown() ? SecondsSince(m_pen.downNs) : 0.0f; }
    InputVec2 GetPenPosition() const { return { m_pen.x, m_pen.y }; }
    // Pressure, tilt, distance, rotation, slider, tangential pressure
    float GetPenAxis(SDL_PenAxis axis) const {
        const int a = static_cast<int>(axis);
        return (a >= 0 && static_cast<size_t>(a) < kPenAxisCount) ? m_pen.axes[a] : 0.0f;
    }
    bool  IsPenButtonDown(int b) const     { return !m_blockMouse && Test(m_pen.buttons, b); }
    bool  IsPenButtonPressed(int b) const  { return !m_blockMouse && Test(m_pen.buttonsPressed, b); }
    bool  IsPenButtonReleased(int b) const { return !m_blockMouse && Test(m_pen.buttonsReleased, b); }

    // ========================================================================
    //  Tuning
    // ========================================================================
    void SetStickDeadzone(float dz)   { m_stickDeadzone   = Clamp(dz, 0.95f); }
    void SetTriggerDeadzone(float dz) { m_triggerDeadzone = Clamp(dz, 0.95f); }
    void SetPressThreshold(float t)   { m_pressThreshold  = Clamp(t, 1.0f); }   // analog -> digital
    void SetDoubleTapWindow(float s)  { m_doubleTapWindow = s < 0.0f ? 0.0f : s; }

    // ========================================================================
    //  Action mapping
    // ========================================================================
    ActionId RegisterAction(std::string_view name);   // returns existing id if already registered
    ActionId FindAction(std::string_view name) const; // kInvalidAction if unknown

    void BindAction(ActionId id, const InputBinding& binding);
    void ClearBindings(ActionId id);
    bool RemoveBinding(ActionId id, size_t index);
    const std::vector<InputBinding>& GetBindings(ActionId id) const;
    const std::string& GetActionName(ActionId id) const;
    size_t GetActionCount() const { return m_actions.size(); }

    // Values
    float GetActionValue(ActionId id) const    { return id < m_actions.size() ? m_actions[id].value : 0.0f; }    // clamped -1..1
    float GetActionRawValue(ActionId id) const { return id < m_actions.size() ? m_actions[id].rawValue : 0.0f; } // unclamped (mouse delta, gyro)

    // States
    bool IsActionDown(ActionId id) const      { return id < m_actions.size() && m_actions[id].down; }
    bool IsActionPressed(ActionId id) const   { return id < m_actions.size() && m_actions[id].pressed; }
    bool IsActionReleased(ActionId id) const  { return id < m_actions.size() && m_actions[id].released; }

    // Timing: hold / tap / double tap
    float GetActionHeldTime(ActionId id) const { return id < m_actions.size() ? m_actions[id].heldTime : 0.0f; }
    // Down for at least `seconds` (true every frame once reached)
    bool  IsActionHeldFor(ActionId id, float seconds) const {
        return id < m_actions.size() && m_actions[id].down && m_actions[id].heldTime >= seconds;
    }
    // True for exactly ONE frame, the moment the hold time is reached (charge attacks, "hold to confirm")
    bool  IsActionHoldTriggered(ActionId id, float seconds) const {
        return id < m_actions.size() && m_actions[id].down &&
               m_actions[id].heldTime >= seconds && m_actions[id].prevHeldTime < seconds;
    }
    // Released quickly: true on the release frame if the press lasted <= maxSeconds
    bool  IsActionTapped(ActionId id, float maxSeconds = 0.25f) const {
        return id < m_actions.size() && m_actions[id].released && m_actions[id].lastHeldDuration <= maxSeconds;
    }
    // True on the press frame of a second press within the double-tap window
    bool  IsActionDoubleTapped(ActionId id) const { return id < m_actions.size() && m_actions[id].doubleTapped; }
    // How long the last completed press lasted (valid on the release frame)
    float GetActionLastHoldDuration(ActionId id) const { return id < m_actions.size() ? m_actions[id].lastHeldDuration : 0.0f; }

    // String convenience overloads (map lookup, cache the id for hot paths)
    float GetActionValue(std::string_view n) const          { return GetActionValue(FindAction(n)); }
    float GetActionRawValue(std::string_view n) const       { return GetActionRawValue(FindAction(n)); }
    bool  IsActionDown(std::string_view n) const            { return IsActionDown(FindAction(n)); }
    bool  IsActionPressed(std::string_view n) const         { return IsActionPressed(FindAction(n)); }
    bool  IsActionReleased(std::string_view n) const        { return IsActionReleased(FindAction(n)); }
    bool  IsActionDoubleTapped(std::string_view n) const    { return IsActionDoubleTapped(FindAction(n)); }
    float GetActionHeldTime(std::string_view n) const       { return GetActionHeldTime(FindAction(n)); }

    // Display text for UI, e.g. "Ctrl+S", "Left Mouse", "leftx+", "Hat 0 Up"
    static std::string DescribeBinding(const InputBinding& binding);

    // ---- Rebinding ("press any input...") ------------------------------------
    // Captures keyboard, mouse buttons, gamepad buttons/axes, joystick buttons/hats, pen buttons.
    void StartCapture()      { m_capturing = true; m_capturePending = false; }
    void CancelCapture()     { m_capturing = false; m_capturePending = false; }
    bool IsCapturing() const { return m_capturing; }
    bool PollCapture(InputBinding& out);   // true once with the first input pressed after StartCapture()

private:
    static constexpr size_t kKeyCount       = static_cast<size_t>(SDL_SCANCODE_COUNT);
    static constexpr size_t kPadButtonCount = static_cast<size_t>(SDL_GAMEPAD_BUTTON_COUNT);
    static constexpr size_t kPadAxisCount   = static_cast<size_t>(SDL_GAMEPAD_AXIS_COUNT);
    static constexpr size_t kPenAxisCount   = static_cast<size_t>(SDL_PEN_AXIS_COUNT);

    struct GamepadSlot {
        SDL_Gamepad*   handle = nullptr;
        SDL_JoystickID id     = 0;
        std::bitset<kPadButtonCount> down, pressed, released;
        std::bitset<kPadAxisCount>   axisActive, axisPressed;
        std::array<float, kPadAxisCount>    axes{};      // raw -1..1
        std::array<uint64_t, kPadButtonCount> downNs{};
        std::array<std::array<float, 3>, 2> sensor{};    // [0]=accel [1]=gyro
        std::array<std::array<InputTouchpadFinger, kPadFingers>, kPadTouchpads> touch{};
    };

    struct JoystickSlot {
        SDL_Joystick*  handle = nullptr;
        SDL_JoystickID id     = 0;
        std::bitset<kMaxJoyButtons> down, pressed, released;
        std::array<uint64_t, kMaxJoyButtons> downNs{};
        std::array<float, kMaxJoyAxes> axes{};
        std::array<uint8_t, kMaxJoyHats> hat{}, hatPressed{}, hatReleased{};
        std::array<InputVec2, kMaxJoyBalls> ball{};
    };

    struct PenState {
        bool inProximity = false, down = false, eraser = false, pressed = false, released = false;
        float x = 0, y = 0;
        uint64_t downNs = 0;
        std::array<float, kPenAxisCount> axes{};
        std::bitset<kPenButtons> buttons, buttonsPressed, buttonsReleased;
    };

    struct Action {
        std::string name;
        std::vector<InputBinding> bindings;
        float rawValue = 0.0f, value = 0.0f;
        bool  down = false, pressed = false, released = false, doubleTapped = false;
        float heldTime = 0.0f, prevHeldTime = 0.0f, lastHeldDuration = 0.0f;
        uint64_t pressNs = 0, lastPressNs = 0;
    };

    template <size_t N>
    static bool Test(const std::bitset<N>& bits, int i) {
        return static_cast<unsigned>(i) < N && bits[static_cast<size_t>(i)];
    }
    static float Clamp(float v, float maxV) { return v < 0.0f ? 0.0f : (v > maxV ? maxV : v); }
    static bool  IsValidMouseButton(int b)  { return b >= 1 && b < kMouseButtonCount; }
    static float SecondsBetween(uint64_t later, uint64_t earlier) {
        return later > earlier ? static_cast<float>(static_cast<double>(later - earlier) * 1e-9) : 0.0f;
    }
    float SecondsSince(uint64_t ns) const { return SecondsBetween(m_nowNs, ns); }

    bool PadConnected(int pad) const { return pad >= 0 && pad < kMaxGamepads && m_pads[pad].handle != nullptr; }
    bool JoyConnected(int joy) const { return joy >= 0 && joy < kMaxJoysticks && m_joys[joy].handle != nullptr; }
    static bool TouchValid(int slot) { return slot >= 0 && slot < kMaxTouchPoints; }

    // Event handlers
    void SetKey(SDL_Scancode sc, bool down);
    void SetMouseButton(int button, bool down, int clicks);
    void SetMouseWheel(float x, float y);
    void HandleMouseMotion(const SDL_MouseMotionEvent& m);
    void SetPadButton(int pad, int button, bool down);
    void SetPadAxis(int pad, int axis, int16_t rawValue);
    void SetJoyButton(int joy, int button, bool down);
    void SetJoyHat(int joy, int hat, uint8_t value);
    void SetPenTouch(bool down, bool eraser, float x, float y);
    void SetPenButton(int button, bool down);
    void HandleFinger(uint32_t type, const SDL_TouchFingerEvent& f);
    void HandlePadTouchpad(uint32_t type, const SDL_GamepadTouchpadEvent& e);
    void OnGamepadAdded(SDL_JoystickID id);
    void OnGamepadRemoved(SDL_JoystickID id);
    void OnJoystickAdded(SDL_JoystickID id);
    void OnJoystickRemoved(SDL_JoystickID id);
    int  FindPad(SDL_JoystickID id) const;
    int  FindJoy(SDL_JoystickID id) const;
    void ReleaseKeyboardAndMouse();

    // Actions / capture
    void  UpdateActions();
    void  UpdateGestures();
    float EvaluateBinding(const InputBinding& b, bool& tapped) const;
    bool  ModifiersSatisfied(const InputBinding& b) const;
    uint8_t HeldModifierMask() const;
    float AxisDeadzone(int axis) const;
    void  TryCapture(const InputBinding& b);

    // Event list
    void Push(InputDevice d, InputState s, const char* name, float value, int slot = -1, float duration = 0.0f) {
        m_activeInputs.push_back({ d, s, name, value, slot, duration });
    }
    void AppendHeldInputs();

private:
    bool m_shouldQuit    = false;
    bool m_collectHeld   = true;
    bool m_blockKeyboard = false;
    bool m_blockMouse    = false;

    // Window / mouse capture
    SDL_Window* m_window            = nullptr;
    bool        m_autoCapture       = true;
    bool        m_recaptureOnFocus  = false;
    bool        m_wrapMouse         = true;
    bool        m_mouseWrapped      = false;   // wrapped during this frame
    InputVec2   m_warpTarget;                  // where our last warp put the cursor
    int         m_warpFramesLeft    = 0;       // frames during which the warp's own motion event is ignored

    float m_stickDeadzone   = 0.20f;
    float m_triggerDeadzone = 0.10f;
    float m_pressThreshold  = 0.50f;
    float m_doubleTapWindow = 0.30f;

    uint64_t m_eventNs = 0;  // timestamp of the event being processed
    uint64_t m_nowNs   = 0;  // sampled at EndFrame

    // Keyboard
    std::bitset<kKeyCount> m_keyDown, m_keyPressed, m_keyReleased;
    std::array<uint64_t, kKeyCount> m_keyDownNs{};

    // Mouse
    std::bitset<kMouseButtonCount> m_mouseDown, m_mousePressed, m_mouseReleased;
    std::array<uint8_t, kMouseButtonCount>  m_mouseClicks{};
    std::array<uint64_t, kMouseButtonCount> m_mouseDownNs{};
    InputVec2 m_mousePos, m_mouseDelta, m_mouseWheel;

    std::string m_textInput;

    std::array<GamepadSlot, kMaxGamepads>   m_pads;
    std::array<JoystickSlot, kMaxJoysticks> m_joys;

    // Touch
    std::array<InputTouchPoint, kMaxTouchPoints> m_touch;
    float     m_pinchDelta = 0.0f, m_rotationDelta = 0.0f;
    InputVec2 m_touchPan;
    bool      m_twoFingerValid = false;
    float     m_prevPinchDist = 0.0f, m_prevAngle = 0.0f;

    PenState m_pen;

    // Actions
    std::vector<Action> m_actions;
    std::map<std::string, ActionId, std::less<>> m_actionLookup;

    // Rebinding
    bool         m_capturing = false;
    bool         m_capturePending = false;
    InputBinding m_captured;

    std::vector<InputInfo> m_activeInputs;
};