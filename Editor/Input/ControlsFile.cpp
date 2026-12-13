#include "Input/ControlsFile.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>

namespace Sage::Controls {
namespace {

const char* const kParts[] = {"Up", "Down", "Left", "Right", "Forward", "Backward"};

struct PadName { const char* name; bool axis; int code; };
const PadName kPad[] = {
    {"South", false, SDL_GAMEPAD_BUTTON_SOUTH}, {"East", false, SDL_GAMEPAD_BUTTON_EAST},
    {"West", false, SDL_GAMEPAD_BUTTON_WEST},   {"North", false, SDL_GAMEPAD_BUTTON_NORTH},
    {"Back", false, SDL_GAMEPAD_BUTTON_BACK},   {"Start", false, SDL_GAMEPAD_BUTTON_START},
    {"LeftShoulder", false, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
    {"RightShoulder", false, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
    {"LeftStickPress", false, SDL_GAMEPAD_BUTTON_LEFT_STICK},
    {"RightStickPress", false, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
    {"DpadUp", false, SDL_GAMEPAD_BUTTON_DPAD_UP},     {"DpadDown", false, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
    {"DpadLeft", false, SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {"DpadRight", false, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
    {"LeftStickX", true, SDL_GAMEPAD_AXIS_LEFTX},      {"LeftStickY", true, SDL_GAMEPAD_AXIS_LEFTY},
    {"RightStickX", true, SDL_GAMEPAD_AXIS_RIGHTX},    {"RightStickY", true, SDL_GAMEPAD_AXIS_RIGHTY},
    {"LeftTrigger", true, SDL_GAMEPAD_AXIS_LEFT_TRIGGER}, {"RightTrigger", true, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER},
};

bool Same(const std::string& a, const char* b) { return SDL_strcasecmp(a.c_str(), b) == 0; }

std::string Trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::vector<std::string> Split(const std::string& s, char at) {
    std::vector<std::string> out;
    size_t from = 0;
    for (;;) {
        const size_t to = s.find(at, from);
        out.push_back(Trim(s.substr(from, to == std::string::npos ? to : to - from)));
        if (to == std::string::npos) return out;
        from = to + 1;
    }
}

void ReplaceAll(std::string& s, const std::string& from, const std::string& to) {
    for (size_t i = s.find(from); i != std::string::npos; i = s.find(from, i + to.size())) s.replace(i, from.size(), to);
}

// A keyboard key from its name in the file. Characters the file format uses itself are spelled as words.
SDL_Scancode FindKey(const std::string& name) {
    if (Same(name, "Enter")) return SDL_SCANCODE_RETURN;
    if (Same(name, "Esc")) return SDL_SCANCODE_ESCAPE;
    if (Same(name, "LShift")) return SDL_SCANCODE_LSHIFT;
    if (Same(name, "RShift")) return SDL_SCANCODE_RSHIFT;
    if (Same(name, "LCtrl")) return SDL_SCANCODE_LCTRL;
    if (Same(name, "RCtrl")) return SDL_SCANCODE_RCTRL;
    if (Same(name, "LAlt")) return SDL_SCANCODE_LALT;
    if (Same(name, "RAlt")) return SDL_SCANCODE_RALT;
    SDL_Scancode key = SDL_GetScancodeFromName(name.c_str());
    if (key != SDL_SCANCODE_UNKNOWN) return key;
    std::string spelled = name;
    ReplaceAll(spelled, "Comma", ",");
    ReplaceAll(spelled, "Plus", "+");
    ReplaceAll(spelled, "Hash", "#");
    if (Same(spelled, "Minus")) spelled = "-";
    return SDL_GetScancodeFromName(spelled.c_str());
}

// "Shift" etc. as a thing to hold: the engine's modifier flag, 0 for any other key.
uint8_t ModifierFlag(const std::string& name) {
    if (Same(name, "Ctrl")) return InputMod::Ctrl;
    if (Same(name, "Shift")) return InputMod::Shift;
    if (Same(name, "Alt")) return InputMod::Alt;
    if (Same(name, "Shortcut")) return InputMod::Shortcut;   // Ctrl, or Cmd on macOS
    return 0;
}

// The engine bindings for one input such as "Shift+W". Empty when it can't be understood.
std::vector<InputBinding> Resolve(const std::string& text) {
    if (text.empty()) return {};
    std::vector<std::string> keys = Split(text, '+');
    const std::string main = keys.back();
    keys.pop_back();

    uint8_t      modifiers = 0;
    SDL_Scancode held = SDL_SCANCODE_UNKNOWN;
    for (const std::string& k : keys) {
        if (const uint8_t flag = ModifierFlag(k)) { modifiers |= flag; continue; }
        const SDL_Scancode sc = FindKey(k);
        if (sc == SDL_SCANCODE_UNKNOWN || held != SDL_SCANCODE_UNKNOWN) return {};   // one plain held key at most
        held = sc;
    }

    std::vector<InputBinding> out;
    if (SDL_strncasecmp(main.c_str(), "Pad:", 4) == 0) {
        const std::string pad = main.substr(4);
        for (const PadName& p : kPad)
            if (Same(pad, p.name))
                out.push_back(p.axis ? InputBinding::GamepadAxis(static_cast<SDL_GamepadAxis>(p.code))
                                     : InputBinding::GamepadButton(static_cast<SDL_GamepadButton>(p.code)));
    }
    else if (Same(main, "LeftClick"))   out.push_back(InputBinding::MouseButton(SDL_BUTTON_LEFT));
    else if (Same(main, "MiddleClick")) out.push_back(InputBinding::MouseButton(SDL_BUTTON_MIDDLE));
    else if (Same(main, "RightClick"))  out.push_back(InputBinding::MouseButton(SDL_BUTTON_RIGHT));
    else if (Same(main, "Shift")) { out.push_back(InputBinding::Key(SDL_SCANCODE_LSHIFT)); out.push_back(InputBinding::Key(SDL_SCANCODE_RSHIFT)); }
    else if (Same(main, "Ctrl"))  { out.push_back(InputBinding::Key(SDL_SCANCODE_LCTRL));  out.push_back(InputBinding::Key(SDL_SCANCODE_RCTRL)); }
    else if (Same(main, "Alt"))   { out.push_back(InputBinding::Key(SDL_SCANCODE_LALT));   out.push_back(InputBinding::Key(SDL_SCANCODE_RALT)); }
    else if (const SDL_Scancode sc = FindKey(main); sc != SDL_SCANCODE_UNKNOWN) out.push_back(InputBinding::Key(sc));

    for (InputBinding& b : out) {
        b = b.With(modifiers);
        if (held != SDL_SCANCODE_UNKNOWN) b = b.WithKey(held);
    }
    return out;
}

// "Pad:LeftStick" / "Pad:RightStick": a whole stick for a vector action.
bool StickAxes(const std::string& input, SDL_GamepadAxis& x, SDL_GamepadAxis& y) {
    if (Same(input, "Pad:LeftStick"))  { x = SDL_GAMEPAD_AXIS_LEFTX;  y = SDL_GAMEPAD_AXIS_LEFTY;  return true; }
    if (Same(input, "Pad:RightStick")) { x = SDL_GAMEPAD_AXIS_RIGHTX; y = SDL_GAMEPAD_AXIS_RIGHTY; return true; }
    return false;
}

bool IsVector(ActionType t) { return t == ActionType::Vector2 || t == ActionType::Vector3; }

// Why a binding doesn't suit its action, or nullptr when it is fine.
const char* BindingProblem(const Binding& b, ActionType type) {
    SDL_GamepadAxis x, y;
    if (StickAxes(b.input, x, y)) return (IsVector(type) && b.part.empty()) ? nullptr : "a whole stick only fits a 2D or 3D action";
    if (!Resolve(b.input).size()) return "unknown input";
    if (IsVector(type) && b.part.empty()) return "needs a direction, such as Up:";
    if (!IsVector(type) && !b.part.empty()) return "only 2D and 3D actions have directions";
    if (type == ActionType::Vector2 && (b.part == "Forward" || b.part == "Backward")) return "Forward and Backward need a 3D action";
    if (type != ActionType::Axis && b.negative) return "only Axis actions use -";
    return nullptr;
}

} // namespace

const char* TypeName(ActionType type) {
    switch (type) {
        case ActionType::Axis: return "Axis";
        case ActionType::Vector2: return "2D";
        case ActionType::Vector3: return "3D";
        default: return "Button";
    }
}

bool IsValidName(const std::string& name) {
    static const std::set<std::string> reserved = {"Actions", "Register", "Equals", "GetHashCode", "ToString", "GetType",
                                                   "ReferenceEquals", "MemberwiseClone"};
    if (name.empty() || reserved.count(name)) return false;
    if (!std::isalpha(static_cast<unsigned char>(name[0])) && name[0] != '_') return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}

Binding ParseBinding(const std::string& token) {
    Binding b;
    std::string s = Trim(token);
    for (const char* part : kParts) {
        const size_t n = SDL_strlen(part);
        if (s.size() > n && s[n] == ':' && SDL_strncasecmp(s.c_str(), part, n) == 0) {
            b.part = part;
            s = Trim(s.substr(n + 1));
            break;
        }
    }
    if (s.size() > 1 && (s[0] == '-' || s[0] == '+')) {   // a lone "-" is the minus key
        b.negative = s[0] == '-';
        s = Trim(s.substr(1));
    }
    b.input = s;
    return b;
}

std::string FormatBinding(const Binding& b, ActionType type) {
    std::string out;
    if (!b.part.empty()) out += b.part + ":";
    if (type == ActionType::Axis) {
        const bool analog = b.input.find("Stick") != std::string::npos && !b.input.empty() &&
                            (b.input.back() == 'X' || b.input.back() == 'Y');
        if (b.negative) out += "-";
        else if (!analog) out += "+";
    }
    return out + b.input;
}

bool Parse(const std::string& text, File& out, std::vector<std::string>& errors) {
    out = File{};
    errors.clear();
    std::istringstream in(text);
    std::string raw;
    std::vector<std::string> notes;
    std::set<std::string> names;
    bool inHeader = true;
    for (int number = 1; std::getline(in, raw); ++number) {
        std::string line = Trim(raw);
        if (number == 1 && line.rfind("\xEF\xBB\xBF", 0) == 0) line = Trim(line.substr(3));
        auto fail = [&](const std::string& why) { errors.push_back("line " + std::to_string(number) + ": " + why); notes.clear(); };

        if (line.empty()) {
            if (inHeader && !notes.empty()) { out.header = notes; inHeader = false; }
            notes.clear();
            continue;
        }
        if (line[0] == '#') {   // keep indentation after "# ", so aligned comments stay aligned
            std::string note = line.substr(1);
            if (!note.empty() && note[0] == ' ') note.erase(0, 1);
            notes.push_back(std::move(note));
            continue;
        }
        inHeader = false;

        if (const size_t comment = line.find(" #"); comment != std::string::npos) line = Trim(line.substr(0, comment));
        if (line.front() == '[') {
            if (line.back() != ']' || line.size() < 3) { fail("expected [Map name]"); continue; }
            out.maps.push_back({Trim(line.substr(1, line.size() - 2)), {}});
            notes.clear();
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string::npos) { fail("expected 'Name = input, input'"); continue; }
        Action action;
        std::string left = Trim(line.substr(0, eq));
        std::string type;
        if (const size_t open = left.find('('); open != std::string::npos && left.back() == ')') {
            type = Trim(left.substr(open + 1, left.size() - open - 2));
            left = Trim(left.substr(0, open));
        }
        action.name = left;
        if (!IsValidName(left)) { fail("'" + left + "' can't be an action name (letters, digits and _)"); continue; }
        if (names.count(left)) { fail("'" + left + "' is defined twice"); continue; }

        bool vector = false, three = false, axis = false;
        for (const std::string& token : Split(line.substr(eq + 1), ',')) {
            if (token.empty()) continue;
            Binding b = ParseBinding(token);
            SDL_GamepadAxis x, y;
            vector |= !b.part.empty() || StickAxes(b.input, x, y);
            three |= b.part == "Forward" || b.part == "Backward";
            axis |= b.negative || Trim(token)[0] == '+';
            action.bindings.push_back(std::move(b));
        }
        if (type.empty())              action.type = three ? ActionType::Vector3 : vector ? ActionType::Vector2 : axis ? ActionType::Axis : ActionType::Button;
        else if (Same(type, "Button")) action.type = ActionType::Button;
        else if (Same(type, "Axis"))   action.type = ActionType::Axis;
        else if (Same(type, "2D"))     action.type = ActionType::Vector2;
        else if (Same(type, "3D"))     action.type = ActionType::Vector3;
        else { fail("unknown type '" + type + "' (Button, Axis, 2D or 3D)"); continue; }

        bool good = true;
        for (const Binding& b : action.bindings)
            if (const char* problem = BindingProblem(b, action.type)) {
                fail("'" + FormatBinding(b, action.type) + "': " + problem);
                good = false;
                break;
            }
        if (!good) continue;

        action.notes = notes;
        notes.clear();
        names.insert(action.name);
        if (out.maps.empty()) out.maps.push_back({"Gameplay", {}});
        out.maps.back().actions.push_back(std::move(action));
    }
    if (inHeader && !notes.empty()) out.header = notes;
    return errors.empty();
}

std::string Write(const File& file) {
    std::string out;
    for (const std::string& line : file.header) out += line.empty() ? "#\n" : "# " + line + "\n";
    for (const ActionMap& map : file.maps) {
        out += "\n[" + map.name + "]\n";
        for (const Action& a : map.actions) {
            out += "\n";
            for (const std::string& note : a.notes) out += "# " + note + "\n";
            out += a.name;
            if (a.type != ActionType::Button) out += std::string(" (") + TypeName(a.type) + ")";
            out += " =";
            const char* separator = " ";
            for (const Binding& b : a.bindings) {
                if (b.input.empty()) continue;   // added in the editor but no key chosen yet
                out += separator + FormatBinding(b, a.type);
                separator = ", ";
            }
            out += "\n";
        }
    }
    return out;
}

bool LoadFile(const std::filesystem::path& path, File& out, std::vector<std::string>& errors) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { out = File{}; errors = {"could not open " + path.string()}; return false; }
    std::stringstream text;
    text << f.rdbuf();
    return Parse(text.str(), out, errors);
}

bool SaveFile(const std::filesystem::path& path, const File& file) {
    std::filesystem::path temp = path;
    temp += ".tmp";   // written next to the file and renamed, so a crash can't leave half a file
    {
        std::ofstream f(temp, std::ios::binary | std::ios::trunc);
        f << Write(file);
        if (!f.flush()) return false;
    }
    std::error_code ec;
    std::filesystem::rename(temp, path, ec);
    return !ec;
}

std::string KeyToken(SDL_Scancode key) {
    std::string name = SDL_GetScancodeName(key);
    if (name.empty()) return name;
    if (name == "-") return "Minus";
    ReplaceAll(name, ",", "Comma");
    ReplaceAll(name, "+", "Plus");
    ReplaceAll(name, "#", "Hash");
    if (name == "Return") name = "Enter";
    if (name == "Left Shift") name = "LShift";
    if (name == "Right Shift") name = "RShift";
    if (name == "Left Ctrl") name = "LCtrl";
    if (name == "Right Ctrl") name = "RCtrl";
    if (name == "Left Alt") name = "LAlt";
    if (name == "Right Alt") name = "RAlt";
    return name;
}

bool IsInputValid(const std::string& input) {
    SDL_GamepadAxis x, y;
    return StickAxes(input, x, y) || !Resolve(input).empty();
}

const std::vector<std::string>& GamepadInputs() {
    static const std::vector<std::string> list = [] {
        std::vector<std::string> v = {"Pad:LeftStick", "Pad:RightStick"};
        for (const PadName& p : kPad) v.push_back(std::string("Pad:") + p.name);
        return v;
    }();
    return list;
}

std::string GamepadButtonToken(SDL_GamepadButton button) {
    for (const PadName& p : kPad)
        if (!p.axis && p.code == button) return std::string("Pad:") + p.name;
    return {};
}

bool Bind(InputManager& input, const std::string& name, ActionType type, const std::string& token,
          std::vector<InputManager::ActionId>* touched) {
    const Binding b = ParseBinding(token);
    auto add = [&](const std::string& action, InputBinding binding) {
        const InputManager::ActionId id = input.RegisterAction(action);
        input.BindAction(id, binding);
        if (touched) touched->push_back(id);
    };
    const char* depth = type == ActionType::Vector3 ? "/z" : "/y";

    SDL_GamepadAxis x, y;
    if (StickAxes(b.input, x, y)) {
        InputBinding sx = InputBinding::GamepadAxis(x), sy = InputBinding::GamepadAxis(y);
        sx.absolute = sy.absolute = true;           // the action itself is "down" whichever way the stick goes
        add(name, sx);
        add(name, sy);
        add(name + "/x", InputBinding::GamepadAxis(x));
        add(name + depth, InputBinding::GamepadAxis(y, -1.0f));   // SDL: +Y is down
        return true;
    }

    const std::vector<InputBinding> found = Resolve(b.input);
    for (InputBinding binding : found) {
        if (b.part.empty()) {
            binding.scale = b.negative ? -1.0f : 1.0f;
            add(name, binding);
            continue;
        }
        InputBinding any = binding;
        any.absolute = true;                        // so Left + Right held together doesn't cancel out
        add(name, any);
        const bool minus = b.part == "Left" || b.part == "Down" || b.part == "Backward";
        binding.scale = minus ? -1.0f : 1.0f;
        const char* axis = (b.part == "Left" || b.part == "Right") ? "/x"
                         : (b.part == "Forward" || b.part == "Backward") ? "/z" : "/y";
        add(name + axis, binding);
    }
    return !found.empty();
}

void Clear(InputManager& input, const std::string& name) {
    input.ClearBindings(input.RegisterAction(name));
    for (const char* axis : {"/x", "/y", "/z"}) {
        const InputManager::ActionId id = input.FindAction(name + axis);
        if (id != InputManager::kInvalidAction) input.ClearBindings(id);
    }
}

void Apply(InputManager& input, const File& file) {
    for (const ActionMap& map : file.maps)
        for (const Action& a : map.actions) {
            Clear(input, a.name);
            for (const Binding& b : a.bindings)
                if (!b.input.empty()) Bind(input, a.name, a.type, FormatBinding(b, a.type));
        }
}

} // namespace Sage::Controls
