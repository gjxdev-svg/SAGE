#include "UI/InputActionsPanel.h"

#include "Core/Log.h"
#include "UI/EditorShell.h"

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"   // RenderArrow

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Sage {

    using Controls::Action;
    using Controls::ActionMap;
    using Controls::ActionType;
    using Controls::Binding;

    namespace {

        // ---- look ------------------------------------------------------------------------------------------------------
        const ImU32  kMapBar = IM_COL32(255, 229, 143, 255);
        const ImU32  kActionBar = IM_COL32(160, 209, 150, 255);
        const ImU32  kCompositeBar = IM_COL32(142, 186, 190, 255);
        const ImU32  kBindingBar = IM_COL32(196, 147, 170, 255);
        const ImU32  kHeaderFill = IM_COL32(48, 48, 48, 255);
        const ImU32  kRowLine = IM_COL32(35, 35, 35, 255);
        const ImVec4 kSelected(0.17f, 0.36f, 0.53f, 1.0f);
        const ImVec4 kPanel(0.22f, 0.22f, 0.22f, 1.0f);
        const ImVec4 kWarn(1.00f, 0.72f, 0.30f, 1.0f);
        const ImVec4 kError(1.00f, 0.45f, 0.40f, 1.0f);

        float Unit() { return ImGui::GetFontSize() / 15.0f; }   // follows the display scale
        float RowHeight() { return ImGui::GetFontSize() + 11.0f * Unit(); }

        // A column header: dark strip, title, optional "+" at the right. Returns true when "+" was clicked.
        bool Header(const char* title, bool plus) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x, h = RowHeight() + 6.0f * Unit();
            ImDrawList* d = ImGui::GetWindowDrawList();
            d->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kHeaderFill);
            d->AddText(ImVec2(p.x + 12.0f * Unit(), p.y + (h - ImGui::GetFontSize()) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), title);
            bool clicked = false;
            if (plus) {
                ImGui::SetCursorScreenPos(ImVec2(p.x + w - h, p.y + (h - ImGui::GetFrameHeight()) * 0.5f));
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                clicked = ImGui::Button("+##header", ImVec2(h - 4.0f * Unit(), 0));
                ImGui::PopStyleColor();
            }
            ImGui::SetCursorScreenPos(p);
            ImGui::Dummy(ImVec2(w, h));
            return clicked;
        }

        struct RowResult { bool clicked = false, toggled = false, plus = false; };

        // One line of a list: colored bar, optional fold arrow, label, optional "+".
        RowResult Row(const char* id, const std::string& label, int depth, ImU32 bar, bool selected, const bool* open = nullptr,
            bool plus = false) {
            RowResult r;
            ImGui::PushID(id);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x, h = RowHeight(), u = Unit();
            ImDrawList* d = ImGui::GetWindowDrawList();

            ImGui::PushStyleColor(ImGuiCol_Header, kSelected);
            if (selected) ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kSelected);
            r.clicked = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowOverlap, ImVec2(w, h));
            ImGui::PopStyleColor(selected ? 2 : 1);
            const ImVec2 after = ImGui::GetCursorScreenPos();

            const float left = p.x + static_cast<float>(depth) * 13.0f * u;
            d->AddRectFilled(ImVec2(left, p.y), ImVec2(left + 10.0f * u, p.y + h), bar);
            float x = left + 18.0f * u;
            if (open) {
                ImGui::SetCursorScreenPos(ImVec2(x - 4.0f * u, p.y));
                if (ImGui::InvisibleButton("##fold", ImVec2(18.0f * u, h))) r.toggled = true;
                ImGui::RenderArrow(d, ImVec2(x - 2.0f * u, p.y + (h - ImGui::GetFontSize()) * 0.5f),
                    ImGui::GetColorU32(ImGuiCol_TextDisabled), *open ? ImGuiDir_Down : ImGuiDir_Right, 0.75f);
                x += 17.0f * u;
            }
            d->AddText(ImVec2(x, p.y + (h - ImGui::GetFontSize()) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
            if (plus) {
                ImGui::SetCursorScreenPos(ImVec2(p.x + w - h - 4.0f * u, p.y + (h - ImGui::GetFrameHeight()) * 0.5f));
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                r.plus = ImGui::Button("+", ImVec2(h, 0));
                ImGui::PopStyleColor();
            }
            d->AddLine(ImVec2(p.x, p.y + h), ImVec2(p.x + w, p.y + h), kRowLine);
            ImGui::SetCursorScreenPos(after);
            ImGui::Dummy(ImVec2(0, 0));
            ImGui::PopID();
            return r;
        }

        bool IsVector(ActionType t) { return t == ActionType::Vector2 || t == ActionType::Vector3; }
        bool IsWholeStick(const std::string& s) { return s == "Pad:LeftStick" || s == "Pad:RightStick"; }
        bool IsStickAxis(const std::string& s) { return s.find("Stick") != std::string::npos && (s.back() == 'X' || s.back() == 'Y'); }

        std::vector<const char*> Parts(ActionType type) {
            if (type == ActionType::Vector2) return { "Up", "Down", "Left", "Right" };
            return { "Up", "Down", "Left", "Right", "Forward", "Backward" };
        }

        std::string DeviceOf(const std::string& input) {
            if (input.rfind("Pad:", 0) == 0) return "Gamepad";
            if (input.size() >= 5 && input.compare(input.size() - 5, 5, "Click") == 0) return "Mouse";
            return "Keyboard";
        }

        // "A [Keyboard]", "South [Gamepad]"
        std::string Pretty(const std::string& input) {
            if (input.empty()) return "(no input yet)";
            std::string shown = input.rfind("Pad:", 0) == 0 ? input.substr(4) : input;
            for (size_t i = shown.find('+'); i != std::string::npos; i = shown.find('+', i + 3)) shown.replace(i, 1, " + ");
            return shown + " [" + DeviceOf(input) + "]";
        }

        std::string BindingLabel(const Binding& b, ActionType type) {
            std::string out;
            if (!b.part.empty()) out += b.part + ": ";
            if (type == ActionType::Axis) out += b.negative ? "(-) " : "(+) ";
            return out + Pretty(b.input);
        }

        std::vector<std::string> SplitCombo(const std::string& input) {
            std::vector<std::string> out;
            size_t from = 0;
            for (size_t to = input.find('+'); to != std::string::npos; to = input.find('+', from)) {
                out.push_back(input.substr(from, to - from));
                from = to + 1;
            }
            out.push_back(input.substr(from));
            return out;
        }

        const std::vector<std::string>& KeyboardInputs() {
            static const std::vector<std::string> list = [] {
                std::vector<std::string> v = { "Shift", "Ctrl", "Alt" };
                std::set<std::string> seen(v.begin(), v.end());
                for (int sc = 1; sc < SDL_SCANCODE_COUNT; ++sc) {
                    const std::string t = Controls::KeyToken(static_cast<SDL_Scancode>(sc));
                    if (!t.empty() && Controls::IsInputValid(t) && seen.insert(t).second) v.push_back(t);
                }
                return v;
                }();
            return list;
        }

        bool ContainsNoCase(const std::string& text, const char* part) {
            return !part[0] || ImStristr(text.c_str(), nullptr, part, nullptr) != nullptr;
        }

        // ---- undo ------------------------------------------------------------------------------------------------------
        class EditControls : public Command {
        public:
            EditControls(std::shared_ptr<Controls::File> target, Controls::File before, Controls::File after, const char* name,
                std::string mergeKey)
                : m_target(std::move(target)), m_before(std::move(before)), m_after(std::move(after)), m_name(name),
                m_key(std::move(mergeKey)) {
            }
            const char* Name() const override { return m_name; }
            void Do() override {
                // The panel has already made the change the first time. Copying over it would move the data it is still drawing.
                if (m_applied) *m_target = m_after;
                m_applied = true;
            }
            void Undo() override { *m_target = m_before; }
            bool TryMerge(const Command& newer) override {   // typing in one text box is one undo step
                const auto* n = dynamic_cast<const EditControls*>(&newer);
                if (!n || m_key.empty() || n->m_key != m_key || n->m_target != m_target) return false;
                m_after = n->m_after;
                return true;
            }

        private:
            std::shared_ptr<Controls::File> m_target;
            Controls::File m_before, m_after;
            const char* m_name;
            std::string m_key;
            bool m_applied = false;
        };

    } // namespace

    // ---- life -------------------------------------------------------------------------------------------------------
    InputActionsPanel::InputActionsPanel(InputManager& input, EditorShell& shell, std::filesystem::path file,
        const std::filesystem::path& font)
        : m_input(input), m_shell(shell), m_path(std::move(file)) {
        if (ImGui::GetCurrentContext() && std::filesystem::exists(font)) {
            ImFontAtlas* fonts = ImGui::GetIO().Fonts;
            if (fonts->Fonts.empty()) fonts->AddFontDefault();   // keep the rest of the editor on its usual font
            m_font = fonts->AddFontFromFileTTF(font.string().c_str(), 15.0f);
        }
        Load();
    }

    InputActionsPanel::~InputActionsPanel() { StopListening(); }

    void InputActionsPanel::Load() {
        std::error_code ec;
        m_fileTime = std::filesystem::last_write_time(m_path, ec);
        Controls::File file;
        if (ec) {   // no file yet: start an empty one
            m_errors.clear();
            file.header = { "SAGE input actions. Edit them in the engine (Window > Input Actions) or right here." };
            file.maps.push_back({ "Gameplay",{} });
            m_savedText.clear();
        }
        else {
            Controls::LoadFile(m_path, file, m_errors);
            m_savedText = Controls::Write(file);
        }
        m_doc->file = std::move(file);
        m_changedOnDisk = false;
        m_bufferOwner.clear();
        StopListening();
        ClampSelection();
    }

    bool InputActionsPanel::Dirty() const { return m_errors.empty() && Controls::Write(m_doc->file) != m_savedText; }

    bool InputActionsPanel::Save() {
        if (!m_errors.empty()) return false;
        if (!Controls::SaveFile(m_path, m_doc->file)) {
            m_status = "Could not write " + m_path.string();
            SAGE_LOG_ERROR("Input Actions: %s", m_status.c_str());
            m_autoSave = false;
            return false;
        }
        std::error_code ec;
        m_fileTime = std::filesystem::last_write_time(m_path, ec);
        m_savedText = Controls::Write(m_doc->file);
        m_changedOnDisk = false;
        ApplySaved();
        m_status = "Saved. Inputs are live. Build SageScripts to use new or renamed actions in code.";
        return true;
    }

    void InputActionsPanel::ApplySaved() {
        std::error_code ec;
        if (!std::filesystem::exists(m_path, ec)) return;   // an exported game: the keys built into the scripts are used
        Controls::File saved;
        std::vector<std::string> errors;
        if (!Controls::LoadFile(m_path, saved, errors)) return;

        std::set<std::string> now;
        for (const ActionMap& map : saved.maps)
            for (const Action& a : map.actions) now.insert(a.name);
        for (const std::string& old : m_applied)
            if (!now.count(old)) Controls::Clear(m_input, old);
        Controls::Apply(m_input, saved);
        m_applied = std::move(now);
    }

    void InputActionsPanel::Show(const std::string& action) {
        const auto& maps = m_doc->file.maps;
        for (int m = 0; m < static_cast<int>(maps.size()); ++m) {
            for (int a = 0; a < static_cast<int>(maps[m].actions.size()); ++a) {
                if (maps[m].actions[a].name != action) continue;
                m_sel = Selection{ m, a, -1 };
                m_search[0] = '\0';   // a search could hide it
                return;
            }
        }
    }

    void InputActionsPanel::Update() {
        if (m_listening && !m_drawn) StopListening();   // the window was closed while waiting for a key
        m_drawn = false;

        if (ImGui::GetTime() >= m_nextFileCheck) {      // edited in VS Code? pick it up
            m_nextFileCheck = ImGui::GetTime() + 0.5;
            std::error_code ec;
            const auto time = std::filesystem::last_write_time(m_path, ec);
            if (!ec && time != m_fileTime) {
                if (Dirty()) {
                    m_changedOnDisk = true;
                }
                else {
                    Load();
                    ApplySaved();
                    m_status = "Reloaded from disk.";
                }
            }
        }
    }

    // Records a change that has already been made to the document, so it can be undone.
    void InputActionsPanel::Commit(const Controls::File& before, const char* label, const std::string& mergeKey) {
        std::shared_ptr<Controls::File> target(m_doc, &m_doc->file);
        Controls::File after = m_doc->file;
        m_shell.Commands().Execute(std::make_unique<EditControls>(target, before, std::move(after), label, mergeKey));
    }

    // ---- selection --------------------------------------------------------------------------------------------------
    ActionMap* InputActionsPanel::SelectedMap() {
        auto& maps = m_doc->file.maps;
        return (m_sel.map >= 0 && m_sel.map < static_cast<int>(maps.size())) ? &maps[m_sel.map] : nullptr;
    }

    Action* InputActionsPanel::SelectedAction() {
        ActionMap* map = SelectedMap();
        return (map && m_sel.action >= 0 && m_sel.action < static_cast<int>(map->actions.size())) ? &map->actions[m_sel.action] : nullptr;
    }

    void InputActionsPanel::ClampSelection() {   // undo, redo and reload can remove what was selected
        const int maps = static_cast<int>(m_doc->file.maps.size());
        m_sel.map = std::clamp(m_sel.map, 0, std::max(0, maps - 1));
        ActionMap* map = SelectedMap();
        if (!map || m_sel.action >= static_cast<int>(map->actions.size())) m_sel.action = m_sel.binding = -1;
        if (Action* a = SelectedAction(); !a || m_sel.binding >= static_cast<int>(a->bindings.size())) m_sel.binding = -1;
    }

    // ---- edits ------------------------------------------------------------------------------------------------------
    bool InputActionsPanel::NameTaken(const std::string& name, const Action* except) const {
        for (const ActionMap& map : m_doc->file.maps)
            for (const Action& a : map.actions)
                if (&a != except && a.name == name) return true;
        return false;
    }

    std::string InputActionsPanel::UniqueName(const std::string& base) const {
        std::string name = base;
        for (int i = 2; NameTaken(name, nullptr); ++i) name = base + std::to_string(i);
        return name;
    }

    void InputActionsPanel::AddMap() {
        const Controls::File before = m_doc->file;
        auto& maps = m_doc->file.maps;
        std::string name = "NewMap";
        for (int i = 2; std::any_of(maps.begin(), maps.end(), [&](const ActionMap& m) { return m.name == name; }); ++i)
            name = "NewMap" + std::to_string(i);
        maps.push_back({ name,{} });
        m_sel = { static_cast<int>(maps.size()) - 1, -1, -1 };
        Commit(before, "Add action map");
    }

    void InputActionsPanel::AddAction(ActionType type) {
        const Controls::File before = m_doc->file;
        if (m_doc->file.maps.empty()) m_doc->file.maps.push_back({ "Gameplay",{} });
        ClampSelection();
        Action a;
        a.type = type;
        a.name = UniqueName("NewAction");
        if (type == ActionType::Button) a.bindings = { { "", false, "" } };
        if (type == ActionType::Axis) a.bindings = { { "", true, "A" },{ "", false, "D" } };
        if (IsVector(type)) {
            a.bindings = { { "Left", false, "A" },{ "Right", false, "D" } };
            if (type == ActionType::Vector2) { a.bindings.push_back({ "Up", false, "W" }); a.bindings.push_back({ "Down", false, "S" }); }
            else { a.bindings.push_back({ "Forward", false, "W" }); a.bindings.push_back({ "Backward", false, "S" }); }
        }
        ActionMap& map = *SelectedMap();
        map.actions.push_back(std::move(a));
        m_sel.action = static_cast<int>(map.actions.size()) - 1;
        m_sel.binding = -1;
        m_search[0] = '\0';
        Commit(before, "Add action");
    }

    void InputActionsPanel::AddBinding(Action& action, const std::string& part, bool listen) {
        const Controls::File before = m_doc->file;
        action.bindings.push_back({ part, false, "" });
        m_sel.binding = static_cast<int>(action.bindings.size()) - 1;
        Commit(before, "Add input");
        if (listen) StartListening();
    }

    void InputActionsPanel::DeleteSelected() {
        StopListening();
        const Controls::File before = m_doc->file;
        ActionMap* map = SelectedMap();
        Action* action = SelectedAction();
        if (action && m_sel.binding >= 0) {
            action->bindings.erase(action->bindings.begin() + m_sel.binding);
            m_sel.binding = -1;
            Commit(before, "Delete input");
        }
        else if (action) {
            map->actions.erase(map->actions.begin() + m_sel.action);
            m_sel.action = -1;
            Commit(before, "Delete action");
        }
        else if (map) {
            m_doc->file.maps.erase(m_doc->file.maps.begin() + m_sel.map);
            m_sel = {};
            Commit(before, "Delete action map");
        }
        m_bufferOwner.clear();
    }

    // Changing the type keeps every input that still makes sense.
    void InputActionsPanel::SetType(Action& action, ActionType type) {
        StopListening();
        const ActionType old = action.type;
        action.type = type;
        const std::vector<const char*> parts = IsVector(type) ? Parts(type) : std::vector<const char*>{};
        size_t next = 0;
        std::vector<Binding> kept;
        for (Binding b : action.bindings) {
            if (!IsVector(type)) {
                if (IsWholeStick(b.input)) continue;
                b.part.clear();
            }
            else if (!IsWholeStick(b.input)) {
                if (IsStickAxis(b.input)) continue;
                const bool valid = std::any_of(parts.begin(), parts.end(), [&](const char* p) { return b.part == p; });
                if (!valid) b.part = b.part == "Forward" ? "Up" : b.part == "Backward" ? "Down" : parts[next++ % parts.size()];
            }
            if (type != ActionType::Axis) b.negative = false;
            else if (IsVector(old)) b.negative = false;
            kept.push_back(std::move(b));
        }
        action.bindings = std::move(kept);
        m_sel.binding = -1;
    }

    // ---- listening -------------------------------------------------------------------------------------------------
    void InputActionsPanel::StartListening() {
        m_listening = true;
        m_listenFrames = 0;
        m_chord.clear();
        m_axisStart.clear();
        for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a)
            m_axisStart.push_back(std::fabs(m_input.GetGamepadAxis(static_cast<SDL_GamepadAxis>(a))));
        // Space, Enter and Ctrl+Z must be captured, not press buttons or undo.
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        m_shell.BlockShortcuts(true);
    }

    void InputActionsPanel::StopListening() {
        if (!m_listening) return;
        m_listening = false;
        m_chord.clear();
        if (ImGui::GetCurrentContext()) ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        m_shell.BlockShortcuts(false);
    }

    void InputActionsPanel::Assign(Binding& binding, ActionType type, const std::string& input) {
        const Controls::File before = m_doc->file;
        binding.input = input;
        if (IsVector(type)) {
            if (IsWholeStick(input)) binding.part.clear();
            else if (binding.part.empty()) binding.part = "Up";
        }
        if (IsStickAxis(input)) binding.negative = false;
        Commit(before, "Change input");
    }

    // Collects what the user presses. Keys held together become a combo, finished when the first one is let go.
    void InputActionsPanel::PollListening() {
        Action* action = SelectedAction();
        if (!m_listening) return;
        if (!action || m_sel.binding < 0) { StopListening(); return; }
        if (m_listenFrames++ == 0) return;   // the click or key that started listening is not the answer

        // The editor window has the focus, so the game is not receiving input. Look at it directly.
        const bool blockedKeys = m_input.IsKeyboardBlocked(), blockedMouse = m_input.IsMouseBlocked();
        m_input.SetBlockKeyboard(false);
        m_input.SetBlockMouse(false);

        std::vector<SDL_Scancode> pressed;
        m_input.GetPressedKeys(pressed);
        for (SDL_Scancode k : pressed)
            if (std::find(m_chord.begin(), m_chord.end(), k) == m_chord.end()) m_chord.push_back(k);

        std::string main;
        bool cancel = std::find(m_chord.begin(), m_chord.end(), SDL_SCANCODE_ESCAPE) != m_chord.end();

        auto modifierName = [](SDL_Scancode k) -> const char* {
            if (k == SDL_SCANCODE_LSHIFT || k == SDL_SCANCODE_RSHIFT) return "Shift";
            if (k == SDL_SCANCODE_LCTRL || k == SDL_SCANCODE_RCTRL) return "Ctrl";
            if (k == SDL_SCANCODE_LALT || k == SDL_SCANCODE_RALT) return "Alt";
            return nullptr;
            };

        // Mouse and gamepad finish at once. Keys finish when one of them is released.
        const char* mouse[] = { nullptr, "LeftClick", "MiddleClick", "RightClick" };
        for (int b = 1; b <= 3 && main.empty(); ++b)
            if (m_input.IsMousePressed(b) && !m_overCancel) main = mouse[b];
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && main.empty(); ++b)
            if (m_input.IsGamepadButtonPressed(static_cast<SDL_GamepadButton>(b)))
                main = Controls::GamepadButtonToken(static_cast<SDL_GamepadButton>(b));
        const char* axisNames[] = { "LeftStickX", "LeftStickY", "RightStickX", "RightStickY", "LeftTrigger", "RightTrigger" };
        for (int a = 0; a < 6 && main.empty(); ++a) {
            const float v = std::fabs(m_input.GetGamepadAxis(static_cast<SDL_GamepadAxis>(a)));
            if (v < 0.7f || m_axisStart[a] > 0.5f) continue;
            if (IsVector(action->type) && a < 4) main = a < 2 ? "Pad:LeftStick" : "Pad:RightStick";
            else if (!IsVector(action->type)) main = std::string("Pad:") + axisNames[a];
        }

        if (main.empty() && !cancel && !m_chord.empty()) {
            const bool released = std::any_of(m_chord.begin(), m_chord.end(), [&](SDL_Scancode k) { return !m_input.IsKeyDown(k); });
            if (released) {
                // The key that "does it" is the last one that is not Shift / Ctrl / Alt.
                SDL_Scancode key = m_chord.back();
                for (SDL_Scancode k : m_chord)
                    if (!modifierName(k)) key = k;
                main = modifierName(key) ? modifierName(key) : Controls::KeyToken(key);
                m_chord.erase(std::find(m_chord.begin(), m_chord.end(), key));
            }
        }

        m_input.SetBlockKeyboard(blockedKeys);
        m_input.SetBlockMouse(blockedMouse);

        if (cancel) { StopListening(); return; }
        if (main.empty()) return;

        // The other held keys: Shift / Ctrl / Alt as they are, plus at most one ordinary key.
        std::string holds, other;
        if (main.rfind("Pad:", 0) != 0) {
            for (const char* mod : { "Ctrl", "Shift", "Alt" })
                if (main != mod && std::any_of(m_chord.begin(), m_chord.end(),
                    [&](SDL_Scancode k) { return modifierName(k) && std::strcmp(modifierName(k), mod) == 0; }))
                    holds += std::string(mod) + "+";
            for (SDL_Scancode k : m_chord)
                if (!modifierName(k) && !Controls::KeyToken(k).empty()) other = Controls::KeyToken(k) + "+";
        }
        const std::string combo = holds + other + main;
        if (Controls::IsInputValid(combo)) Assign(action->bindings[m_sel.binding], action->type, combo);
        StopListening();
    }

    // ---- drawing ----------------------------------------------------------------------------------------------------
    void InputActionsPanel::Draw() {
        m_drawn = true;
        if (ImGui::IsWindowAppearing()) ImGui::SetWindowFocus();   // opened from a button: come to the front
        if (m_font) ImGui::PushFont(m_font, 15.0f);
        const float u = Unit();
        const ImVec2 screen = ImGui::GetMainViewport()->Size;   // first time: centered, and never larger than the editor
        const ImVec2 size(std::min(940.0f * u, screen.x - 20.0f * u), std::min(520.0f * u, screen.y - 60.0f * u));
        ImGui::SetWindowSize(size, ImGuiCond_FirstUseEver);
        ImGui::SetWindowPos(ImVec2((screen.x - size.x) * 0.5f, 40.0f * u), ImGuiCond_FirstUseEver);
        ClampSelection();
        PollListening();
        ClampSelection();
        DrawToolbar();

        if (!m_errors.empty()) {
            ImGui::TextColored(kError, "controls.input has mistakes. Fix them in a text editor; this window reloads when you save.");
            for (const std::string& e : m_errors) ImGui::BulletText("%s", e.c_str());
        }
        else {
            const float footer = ImGui::GetTextLineHeightWithSpacing() + 4.0f * u;
            const float height = std::max(120.0f * u, ImGui::GetContentRegionAvail().y - footer);   // each column scrolls by itself
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(3.0f * Unit(), 0.0f));
            if (ImGui::BeginTable("columns", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
                ImGui::TableSetupColumn("maps", ImGuiTableColumnFlags_WidthStretch, 0.22f);
                ImGui::TableSetupColumn("actions", ImGuiTableColumnFlags_WidthStretch, 0.40f);
                ImGui::TableSetupColumn("properties", ImGuiTableColumnFlags_WidthStretch, 0.38f);
                ImGui::TableNextRow();
                ImGui::PushStyleColor(ImGuiCol_ChildBg, kPanel);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * Unit(), 0.0f));
                ImGui::TableNextColumn();
                if (ImGui::BeginChild("maps", ImVec2(0.0f, height))) DrawMaps();
                ImGui::EndChild();
                ImGui::TableNextColumn();
                if (ImGui::BeginChild("actions", ImVec2(0.0f, height))) DrawActions();
                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::TableNextColumn();
                if (ImGui::BeginChild("properties", ImVec2(0.0f, height))) DrawProperties();
                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::EndTable();
            }
            ImGui::PopStyleVar();
            const char* hint = m_status.empty() ? "Click + to add an action, then Listen and press the key you want." : m_status.c_str();
            if (Dirty() && m_status.rfind("Could not", 0) != 0) hint = "Press Save to use your changes in the game.";
            ImGui::TextDisabled("%s", hint);
        }

        if (!ImGui::GetIO().WantTextInput && !m_listening && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) &&
            ImGui::IsKeyPressed(ImGuiKey_Delete, false) && m_errors.empty())
            DeleteSelected();
        if (m_autoSave && !m_listening && !m_changedOnDisk && !ImGui::IsAnyItemActive() && Dirty()) Save();
        if (m_font) ImGui::PopFont();
    }

    void InputActionsPanel::DrawToolbar() {
        const bool dirty = Dirty();
        ImGui::BeginDisabled(!dirty);
        if (ImGui::Button("Save")) Save();
        ImGui::SameLine();
        if (ImGui::Button("Revert")) { Load(); m_status = "Went back to the saved file."; }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Checkbox("Auto-Save", &m_autoSave);
        ImGui::SameLine();
        if (dirty) { ImGui::TextColored(kWarn, "Unsaved changes"); ImGui::SameLine(); }
        const float w = std::min(260.0f * Unit(), ImGui::GetContentRegionAvail().x);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - w);
        ImGui::SetNextItemWidth(w);
        ImGui::InputTextWithHint("##search", "Search actions or keys", m_search, sizeof(m_search));

        if (m_changedOnDisk) {
            ImGui::TextColored(kWarn, "The file changed on disk while you had unsaved changes.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Load the file")) { Load(); ApplySaved(); }
            ImGui::SameLine();
            if (ImGui::SmallButton("Keep mine (overwrite)")) Save();
        }
    }

    void InputActionsPanel::DrawMaps() {
        if (Header("Action Maps", true)) AddMap();
        for (int i = 0; i < static_cast<int>(m_doc->file.maps.size()); ++i) {
            ImGui::PushID(i);
            const bool selected = m_sel.map == i;
            if (Row("map", m_doc->file.maps[i].name, 0, kMapBar, selected).clicked) {
                StopListening();
                m_sel = { i, -1, -1 };
            }
            ImGui::PopID();
        }
    }

    void InputActionsPanel::DrawActions() {
        if (Header("Actions", true)) ImGui::OpenPopup("add action");
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f * Unit(), 5.0f * Unit()));
        if (ImGui::BeginPopup("add action")) {
            if (ImGui::MenuItem("Button")) AddAction(ActionType::Button);
            if (ImGui::MenuItem("Axis (-1 to 1)")) AddAction(ActionType::Axis);
            if (ImGui::MenuItem("2D Vector (WASD)")) AddAction(ActionType::Vector2);
            if (ImGui::MenuItem("3D Vector (WASD)")) AddAction(ActionType::Vector3);
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();

        ActionMap* map = SelectedMap();
        if (!map) { ImGui::TextDisabled("  Add an action map first."); return; }

        ImGuiStorage* folds = ImGui::GetStateStorage();
        for (int i = 0; i < static_cast<int>(map->actions.size()); ++i) {
            Action& a = map->actions[i];
            if (m_search[0]) {
                bool match = ContainsNoCase(a.name, m_search);
                for (const Binding& b : a.bindings) match |= ContainsNoCase(b.input, m_search);
                if (!match) continue;
            }
            ImGui::PushID(a.name.c_str());
            bool open = folds->GetBool(ImGui::GetID("open"), true);
            const bool selected = m_sel.action == i && m_sel.binding < 0;
            const RowResult row = Row("action", a.name, 0, kActionBar, selected, &open, true);
            if (row.toggled) folds->SetBool(ImGui::GetID("open"), !open);
            if (row.clicked) { StopListening(); m_sel.action = i; m_sel.binding = -1; }
            if (row.plus) { StopListening(); m_sel.action = i; m_sel.binding = -1; folds->SetBool(ImGui::GetID("open"), true); ImGui::OpenPopup("add input"); }

            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f * Unit(), 5.0f * Unit()));
            if (ImGui::BeginPopup("add input")) {
                if (!IsVector(a.type)) {
                    if (ImGui::MenuItem("Input (press a key)")) AddBinding(a, "", true);
                }
                else {
                    for (const char* part : Parts(a.type))
                        if (ImGui::MenuItem((std::string(part) + " (press a key)").c_str())) AddBinding(a, part, true);
                    ImGui::Separator();
                    const bool three = a.type == ActionType::Vector3;
                    auto addSet = [&](const char* up, const char* down, const char* left, const char* right) {
                        const Controls::File before = m_doc->file;
                        a.bindings.push_back({ three ? "Forward" : "Up", false, up });
                        a.bindings.push_back({ three ? "Backward" : "Down", false, down });
                        a.bindings.push_back({ "Left", false, left });
                        a.bindings.push_back({ "Right", false, right });
                        Commit(before, "Add inputs");
                        };
                    if (ImGui::MenuItem("WASD")) addSet("W", "S", "A", "D");
                    if (ImGui::MenuItem("Arrow keys")) addSet("Up", "Down", "Left", "Right");
                    if (ImGui::MenuItem("Gamepad left stick")) {
                        const Controls::File before = m_doc->file;
                        a.bindings.push_back({ "", false, "Pad:LeftStick" });
                        Commit(before, "Add input");
                    }
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar();

            open = folds->GetBool(ImGui::GetID("open"), true);
            if (open) {
                int depth = 1;
                const bool composite = IsVector(a.type) || a.type == ActionType::Axis;
                if (composite) {
                    const char* title = a.type == ActionType::Axis ? "1D Axis" : a.type == ActionType::Vector2 ? "2D Vector" : "3D Vector";
                    if (Row("composite", title, 1, kCompositeBar, false).clicked) { StopListening(); m_sel.action = i; m_sel.binding = -1; }
                    depth = 2;
                }
                for (int j = 0; j < static_cast<int>(a.bindings.size()); ++j) {
                    ImGui::PushID(j);
                    const bool on = m_sel.action == i && m_sel.binding == j;
                    std::string label = BindingLabel(a.bindings[j], a.type);
                    if (on && m_listening) label = "Listening...";
                    if (Row("binding", label, depth, kBindingBar, on).clicked) { StopListening(); m_sel.action = i; m_sel.binding = j; }
                    ImGui::PopID();
                }
            }
            ImGui::PopID();
        }
    }

    void InputActionsPanel::DrawProperties() {
        Action* action = SelectedAction();
        const bool binding = action && m_sel.binding >= 0;
        Header(binding ? "Binding Properties" : action ? "Action Properties" : "Map Properties", false);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f * Unit(), 10.0f * Unit()));
        ImGui::BeginChild("body", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
        // Text buffers follow the selection (and undo / redo).
        std::string owner = std::to_string(m_sel.map) + "/" + std::to_string(m_sel.action);
        if (action) owner += action->name;
        else if (ActionMap* map = SelectedMap()) owner += map->name;
        if (owner != m_bufferOwner) {
            m_bufferOwner = owner;
            m_nameError.clear();
            m_nameBuffer[0] = m_noteBuffer[0] = '\0';
            if (action) {
                std::string notes;
                for (const std::string& n : action->notes) notes += (notes.empty() ? "" : "\n") + n;
                SDL_strlcpy(m_noteBuffer, notes.c_str(), sizeof(m_noteBuffer));
                SDL_strlcpy(m_nameBuffer, action->name.c_str(), sizeof(m_nameBuffer));
            }
            else if (ActionMap* map = SelectedMap()) {
                SDL_strlcpy(m_nameBuffer, map->name.c_str(), sizeof(m_nameBuffer));
            }
        }

        if (binding) DrawBindingProperties(*action, action->bindings[m_sel.binding]);
        else if (action) DrawActionProperties(*action);
        else if (ActionMap* map = SelectedMap()) DrawMapProperties(*map);
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    void InputActionsPanel::DrawMapProperties(ActionMap& map) {
        ImGui::TextUnformatted("Name");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##mapname", m_nameBuffer, sizeof(m_nameBuffer));
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const std::string name = m_nameBuffer;
            bool taken = false;
            for (const ActionMap& m : m_doc->file.maps) taken |= &m != &map && m.name == name;
            if (name.empty() || name.find_first_of("[]#") != std::string::npos || name.front() == ' ' || name.back() == ' ') {
                m_nameError = "Use a name without [ ] # or spaces at the ends.";
            }
            else if (taken) {
                m_nameError = "Another map has that name.";
            }
            else {
                const Controls::File before = m_doc->file;
                map.name = name;
                m_nameError.clear();
                Commit(before, "Rename action map");
                return;
            }
        }
        if (!m_nameError.empty()) ImGui::TextColored(kError, "%s", m_nameError.c_str());
        ImGui::Spacing();
        ImGui::TextWrapped("Maps group actions in this window. In code every action is Actions.<Name>, whichever map it is in.");
        ImGui::Spacing();
        if (ImGui::Button("Delete map and its actions")) DeleteSelected();
    }

    void InputActionsPanel::DrawActionProperties(Action& action) {
        const float field = 92.0f * Unit();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Name");
        ImGui::SameLine(field);
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##name", m_nameBuffer, sizeof(m_nameBuffer), ImGuiInputTextFlags_CharsNoBlank);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const std::string name = m_nameBuffer;
            if (!Controls::IsValidName(name)) m_nameError = "Letters, digits and _ only, not starting with a digit.";
            else if (NameTaken(name, &action)) m_nameError = "Another action has that name.";
            else {
                const Controls::File before = m_doc->file;
                action.name = name;
                m_nameError.clear();
                Commit(before, "Rename action");
                return;
            }
        }
        if (!m_nameError.empty()) ImGui::TextColored(kError, "%s", m_nameError.c_str());

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Type");
        ImGui::SameLine(field);
        ImGui::SetNextItemWidth(-1);
        const char* types[] = { "Button", "Axis", "2D Vector", "3D Vector" };
        int type = static_cast<int>(action.type);
        if (ImGui::Combo("##type", &type, types, 4) && type != static_cast<int>(action.type)) {
            const Controls::File before = m_doc->file;
            SetType(action, static_cast<ActionType>(type));
            Commit(before, "Change action type");
            return;
        }

        ImGui::Spacing();
        ImGui::TextUnformatted("Description (hover text in code)");
        const Controls::File before = m_doc->file;
        if (ImGui::InputTextMultiline("##notes", m_noteBuffer, sizeof(m_noteBuffer), ImVec2(-1, 58.0f * Unit()))) {
            action.notes.clear();
            const std::string text = m_noteBuffer;
            for (size_t from = 0; from < text.size();) {
                const size_t to = std::min(text.find('\n', from), text.size());
                if (to > from) action.notes.push_back(text.substr(from, to - from));
                from = to + 1;
            }
            Commit(before, "Edit description", "notes/" + action.name);
        }

        ImGui::Spacing();
        ImGui::SeparatorText("In code");
        std::string code;
        switch (action.type) {
        case ActionType::Button:  code = "if (Actions." + action.name + ".Pressed)"; break;
        case ActionType::Axis:    code = "float x = Actions." + action.name + ".Value;"; break;
        case ActionType::Vector2: code = "Vector2 v = Actions." + action.name + ".Value;"; break;
        case ActionType::Vector3: code = "Vector3 v = Actions." + action.name + ".Value;"; break;
        }
        ImGui::TextWrapped("%s", code.c_str());
        if (ImGui::Button("Copy")) ImGui::SetClipboardText(code.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Delete action")) DeleteSelected();
    }

    bool InputActionsPanel::InputCombo(const char* label, std::string& input, bool vector) {
        bool changed = false;
        if (ImGui::BeginCombo(label, Pretty(input).c_str(), ImGuiComboFlags_HeightLarge)) {
            if (ImGui::IsWindowAppearing()) { m_keyFilter[0] = '\0'; ImGui::SetKeyboardFocusHere(); }
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##filter", "Type to filter", m_keyFilter, sizeof(m_keyFilter));
            auto group = [&](const char* title, const std::vector<std::string>& list) {
                bool titled = false;
                for (const std::string& item : list) {
                    if (!vector && IsWholeStick(item)) continue;
                    if (vector && item.rfind("Pad:", 0) == 0 && IsStickAxis(item)) continue;
                    if (!ContainsNoCase(item, m_keyFilter)) continue;
                    if (!titled) { ImGui::SeparatorText(title); titled = true; }
                    const std::string shown = item.rfind("Pad:", 0) == 0 ? item.substr(4) : item;
                    if (ImGui::Selectable(shown.c_str(), item == input)) { input = item; changed = true; }
                }
                };
            static const std::vector<std::string> mouse = { "LeftClick", "RightClick", "MiddleClick" };
            group("Keyboard", KeyboardInputs());
            group("Mouse", mouse);
            group("Gamepad", Controls::GamepadInputs());
            ImGui::EndCombo();
        }
        return changed;
    }

    void InputActionsPanel::DrawBindingProperties(Action& action, Binding& binding) {
        const float field = 130.0f * Unit();
        auto label = [&](const char* text) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(text);
            ImGui::SameLine(field);
            ImGui::SetNextItemWidth(-1);
            };

        ImGui::SeparatorText("Binding");
        // The last piece of "Shift+W" is the key that triggers it; the rest are held.
        std::vector<std::string> holds = SplitCombo(binding.input);
        const std::string main = holds.back();
        holds.pop_back();
        auto join = [](const std::vector<std::string>& h, const std::string& m) {
            std::string s;
            for (const std::string& k : h) s += k + "+";
            return s + m;
            };

        label("Path");
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 70.0f * Unit());
        std::string picked = main;
        if (InputCombo("##path", picked, IsVector(action.type))) {
            StopListening();
            const bool pad = picked.rfind("Pad:", 0) == 0;
            Assign(binding, action.type, pad ? picked : join(holds, picked));
            return;
        }
        ImGui::SameLine();
        if (!m_listening) {
            m_overCancel = false;
            if (ImGui::Button("Listen", ImVec2(-1, 0))) StartListening();
        }
        else {
            if (ImGui::Button("Cancel", ImVec2(-1, 0))) StopListening();
            m_overCancel = ImGui::IsItemHovered();
        }
        if (m_listening)
            ImGui::TextColored(kWarn, "Press a key, click, or use the gamepad.\nFor a combo hold the keys, then let go. Esc cancels.");

        if (IsVector(action.type) && !IsWholeStick(binding.input)) {
            label("Composite Part");
            if (ImGui::BeginCombo("##part", binding.part.c_str())) {
                for (const char* part : Parts(action.type))
                    if (ImGui::Selectable(part, binding.part == part) && binding.part != part) {
                        const Controls::File before = m_doc->file;
                        binding.part = part;
                        Commit(before, "Change direction");
                    }
                ImGui::EndCombo();
            }
        }
        if (action.type == ActionType::Axis) {
            label("Direction");
            const char* directions[] = { "Positive (+1)", "Negative (-1)" };
            int d = binding.negative ? 1 : 0;
            if (ImGui::Combo("##direction", &d, directions, 2)) {
                const Controls::File before = m_doc->file;
                binding.negative = d == 1;
                Commit(before, "Change direction");
            }
        }

        if (!binding.input.empty() && main.rfind("Pad:", 0) != 0) {
            ImGui::Spacing();
            ImGui::SeparatorText("Hold together with");
            for (const char* mod : { "Ctrl", "Shift", "Alt" }) {
                auto at = std::find(holds.begin(), holds.end(), mod);
                bool on = at != holds.end();
                ImGui::BeginDisabled(main == mod);
                if (ImGui::Checkbox(mod, &on)) {
                    if (on) holds.insert(holds.begin(), mod);
                    else holds.erase(at);
                    Assign(binding, action.type, join(holds, main));
                    ImGui::EndDisabled();
                    return;
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
            }
            ImGui::NewLine();
            auto isMod = [](const std::string& k) { return k == "Ctrl" || k == "Shift" || k == "Alt" || k == "Shortcut"; };
            auto extra = std::find_if(holds.begin(), holds.end(), [&](const std::string& k) { return !isMod(k); });
            label("Other key");
            if (ImGui::BeginCombo("##other", extra == holds.end() ? "None" : extra->c_str(), ImGuiComboFlags_HeightLarge)) {
                std::string choice;
                bool chosen = false;
                if (ImGui::Selectable("None", extra == holds.end())) chosen = true;
                for (const std::string& k : KeyboardInputs())
                    if (!isMod(k) && k != main && ImGui::Selectable(k.c_str(), extra != holds.end() && *extra == k)) { choice = k; chosen = true; }
                ImGui::EndCombo();
                if (chosen) {
                    if (extra != holds.end()) holds.erase(extra);
                    if (!choice.empty()) holds.push_back(choice);
                    Assign(binding, action.type, join(holds, main));
                    return;
                }
            }
        }

        // The same input on two actions is allowed, but usually a mistake worth knowing about.
        if (!binding.input.empty()) {
            std::string users;
            for (const ActionMap& map : m_doc->file.maps)
                for (const Action& a : map.actions)
                    if (&a != &action && std::any_of(a.bindings.begin(), a.bindings.end(),
                        [&](const Binding& b) { return b.input == binding.input; }))
                        users += (users.empty() ? "" : ", ") + a.name;
            if (!users.empty()) ImGui::TextColored(kWarn, "Also used by: %s", users.c_str());
        }

        ImGui::Spacing();
        if (ImGui::Button("Delete input")) DeleteSelected();
    }

} // namespace Sage