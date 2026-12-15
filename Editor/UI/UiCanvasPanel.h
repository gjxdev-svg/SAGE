#pragma once

// Window > UI Editor. Edits the canvas files in Assets/UI (*.ui): a Hierarchy of widgets (search, icons, show/lock, drag to
// re-parent), a Scene view that follows the game's layout rules (rulers, pan and zoom, move and resize handles, snapping), and
// an Inspector for the selected widget (rect transform with anchor presets, widget properties, an attached script).
// Scripts load the same files with Canvas.Load("Name"); a widget's Script field names a UiScript class that runs on it.

#include "UI/UiCanvasModel.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace Sage {

    class UiCanvasPanel {
    public:
        explicit UiCanvasPanel(std::function<std::filesystem::path()> assetRoot) : m_assetRoot(std::move(assetRoot)) {}

        void Draw() {
            if (ImGui::IsWindowAppearing() && !ImGui::IsWindowDocked()) {   // opens at a usable size, in the middle of the main window
                const ImVec2 size(ImGui::GetFontSize() * 80.0f, ImGui::GetFontSize() * 42.0f);
                const ImGuiViewport* vp = ImGui::GetMainViewport();
                ImGui::SetWindowSize(size);
                ImGui::SetWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - size.x) * 0.5f, vp->Pos.y + (vp->Size.y - size.y) * 0.35f));
            }
            if (m_files.empty() || ImGui::IsWindowAppearing()) { RefreshFiles(); m_scriptsStale = true; }
            if (m_name.empty() && !m_files.empty() && !m_openedOnce) { m_openedOnce = true; Open(m_files.front()); }
            DrawToolbar();
            ImGui::Spacing();
            if (m_name.empty()) {
                ImGui::TextDisabled("No screen is open. Pick one from the list above, or press New to make a new one (they are saved in Assets/UI).");
                DrawNewPopup();
                return;
            }
            const float font = ImGui::GetFontSize();
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.115f, 0.120f, 0.138f, 1.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);
            ImGui::BeginChild("##uitree", ImVec2(font * 15.0f, 0), ImGuiChildFlags_Borders);
            PaneTitle("Hierarchy");
            DrawTree();
            ImGui::EndChild();
            ImGui::SameLine();
            const float inspectorWidth = font * 26.0f;
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.075f, 0.080f, 0.095f, 1.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::BeginChild("##uipreview", ImVec2(-inspectorWidth - ImGui::GetStyle().ItemSpacing.x, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            DrawPreview();
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::BeginChild("##uiinspector", ImVec2(0, 0), ImGuiChildFlags_Borders);
            PaneTitle("Inspector");
            DrawInspector();
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            DrawNewPopup();

            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                ImGuiIO& kio = ImGui::GetIO();
                if (kio.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) Save();
                if (!kio.WantTextInput && kio.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) { if (kio.KeyShift) Redo(); else Undo(); }
                if (!kio.WantTextInput && kio.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) Redo();
            }
            CommitUndo();
        }

        bool Dirty() const { return m_dirty; }

    private:
        using json = UiEdit::json;
        std::function<std::filesystem::path()> m_assetRoot;
        std::vector<std::string> m_files;
        std::string m_name;
        json m_doc;
        std::vector<int> m_sel;          // path of the selected widget; empty = the canvas itself
        bool m_dirty = false;
        int m_resolution = 0;
        float m_zoom = 0.0f;             // 0 = fit
        char m_newName[64] = "";
        bool m_openNew = false;
        std::string m_status;
        std::vector<UiEdit::Item> m_items;
        std::vector<int> m_dragPath;
        bool m_openedOnce = false;
        // scene view
        int    m_tool = 0;               // 0 select / move / resize, 1 hand (pan)
        bool   m_snap = false;
        int    m_snapSize = 8;
        ImVec2 m_pan = ImVec2(0, 0);     // the canvas's offset from the centre of the scene view, in pixels
        int    m_activeHandle = 0;       // the resize handle being dragged (UiEdit::HandleBits), 0 = none
        bool   m_resizing = false, m_moving = false;
        json   m_dragStart;              // the dragged widget as it was when the drag began
        UiEdit::R m_dragBounds;          // and where it was laid out
        ImVec2 m_dragTotal = ImVec2(0, 0);   // mouse travel since then, in canvas units
        // hierarchy
        char   m_filter[64] = "";
        // scripts
        std::vector<std::string> m_scripts;
        bool   m_scriptsStale = true;
        char   m_newScript[64] = "";
        // undo: the whole document is small, so a step is just a copy of it
        std::vector<json> m_undo, m_redo;
        json   m_committed;              // the document as of the last undo step
        bool   m_changed = false;
        int    m_insertAfter = -1;       // "+ Add widget" next to the selection: where to insert (-1 = at the end)

        struct V2f { float x, y; };
        static constexpr int kResCount = 5;
        static V2f Res(int i) {
            static const float r[kResCount][2] = { { 1280, 720 }, { 1920, 1080 }, { 1024, 768 }, { 844, 390 }, { 390, 844 } };
            return { r[i][0], r[i][1] };
        }

        std::filesystem::path Dir() const { return m_assetRoot() / "UI"; }
        std::filesystem::path FileOf(const std::string& name) const { return Dir() / (name + ".ui"); }

        void RefreshFiles() {
            m_files.clear();
            std::error_code ec;
            if (std::filesystem::is_directory(Dir(), ec))
                for (const auto& e : std::filesystem::directory_iterator(Dir(), ec))
                    if (e.is_regular_file() && e.path().extension() == ".ui") m_files.push_back(e.path().stem().string());
            std::sort(m_files.begin(), m_files.end());
        }

    public:
        void Open(const std::string& name) {
            std::ifstream in(FileOf(name));
            if (!in) { m_status = "Could not open " + name + ".ui"; return; }
            try { m_doc = json::parse(in); }
            catch (const std::exception& e) { m_status = std::string("Not a valid canvas file: ") + e.what(); return; }
            if (!m_doc.contains("widgets")) m_doc["widgets"] = json::array();
            m_name = name; m_sel.clear(); m_dirty = false; m_status.clear();
            m_undo.clear(); m_redo.clear(); m_committed = m_doc; m_changed = false;
        }
    private:

        void Save() {
            if (m_name.empty()) return;
            std::error_code ec;
            std::filesystem::create_directories(Dir(), ec);
            std::ofstream out(FileOf(m_name));
            if (!out) { m_status = "Could not write " + m_name + ".ui"; return; }
            m_doc["name"] = m_doc.value("name", m_name);
            out << m_doc.dump(2);
            m_dirty = false;
            m_status = "Saved " + m_name + ".ui";
        }

        void Touch() { m_dirty = true; m_changed = true; m_status.clear(); }

        // One undo step per finished gesture: a whole drag, or a whole stretch of typing, is one step.
        void CommitUndo(bool force = false) {
            if (!m_changed) return;
            if (!force && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsAnyItemActive())) return;
            m_changed = false;
            if (m_doc == m_committed) return;
            m_undo.push_back(m_committed);
            if (m_undo.size() > 100) m_undo.erase(m_undo.begin());
            m_redo.clear();
            m_committed = m_doc;
        }
        void RestoreDoc(const json& d) {
            m_doc = d; m_committed = d; m_changed = false; m_dirty = true;
            if (!m_sel.empty() && !UiEdit::Resolve(m_doc, m_sel)) m_sel.clear();
        }
        void Undo() { CommitUndo(true); if (m_undo.empty()) return; m_redo.push_back(m_doc); const json d = m_undo.back(); m_undo.pop_back(); RestoreDoc(d); m_status = "Undone"; }
        void Redo() { CommitUndo(true); if (m_redo.empty()) return; m_undo.push_back(m_doc); const json d = m_redo.back(); m_redo.pop_back(); RestoreDoc(d); m_status = "Redone"; }

        std::filesystem::path ScriptsDir() const { return m_assetRoot().parent_path() / "Scripts"; }

        // UiScript classes found in the project's C# files
        void RefreshScripts() {
            m_scripts.clear();
            std::error_code ec;
            if (std::filesystem::is_directory(ScriptsDir(), ec))
                for (const auto& e : std::filesystem::recursive_directory_iterator(ScriptsDir(), ec)) {
                    if (!e.is_regular_file() || e.path().extension() != ".cs") continue;
                    const std::string name = e.path().string();
                    if (name.find("/obj/") != std::string::npos || name.find("\\obj\\") != std::string::npos || name.find("/bin/") != std::string::npos) continue;
                    std::ifstream in(e.path());
                    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                    for (const std::string& c : UiEdit::FindUiScripts(text)) m_scripts.push_back(c);
                }
            std::sort(m_scripts.begin(), m_scripts.end());
            m_scripts.erase(std::unique(m_scripts.begin(), m_scripts.end()), m_scripts.end());
            m_scriptsStale = false;
        }
        bool CreateScript(const std::string& className, std::string& problem) {
            std::string clean;
            for (char c : className) if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') clean += c;
            if (clean.empty() || std::isdigit(static_cast<unsigned char>(clean[0]))) { problem = "Use letters, digits and _ (not starting with a digit)."; return false; }
            std::error_code ec;
            std::filesystem::create_directories(ScriptsDir(), ec);
            const std::filesystem::path file = ScriptsDir() / (clean + ".cs");
            if (std::filesystem::exists(file, ec)) { problem = clean + ".cs already exists."; return false; }
            std::ofstream out(file);
            if (!out) { problem = "Could not write " + clean + ".cs."; return false; }
            out << UiEdit::NewUiScriptSource(clean);
            m_scripts.push_back(clean);
            std::sort(m_scripts.begin(), m_scripts.end());
            return true;
        }

        // a small coloured icon per widget type, used by the hierarchy and the inspector
        static void TypeBadge(ImDrawList* dl, ImVec2 p, float size, const std::string& type) {
            struct B { const char* type; ImU32 col; };
            static const B k[] = {
                { "Panel", IM_COL32(78, 98, 140, 255) },  { "ScrollView", IM_COL32(78, 98, 140, 255) }, { "TabView", IM_COL32(78, 98, 140, 255) },
                { "Label", IM_COL32(120, 120, 130, 255) }, { "Button", IM_COL32(60, 130, 200, 255) },
                { "Image", IM_COL32(60, 150, 110, 255) },  { "ProgressBar", IM_COL32(190, 130, 50, 255) }, { "Slider", IM_COL32(190, 130, 50, 255) },
                { "Toggle", IM_COL32(150, 90, 190, 255) }, { "Stepper", IM_COL32(150, 90, 190, 255) },
                { "InputField", IM_COL32(60, 130, 160, 255) }, { "Dropdown", IM_COL32(60, 130, 160, 255) }, { "ListBox", IM_COL32(60, 130, 160, 255) },
                { "Separator", IM_COL32(100, 100, 110, 255) }, { "Spacer", IM_COL32(100, 100, 110, 255) }, { "Joystick", IM_COL32(190, 80, 90, 255) } };
            ImU32 col = IM_COL32(100, 100, 110, 255);
            for (const B& b : k) if (type == b.type) { col = b.col; break; }
            dl->AddRectFilled(p, ImVec2(p.x + size, p.y + size), col, size * 0.2f);
            const ImU32 w = IM_COL32(255, 255, 255, 235), soft = IM_COL32(255, 255, 255, 110);
            const float th = std::max(1.0f, size * 0.09f);
            auto P = [&](float x, float y) { return ImVec2(p.x + size * x, p.y + size * y); };
            if (type == "Panel") dl->AddRect(P(.22f, .24f), P(.78f, .76f), w, 1.0f, 0, th);
            else if (type == "ScrollView") { dl->AddRect(P(.2f, .22f), P(.8f, .78f), w, 1.0f, 0, th); dl->AddLine(P(.66f, .34f), P(.66f, .66f), w, th); }
            else if (type == "TabView") { dl->AddRect(P(.2f, .36f), P(.8f, .78f), w, 1.0f, 0, th); dl->AddRectFilled(P(.2f, .22f), P(.46f, .36f), w); }
            else if (type == "Label") { const float fs = size * 0.78f; const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, "T"); dl->AddText(ImGui::GetFont(), fs, ImVec2(p.x + (size - ts.x) * 0.5f, p.y + (size - ts.y) * 0.5f), w, "T"); }
            else if (type == "Button") { dl->AddRectFilled(P(.16f, .32f), P(.84f, .68f), soft, size * 0.1f); dl->AddRect(P(.16f, .32f), P(.84f, .68f), w, size * 0.1f, 0, th); dl->AddLine(P(.34f, .5f), P(.66f, .5f), w, th); }
            else if (type == "Image") { dl->AddRect(P(.18f, .24f), P(.82f, .76f), w, 1.0f, 0, th); dl->AddTriangleFilled(P(.28f, .68f), P(.46f, .42f), P(.64f, .68f), w); dl->AddCircleFilled(P(.66f, .38f), size * 0.07f, w); }
            else if (type == "ProgressBar") { dl->AddRect(P(.14f, .4f), P(.86f, .6f), w, 1.0f, 0, th); dl->AddRectFilled(P(.14f, .4f), P(.5f, .6f), w); }
            else if (type == "Slider") { dl->AddLine(P(.14f, .5f), P(.86f, .5f), soft, th * 1.4f); dl->AddCircleFilled(P(.56f, .5f), size * 0.14f, w); }
            else if (type == "Toggle") { dl->AddRect(P(.14f, .34f), P(.86f, .66f), w, size * 0.16f, 0, th); dl->AddCircleFilled(P(.68f, .5f), size * 0.1f, w); }
            else if (type == "InputField") { dl->AddRect(P(.14f, .34f), P(.86f, .66f), w, 1.0f, 0, th); dl->AddLine(P(.3f, .42f), P(.3f, .58f), w, th); }
            else if (type == "Stepper") { dl->AddLine(P(.16f, .5f), P(.38f, .5f), w, th); dl->AddLine(P(.62f, .5f), P(.84f, .5f), w, th); dl->AddLine(P(.73f, .39f), P(.73f, .61f), w, th); }
            else if (type == "Dropdown") { dl->AddRect(P(.14f, .32f), P(.86f, .68f), w, 1.0f, 0, th); dl->AddTriangleFilled(P(.56f, .45f), P(.76f, .45f), P(.66f, .59f), w); }
            else if (type == "ListBox") { for (float y : { .3f, .5f, .7f }) dl->AddLine(P(.22f, y), P(.78f, y), w, th); }
            else if (type == "Separator") dl->AddLine(P(.14f, .5f), P(.86f, .5f), w, th * 1.3f);
            else if (type == "Spacer") { for (float x : { .26f, .5f, .74f }) dl->AddCircleFilled(P(x, .5f), size * 0.06f, w); }
            else if (type == "Joystick") { dl->AddCircle(P(.5f, .5f), size * 0.3f, w, 0, th); dl->AddCircleFilled(P(.5f, .5f), size * 0.1f, w); }
            else { const ImVec2 ts = ImGui::CalcTextSize("?"); dl->AddText(ImVec2(p.x + (size - ts.x) * 0.5f, p.y + (size - ts.y) * 0.5f), w, "?"); }
        }

        // one plain sentence per widget type, shown in the Add menu
        static const char* TypeHelp(const std::string& t) {
            if (t == "Panel") return "a box; holds other widgets";
            if (t == "Label") return "some text";
            if (t == "Button") return "click it to do something";
            if (t == "Image") return "a picture";
            if (t == "ProgressBar") return "a bar that fills up";
            if (t == "Slider") return "drag a handle to pick a number";
            if (t == "Toggle") return "an on/off checkbox";
            if (t == "InputField") return "the player types text here";
            if (t == "Stepper") return "a number with - and + buttons";
            if (t == "Dropdown") return "pick one from a list";
            if (t == "ListBox") return "a list you can scroll and pick from";
            if (t == "ScrollView") return "a box that scrolls";
            if (t == "TabView") return "pages with tabs";
            if (t == "Separator") return "a thin dividing line";
            if (t == "Spacer") return "empty space for layouts";
            if (t == "Joystick") return "on-screen stick for touch";
            return "";
        }
        static bool IsContainer(const std::string& t) { return t == "Panel" || t == "ScrollView" || t == "TabView"; }

        // what a property does, for the tooltip on its name
        static const char* PropHelp(const std::string& n) {
            if (n == "Name") return "Scripts find this widget by its name, so give important widgets a short, unique one (like \"playButton\").";
            if (n == "Anchor") return "Which point of the parent the widget sticks to. Pick a corner to keep it in that corner on every screen size.";
            if (n == "Offset") return "How far the widget sits from its anchor point, in canvas units. You can also just drag it in the middle view.";
            if (n == "Size") return "Width and height. 0 means \"as big as the contents need\".";
            if (n == "MinSize") return "The widget will never be smaller than this. 0 = no minimum.";
            if (n == "MaxSize") return "The widget will never be bigger than this. 0 = no limit.";
            if (n == "Layout") return "Arranges the children for you: in a column (Vertical), a row (Horizontal) or a grid. None = you place them yourself.";
            if (n == "Spacing") return "The gap between children when a layout is on.";
            if (n == "Padding") return "The space between this widget's edge and its children.";
            if (n == "GridColumns") return "How many columns when Layout is Grid.";
            if (n == "ChildAlign") return "Where the children sit inside a layout: start, middle or end.";
            if (n == "Opacity") return "1 = solid, 0 = invisible. Children fade with it.";
            if (n == "Order") return "Higher numbers are drawn on top of lower ones.";
            if (n == "Tooltip") return "Text shown when the player hovers the widget.";
            if (n == "BlocksPointer") return "On: clicks stop at this widget. Off: clicks pass through to whatever is behind it.";
            if (n == "Fill") return "The background colour. Untick to have none.";
            if (n == "FontSize") return "Text size. 0 = use the theme's size.";
            if (n == "Picture") return "The name of an image in Assets. The editor can't browse for it yet, so type the file name.";
            if (n == "Script") return "A C# class (made from UiScript) that runs on this widget when the screen loads.";
            return nullptr;
        }

        static void PaneTitle(const char* title) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float h = ImGui::GetFontSize() * 1.5f;
            const float w = ImGui::GetContentRegionAvail().x;
            dl->AddRectFilled(ImVec2(p.x - 8, p.y - 8), ImVec2(p.x + w + 8, p.y + h - 2), IM_COL32(32, 34, 42, 255));
            dl->AddLine(ImVec2(p.x - 8, p.y + h - 2), ImVec2(p.x + w + 8, p.y + h - 2), IM_COL32(60, 64, 76, 255));
            dl->AddText(ImVec2(p.x + 2, p.y + (h - ImGui::GetFontSize()) * 0.5f - 3), IM_COL32(200, 204, 214, 255), title);
            ImGui::Dummy(ImVec2(0, h));
        }

        // a toolbar toggle: filled when on
        static bool ToolButton(const char* label, bool on, const char* tip = nullptr) {
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.42f, 0.78f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.48f, 0.85f, 1.0f));
            }
            const bool clicked = ImGui::Button(label);
            if (on) ImGui::PopStyleColor(2);
            if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
            return clicked;
        }

        // ---- toolbar ----
        void DrawToolbar() {
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.0f);
            if (ImGui::BeginCombo("##uifile", m_name.empty() ? "(no canvas)" : (m_name + (m_dirty ? " *" : "")).c_str())) {
                for (const std::string& f : m_files)
                    if (ImGui::Selectable(f.c_str(), f == m_name)) Open(f);
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("New")) { m_newName[0] = 0; m_openNew = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Make a new, empty screen");
            ImGui::SameLine();
            ImGui::BeginDisabled(m_name.empty());
            if (m_dirty) { ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.50f, 0.30f, 1.0f)); }
            if (ImGui::Button("Save")) Save();
            if (m_dirty) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip(m_dirty ? "You have unsaved changes. Save writes Assets/UI/%s.ui (Ctrl+S)" : "Nothing to save yet (Ctrl+S)", m_name.c_str());
            ImGui::SameLine();
            if (ImGui::Button("Revert")) Open(m_name);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Throw away unsaved changes and reload the file");
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::BeginDisabled(m_undo.empty() && !m_changed);
            if (ImGui::Button("Undo")) Undo();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Undo the last change (Ctrl+Z)");
            ImGui::SameLine();
            ImGui::BeginDisabled(m_redo.empty());
            if (ImGui::Button("Redo")) Redo();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Put back what you just undid (Ctrl+Shift+Z)");
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            if (ToolButton("Select", m_tool == 0, "Click widgets to select them, drag to move, drag the squares to resize (Q)")) m_tool = 0;
            ImGui::SameLine();
            if (ToolButton("Pan", m_tool == 1, "Drag to slide the view around (E). Middle mouse, or Space + drag, also pans")) m_tool = 1;
            ImGui::SameLine();
            if (ToolButton("Snap", m_snap, "When on, widgets jump to a grid as you move or resize them")) m_snap = !m_snap;
            if (m_snap) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.6f);
                if (ImGui::DragInt("##snapsize", &m_snapSize, 0.25f, 1, 128, "%d")) m_snapSize = std::max(1, m_snapSize);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Size of the grid squares, in canvas units. Drag to change");
            }
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
            static const char* kRes[kResCount] = { "1280 x 720", "1920 x 1080", "1024 x 768", "844 x 390 (phone, landscape)", "390 x 844 (phone, portrait)" };
            if (ImGui::BeginCombo("##uires", kRes[m_resolution])) {
                for (int i = 0; i < kResCount; ++i) if (ImGui::Selectable(kRes[i], i == m_resolution)) { m_resolution = i; m_zoom = 0.0f; m_pan = ImVec2(0, 0); }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.0f);
            const char* zoomText = m_zoom <= 0.0f ? "Fit" : nullptr;
            char buf[16]; if (!zoomText) { std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(m_zoom * 100.0f + 0.5f)); zoomText = buf; }
            if (ImGui::BeginCombo("##uizoom", zoomText)) {
                if (ImGui::Selectable("Fit", m_zoom <= 0.0f)) { m_zoom = 0.0f; m_pan = ImVec2(0, 0); }
                for (float z : { 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f }) {
                    char l[16]; std::snprintf(l, sizeof(l), "%d%%", static_cast<int>(z * 100.0f));
                    if (ImGui::Selectable(l, m_zoom == z)) { m_zoom = z; m_pan = ImVec2(0, 0); }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Zoom the view. Fit shows the whole screen. The mouse wheel zooms too");
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("?")) ImGui::OpenPopup("##uihelp");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How does this editor work?");
            DrawHelpPopup();
            if (!m_status.empty()) { ImGui::SameLine(); ImGui::TextDisabled("%s", m_status.c_str()); }
        }
        void DrawHelpPopup() {
            if (!ImGui::BeginPopup("##uihelp")) return;
            const float fh = ImGui::GetFontSize();
            ImGui::PushTextWrapPos(fh * 34.0f);
            ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "Making a menu or HUD in four steps");
            ImGui::Spacing();
            ImGui::TextWrapped("1.  A screen is one file in Assets/UI (like Pause or Title). Pick one at the top left, or press New.");
            ImGui::TextWrapped("2.  Put things on it with + Add widget (left), or right-click a widget in the list to add something inside it. Buttons, text, pictures, sliders...");
            ImGui::TextWrapped("3.  Click a widget in the middle to select it. Drag it to move it; drag the little squares to resize. The Inspector on the right changes its text, colours and position.");
            ImGui::TextWrapped("4.  Press Save. The game shows it with Canvas.Load(\"Name\"). To make a button do something, give it a Name, then pick or create a Script in the Inspector.");
            ImGui::Spacing();
            ImGui::TextDisabled("Mouse wheel zooms. Space + drag (or the Pan tool) slides the view. F fits the screen. Ctrl+Z undoes. Ctrl+D duplicates. Delete removes. Arrow keys nudge (Shift = 10).");
            ImGui::PopTextWrapPos();
            ImGui::EndPopup();
        }

        void DrawNewPopup() {
            if (m_openNew) { ImGui::OpenPopup("New canvas"); m_openNew = false; }
            if (ImGui::BeginPopupModal("New canvas", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::TextUnformatted("Name of the canvas");
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                const bool enter = ImGui::InputText("##newcanvas", m_newName, sizeof(m_newName), ImGuiInputTextFlags_EnterReturnsTrue);
                std::string name = m_newName;
                for (char& c : name) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ' ')) c = '_';
                const bool ok = !name.empty() && !std::filesystem::exists(FileOf(name));
                if (!ok && !name.empty()) ImGui::TextColored(ImVec4(0.9f, 0.5f, 0.4f, 1), "A canvas with that name exists already");
                ImGui::BeginDisabled(!ok);
                if (ImGui::Button("Create") || (enter && ok)) {
                    m_doc = UiEdit::NewCanvas(name); m_name = name; m_sel.clear();
                    Save(); RefreshFiles();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
        }

        // ---- tree ----
        bool AnyMatch() const {
            if (!m_doc.contains("widgets")) return false;
            for (const json& w : m_doc["widgets"]) if (UiEdit::WidgetMatches(w, m_filter)) return true;
            return false;
        }

        void DrawTree() {
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##treefilter", "Search", m_filter, sizeof(m_filter));
            ImGui::Spacing();
            const bool filtering = m_filter[0] != 0;
            const bool canvasSel = m_sel.empty();
            ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Leaf;
            if (canvasSel) f |= ImGuiTreeNodeFlags_Selected;
            ImGui::TreeNodeEx("##canvasnode", f, "%s", "");
            if (ImGui::IsItemClicked()) m_sel.clear();
            {   // the canvas row: a screen glyph and its name
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 r0 = ImGui::GetItemRectMin();
                const float fh = ImGui::GetFontSize();
                const ImVec2 b0(r0.x + fh * 1.3f, r0.y + 2.0f);
                dl->AddRect(b0, ImVec2(b0.x + fh * 1.1f, b0.y + fh * 0.85f), IM_COL32(190, 196, 210, 255), 2.0f);
                dl->AddText(ImVec2(b0.x + fh * 1.5f, r0.y), IM_COL32(230, 232, 240, 255), (m_name + " (canvas)").c_str());
            }
            ImGui::TreePop();
            ImGui::Indent(ImGui::GetFontSize() * 0.4f);
            std::vector<int> path;
            DrawList(m_doc["widgets"], path, filtering);
            if (m_doc["widgets"].empty() || (filtering && !AnyMatch())) {
                ImGui::Spacing();
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextDisabled("%s", filtering ? "Nothing matches that search." : "This screen is empty. Press + Add widget below to put a button, some text or a picture on it.");
                ImGui::PopTextWrapPos();
            }
            ImGui::Unindent(ImGui::GetFontSize() * 0.4f);
            // dropping on empty space moves a widget out to the canvas
            ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, std::max(ImGui::GetFontSize() * 2.0f, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeight() * 2.0f)));
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("UIWIDGET")) {
                    const std::vector<int> from(static_cast<const int*>(pl->Data), static_cast<const int*>(pl->Data) + pl->DataSize / sizeof(int));
                    const std::vector<int> now = UiEdit::ReparentWidget(m_doc, from, {});
                    if (!now.empty()) { m_sel = now; Touch(); }
                }
                ImGui::EndDragDropTarget();
            }
            if (ImGui::BeginPopupContextWindow("##treebg", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
                m_pendingParent.clear(); m_insertAfter = -1;
                AddMenu(nullptr);
                ImGui::EndPopup();
            }
            if (ImGui::Button("+ Add widget", ImVec2(-FLT_MIN, 0))) {
                // a box takes the new widget inside it; anything else gets it next to it
                m_pendingParent = m_sel; m_insertAfter = -1;
                if (!m_sel.empty()) {
                    json* cur = UiEdit::Resolve(m_doc, m_sel);
                    if (cur && !IsContainer(cur->value("type", std::string("Panel")))) { m_insertAfter = m_sel.back(); m_pendingParent.pop_back(); }
                }
                ImGui::OpenPopup("##addroot");
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add a button, text, picture... to the screen");
            if (ImGui::BeginPopup("##addroot")) { AddMenu(m_pendingParent.empty() ? nullptr : UiEdit::Resolve(m_doc, m_pendingParent)); ImGui::EndPopup(); }
        }

        static void CollectNames(const json& list, std::vector<std::string>& out) {
            if (!list.is_array()) return;
            for (const json& w : list) {
                if (w.contains("props") && w["props"].contains("Name") && w["props"]["Name"].is_string()) out.push_back(w["props"]["Name"].get<std::string>());
                if (w.contains("children")) CollectNames(w["children"], out);
            }
        }
        // "button1", "button2"...: every new widget starts with a name a script can look for
        std::string FreshName(const std::string& type) {
            std::vector<std::string> used; CollectNames(m_doc["widgets"], used);
            std::string base = type; for (char& c : base) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (int n = 1;; ++n) {
                const std::string cand = base + std::to_string(n);
                if (std::find(used.begin(), used.end(), cand) == used.end()) return cand;
            }
        }

        // Adds as a child of `parent` (null = the canvas), at the end or right after m_insertAfter.
        void AddMenu(json* parent) {
            ImGui::TextDisabled("%s", parent ? "Add inside the selected widget" : (m_insertAfter >= 0 ? "Add next to the selected widget" : "Add to the screen"));
            for (const std::string& t : UiEdit::WidgetTypes())
                if (ImGui::MenuItem(t.c_str(), TypeHelp(t))) {
                    json* list = parent ? &(*parent)["children"] : &m_doc["widgets"];
                    if (!list->is_array()) *list = json::array();
                    json nw = UiEdit::NewWidget(t);
                    UiEdit::SetProp(nw, t, "Name", FreshName(t));
                    bool free = !parent;
                    if (parent) { const std::string pt = parent->value("type", std::string("Panel")); const std::string lay = UiEdit::Str(*parent, pt, "Layout"); free = lay.empty() || lay == "None"; }
                    if (free) UiEdit::SetProp(nw, t, "Anchor", "Center");   // lands in the middle where you can see it
                    int at = static_cast<int>(list->size());
                    if (m_insertAfter >= 0 && m_insertAfter < at) at = m_insertAfter + 1;
                    list->insert(list->begin() + at, std::move(nw));
                    m_sel = parent || !m_pendingParent.empty() ? m_pendingParent : std::vector<int>();
                    m_sel.push_back(at);
                    m_insertAfter = -1;
                    Touch();
                }
        }
        std::vector<int> m_pendingParent;

        void DrawList(json& list, std::vector<int>& path, bool filtering) {
            if (!list.is_array()) return;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float fh = ImGui::GetFontSize();
            for (int i = 0; i < static_cast<int>(list.size()); ++i) {
                json& w = list[static_cast<size_t>(i)];
                if (filtering && !UiEdit::WidgetMatches(w, m_filter)) continue;
                path.push_back(i);
                const std::string type = w.value("type", std::string("Panel"));
                const std::string name = UiEdit::Str(w, type, "Name");
                const bool hasKids = w.contains("children") && !w["children"].empty();
                const bool hidden = w.value("hidden", false), locked = w.value("locked", false);
                const bool hasScript = !UiEdit::Str(w, type, "Script").empty();
                ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
                if (!hasKids) f |= ImGuiTreeNodeFlags_Leaf;
                if (path == m_sel) f |= ImGuiTreeNodeFlags_Selected;
                if (filtering) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
                const bool open = ImGui::TreeNodeEx(("##n" + PathId(path)).c_str(), f, "%s", "");
                const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
                const bool rowHovered = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) m_sel = path;
                // drag a widget onto another to move it inside
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                    ImGui::SetDragDropPayload("UIWIDGET", path.data(), path.size() * sizeof(int));
                    ImGui::TextUnformatted((type + (name.empty() ? "" : "  " + name)).c_str());
                    ImGui::EndDragDropSource();
                }
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("UIWIDGET")) {
                        const std::vector<int> from(static_cast<const int*>(pl->Data), static_cast<const int*>(pl->Data) + pl->DataSize / sizeof(int));
                        const std::vector<int> now = UiEdit::ReparentWidget(m_doc, from, path);
                        if (!now.empty()) { m_sel = now; Touch(); ImGui::EndDragDropTarget(); if (open) ImGui::TreePop(); path.pop_back(); return; }
                    }
                    ImGui::EndDragDropTarget();
                }
                // the row: type badge, name, a script mark, and the show / lock toggles on the right
                const float textX = r0.x + fh * 1.35f;
                const float y = r0.y + (r1.y - r0.y - fh) * 0.5f;
                TypeBadge(dl, ImVec2(textX, r0.y + (r1.y - r0.y - fh * 0.95f) * 0.5f), fh * 0.95f, type);
                const ImU32 textCol = hidden ? IM_COL32(120, 124, 134, 255) : name.empty() ? IM_COL32(160, 165, 178, 255) : IM_COL32(226, 229, 238, 255);
                const std::string label = name.empty() ? type : name;
                dl->AddText(ImVec2(textX + fh * 1.25f, y), textCol, label.c_str());
                if (hasScript) {
                    const float tw = ImGui::CalcTextSize(label.c_str()).x;
                    dl->AddText(ImVec2(textX + fh * 1.25f + tw + fh * 0.4f, y), IM_COL32(110, 200, 140, 255), "{ }");
                }
                const bool show = rowHovered || hidden || locked;
                if (show) {
                    const float right = r1.x - fh * 0.35f;
                    const ImVec2 lockC(right - fh * 0.55f, (r0.y + r1.y) * 0.5f), eyeC(right - fh * 1.75f, (r0.y + r1.y) * 0.5f);
                    // eye: hidden in the scene view only (the widget's Visible stays as it is)
                    dl->AddEllipse(eyeC, ImVec2(fh * 0.42f, fh * 0.26f), hidden ? IM_COL32(110, 114, 124, 255) : IM_COL32(200, 205, 215, 255), 0.0f, 16, 1.4f);
                    if (!hidden) dl->AddCircleFilled(eyeC, fh * 0.12f, IM_COL32(200, 205, 215, 255));
                    else dl->AddLine(ImVec2(eyeC.x - fh * 0.4f, eyeC.y + fh * 0.3f), ImVec2(eyeC.x + fh * 0.4f, eyeC.y - fh * 0.3f), IM_COL32(110, 114, 124, 255), 1.4f);
                    // lock: not selectable or movable in the scene view
                    const ImU32 lc = locked ? IM_COL32(240, 190, 90, 255) : IM_COL32(150, 154, 166, 255);
                    dl->AddRectFilled(ImVec2(lockC.x - fh * 0.28f, lockC.y - fh * 0.05f), ImVec2(lockC.x + fh * 0.28f, lockC.y + fh * 0.30f), lc, 2.0f);
                    dl->AddBezierCubic(ImVec2(lockC.x - fh * 0.17f, lockC.y - fh * 0.05f), ImVec2(lockC.x - fh * 0.17f, lockC.y - fh * 0.42f), ImVec2(lockC.x + fh * 0.17f, lockC.y - fh * 0.42f), ImVec2(lockC.x + fh * 0.17f, lockC.y - fh * 0.05f), lc, 1.4f);
                    const ImVec2 mouse = ImGui::GetIO().MousePos;
                    auto hit = [&](ImVec2 c) { return std::abs(mouse.x - c.x) < fh * 0.55f && mouse.y >= r0.y && mouse.y < r1.y; };
                    if (rowHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                        if (hit(eyeC))  { if (hidden) w.erase("hidden"); else w["hidden"] = true; m_sel = path; Touch(); }
                        else if (hit(lockC)) { if (locked) w.erase("locked"); else w["locked"] = true; m_sel = path; Touch(); }
                    }
                }
                if (ImGui::BeginPopupContextItem()) {
                    m_sel = path;
                    m_pendingParent = path; m_insertAfter = -1;
                    if (ImGui::BeginMenu("Add inside")) { AddMenu(&w); ImGui::EndMenu(); }
                    if (ImGui::MenuItem("Duplicate", "Ctrl+D")) { Duplicate(path); }
                    if (ImGui::MenuItem("Move up", nullptr, false, i > 0)) { Move(path, -1); }
                    if (ImGui::MenuItem("Move down", nullptr, false, i + 1 < static_cast<int>(list.size()))) { Move(path, +1); }
                    if (type == "TabView" && ImGui::MenuItem("Add tab")) { AddTab(w); }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Delete", "Del")) { Delete(path); ImGui::EndPopup(); if (open) ImGui::TreePop(); path.pop_back(); return; }
                    ImGui::EndPopup();
                }
                if (open) {
                    if (hasKids) DrawList(w["children"], path, filtering);
                    ImGui::TreePop();
                }
                path.pop_back();
            }
        }

        static std::string PathId(const std::vector<int>& p) { std::string s; for (int i : p) s += std::to_string(i) + "."; return s; }

        void Delete(const std::vector<int>& path) {
            json* list = UiEdit::SiblingList(m_doc, path);
            if (!list) return;
            list->erase(list->begin() + path.back());
            m_sel.clear();
            Touch();
        }
        void Duplicate(const std::vector<int>& path) {
            json* list = UiEdit::SiblingList(m_doc, path);
            if (!list) return;
            json copy = (*list)[static_cast<size_t>(path.back())];
            list->insert(list->begin() + path.back() + 1, copy);
            m_sel = path; m_sel.back() += 1;
            Touch();
        }
        void Move(const std::vector<int>& path, int delta) {
            json* list = UiEdit::SiblingList(m_doc, path);
            const int to = path.back() + delta;
            if (!list || to < 0 || to >= static_cast<int>(list->size())) return;
            std::swap((*list)[static_cast<size_t>(path.back())], (*list)[static_cast<size_t>(to)]);
            m_sel = path; m_sel.back() = to;
            Touch();
        }
        void AddTab(json& tabView) {
            json titles = UiEdit::Value(tabView, "TabView", "Titles");
            titles.push_back("Tab " + std::to_string(titles.size() + 1));
            UiEdit::SetProp(tabView, "TabView", "Titles", titles);
            tabView["children"].push_back(UiEdit::NewTabPage());
            Touch();
        }

        // ---- preview ----
        static ImU32 Col(float r, float g, float b, float a, float opacity) {
            return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a * opacity));
        }
        static ImU32 ColV(const json& c, float opacity, float fr, float fg, float fb, float fa) {
            if (c.is_array() && c.size() >= 4) return Col(c[0].get<float>(), c[1].get<float>(), c[2].get<float>(), c[3].get<float>(), opacity);
            return Col(fr, fg, fb, fa, opacity);
        }

        // is this widget (or one of its parents) hidden in the scene view?
        bool EditorHidden(const std::vector<int>& path) {
            std::vector<int> p;
            for (int i : path) { p.push_back(i); json* w = UiEdit::Resolve(m_doc, p); if (w && w->value("hidden", false)) return true; }
            return false;
        }
        bool EditorLocked(const std::vector<int>& path) {
            std::vector<int> p;
            for (int i : path) { p.push_back(i); json* w = UiEdit::Resolve(m_doc, p); if (w && w->value("locked", false)) return true; }
            return false;
        }
        // children of a layout panel are placed by it: they cannot be dragged or resized freely
        bool FreePlacement(const std::vector<int>& path) {
            if (path.size() <= 1) return true;
            std::vector<int> parentPath(path.begin(), path.end() - 1);
            json* parent = UiEdit::Resolve(m_doc, parentPath);
            return !parent || UiEdit::Str(*parent, parent->value("type", std::string("Panel")), "Layout") == "None";
        }

        static float NiceStep(float zoom, float minPixels) {
            static const float steps[] = { 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000 };
            for (float s : steps) if (s * zoom >= minPixels) return s;
            return 5000.0f;
        }

        void DrawRulers(ImDrawList* dl, ImVec2 topLeft, ImVec2 view0, ImVec2 view1, ImVec2 origin, float zoom, ImVec2 mouse, bool mouseIn) {
            const float rs = view0.x - topLeft.x;
            const ImU32 bg = IM_COL32(30, 32, 40, 255), line = IM_COL32(110, 116, 130, 255), text = IM_COL32(150, 156, 170, 255), accent = IM_COL32(255, 190, 60, 255);
            dl->PushClipRect(topLeft, view1, true);
            dl->AddRectFilled(topLeft, ImVec2(view1.x, view0.y), bg);
            dl->AddRectFilled(topLeft, ImVec2(view0.x, view1.y), bg);
            const float major = NiceStep(zoom, 64.0f), minor = major / 5.0f;
            const float fs = ImGui::GetFontSize() * 0.78f;
            // horizontal ruler
            for (float v = std::floor((view0.x - origin.x) / zoom / minor) * minor; origin.x + v * zoom < view1.x; v += minor) {
                const float x = origin.x + v * zoom;
                if (x < view0.x) continue;
                const bool isMajor = std::fmod(std::abs(v) + 0.001f, major) < 0.01f * major + 0.01f;
                if (minor * zoom < 5.0f && !isMajor) continue;
                dl->AddLine(ImVec2(x, view0.y - (isMajor ? rs * 0.6f : rs * 0.28f)), ImVec2(x, view0.y), line);
                if (isMajor) { char t[16]; std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::round(v))); dl->AddText(ImGui::GetFont(), fs, ImVec2(x + 3, topLeft.y), text, t); }
            }
            // vertical ruler
            for (float v = std::floor((view0.y - origin.y) / zoom / minor) * minor; origin.y + v * zoom < view1.y; v += minor) {
                const float y = origin.y + v * zoom;
                if (y < view0.y) continue;
                const bool isMajor = std::fmod(std::abs(v) + 0.001f, major) < 0.01f * major + 0.01f;
                if (minor * zoom < 5.0f && !isMajor) continue;
                dl->AddLine(ImVec2(view0.x - (isMajor ? rs * 0.6f : rs * 0.28f), y), ImVec2(view0.x, y), line);
                if (isMajor) { char t[16]; std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::round(v))); dl->AddText(ImGui::GetFont(), fs, ImVec2(topLeft.x + 2, y + 2), text, t); }
            }
            dl->AddLine(ImVec2(topLeft.x, view0.y), ImVec2(view1.x, view0.y), IM_COL32(60, 64, 76, 255));
            dl->AddLine(ImVec2(view0.x, topLeft.y), ImVec2(view0.x, view1.y), IM_COL32(60, 64, 76, 255));
            if (mouseIn) {   // where the pointer is
                dl->AddLine(ImVec2(mouse.x, topLeft.y), ImVec2(mouse.x, view0.y), accent);
                dl->AddLine(ImVec2(topLeft.x, mouse.y), ImVec2(view0.x, mouse.y), accent);
            }
            dl->PopClipRect();
        }

        void DrawPreview() {
            const V2f res = Res(m_resolution);
            float canvasH = res.y, canvasW = res.x;
            const std::string mode = m_doc.value("scaleMode", std::string("ConstantPoints"));
            if (mode == "ReferenceHeight") {
                canvasH = m_doc.value("referenceHeight", 720.0f);
                canvasW = canvasH * res.x / res.y;
            }
            const float fh = ImGui::GetFontSize();
            const float rulerSize = fh * 1.35f;
            const ImVec2 topLeft = ImGui::GetCursorScreenPos();
            const ImVec2 avail = ImGui::GetContentRegionAvail();
            const ImVec2 view0(topLeft.x + rulerSize, topLeft.y + rulerSize), view1(topLeft.x + avail.x, topLeft.y + avail.y);
            const ImVec2 viewSize(std::max(1.0f, view1.x - view0.x), std::max(1.0f, view1.y - view0.y));
            const ImVec2 center(view0.x + viewSize.x * 0.5f, view0.y + viewSize.y * 0.5f);

            // the interaction surface: the scene view under the rulers
            ImGui::SetCursorScreenPos(view0);
            ImGui::InvisibleButton("##uicanvas", viewSize, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
            const bool hovered = ImGui::IsItemHovered();
            const bool active = ImGui::IsItemActive();
            ImGuiIO& io = ImGui::GetIO();

            float fitZoom = std::max(0.05f, std::min((viewSize.x - 40.0f) / canvasW, (viewSize.y - 40.0f) / canvasH));
            float zoom = m_zoom <= 0.0f ? fitZoom : m_zoom;
            ImVec2 size(canvasW * zoom, canvasH * zoom);
            ImVec2 origin(center.x - size.x * 0.5f + m_pan.x, center.y - size.y * 0.5f + m_pan.y);

            // wheel zooms around the pointer
            if (hovered && io.MouseWheel != 0.0f) {
                const float nz = std::min(8.0f, std::max(0.1f, zoom * std::pow(1.12f, io.MouseWheel)));
                const ImVec2 m = io.MousePos;
                const float cx = (m.x - origin.x) / zoom, cy = (m.y - origin.y) / zoom;
                const ImVec2 nsize(canvasW * nz, canvasH * nz);
                const ImVec2 norigin(m.x - cx * nz, m.y - cy * nz);
                m_pan = ImVec2(norigin.x - (center.x - nsize.x * 0.5f), norigin.y - (center.y - nsize.y * 0.5f));
                m_zoom = nz; zoom = nz; size = nsize; origin = norigin;
            }
            // pan: middle mouse, Space + drag, or the hand tool
            const bool panning = (active && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) ||
                                 (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) && (m_tool == 1 || ImGui::IsKeyDown(ImGuiKey_Space)));
            if (panning) { m_pan.x += io.MouseDelta.x; m_pan.y += io.MouseDelta.y; origin.x += io.MouseDelta.x; origin.y += io.MouseDelta.y; }
            if (hovered && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F, false)) { m_zoom = 0.0f; m_pan = ImVec2(0, 0); }
            if (hovered && !io.WantTextInput && !io.KeyCtrl) {
                if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) m_tool = 0;
                if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_tool = 1;
            }
            if (hovered && (m_tool == 1 || ImGui::IsKeyDown(ImGuiKey_Space))) ImGui::SetMouseCursor(active ? ImGuiMouseCursor_ResizeAll : ImGuiMouseCursor_Hand);

            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->PushClipRect(view0, view1, true);
            // the canvas: a soft shadow, the surface, a grid
            dl->AddRectFilled(ImVec2(origin.x + 3, origin.y + 4), ImVec2(origin.x + size.x + 3, origin.y + size.y + 4), IM_COL32(0, 0, 0, 90));
            dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(26, 28, 34, 255));
            const float gridStep = m_snap ? static_cast<float>(m_snapSize) : 50.0f;
            const float gridPx = gridStep * zoom;
            if (gridPx >= 6.0f) {
                const ImU32 gc = m_snap ? IM_COL32(255, 255, 255, 14) : IM_COL32(255, 255, 255, 10);
                for (float gx = gridStep; gx < canvasW; gx += gridStep) dl->AddLine(ImVec2(origin.x + gx * zoom, origin.y), ImVec2(origin.x + gx * zoom, origin.y + size.y), gc);
                for (float gy = gridStep; gy < canvasH; gy += gridStep) dl->AddLine(ImVec2(origin.x, origin.y + gy * zoom), ImVec2(origin.x + size.x, origin.y + gy * zoom), gc);
            }

            // Text is measured with the editor font scaled to the widget's size.
            ImFont* font = ImGui::GetFont();
            UiEdit::Layouter layouter([font](const std::string& text, float s) {
                const ImVec2 m = ImGui::CalcTextSize(text.c_str());
                const float k = s / ImGui::GetFontSize();
                (void)font;
                return UiEdit::V2{ m.x * k, ImGui::GetFontSize() * k };
            });
            layouter.Run(m_doc, { canvasW, canvasH }, m_items);

            dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
            auto toScreen = [&](const UiEdit::R& r) { return ImVec4(origin.x + r.x * zoom, origin.y + r.y * zoom, origin.x + r.Right() * zoom, origin.y + r.Bottom() * zoom); };
            for (const UiEdit::Item& it : m_items) {
                if (EditorHidden(it.path)) continue;
                const UiEdit::R vis = UiEdit::Intersect(it.bounds, it.clip);
                if (vis.w <= 0.0f || vis.h <= 0.0f) continue;
                const ImVec4 c = toScreen(vis);
                dl->PushClipRect(ImVec2(c.x, c.y), ImVec2(c.z, c.w), true);
                DrawWidget(dl, it, layouter, origin, zoom);
                dl->PopClipRect();
            }
            dl->PopClipRect();
            dl->AddRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(90, 95, 110, 255));
            dl->AddText(ImGui::GetFont(), fh * 0.8f, ImVec2(origin.x, origin.y + size.y + 3), IM_COL32(120, 126, 140, 255),
                        ("Screen  " + std::to_string(static_cast<int>(canvasW)) + " x " + std::to_string(static_cast<int>(canvasH))).c_str());
            if (m_doc["widgets"].empty()) {
                const char* msg = "Empty screen. Use + Add widget on the left.";
                const ImVec2 ts = ImGui::CalcTextSize(msg);
                dl->AddText(ImVec2(origin.x + (size.x - ts.x) * 0.5f, origin.y + (size.y - ts.y) * 0.5f), IM_COL32(140, 146, 160, 255), msg);
            }

            // selection: outline, size, and handles
            const UiEdit::Item* selItem = nullptr;
            if (!m_sel.empty()) for (const UiEdit::Item& it : m_items) if (it.path == m_sel) selItem = &it;
            const ImU32 selCol = IM_COL32(66, 150, 250, 255);
            int hoverHandle = 0;
            ImVec2 handlePos[8]; int handleBits[8] = { 1 | 4, 4, 2 | 4, 1, 2, 1 | 8, 8, 2 | 8 };
            bool canResize = false;
            if (selItem && !EditorHidden(selItem->path)) {
                const ImVec4 c = toScreen(selItem->bounds);
                dl->AddRect(ImVec2(c.x, c.y), ImVec2(c.z, c.w), selCol, 0.0f, 0, 1.5f);
                json* sw = UiEdit::Resolve(m_doc, m_sel);
                float ax, ay;
                canResize = sw && m_tool == 0 && !EditorLocked(m_sel) && FreePlacement(m_sel) && UiEdit::AnchorFactors(UiEdit::Str(*sw, selItem->type, "Anchor"), ax, ay);
                const float mx = (c.x + c.z) * 0.5f, my = (c.y + c.w) * 0.5f;
                const ImVec2 pts[8] = { { c.x, c.y }, { mx, c.y }, { c.z, c.y }, { c.x, my }, { c.z, my }, { c.x, c.w }, { mx, c.w }, { c.z, c.w } };
                for (int i = 0; i < 8; ++i) handlePos[i] = pts[i];
                if (canResize) {
                    const bool tiny = (c.z - c.x) < 40.0f || (c.w - c.y) < 40.0f;   // on a small widget only the corners, and smaller
                    const float hs = tiny ? 3.5f : 4.5f;
                    for (int i = 0; i < 8; ++i) {
                        if (tiny && (i == 1 || i == 3 || i == 4 || i == 6)) continue;
                        dl->AddRectFilled(ImVec2(pts[i].x - hs, pts[i].y - hs), ImVec2(pts[i].x + hs, pts[i].y + hs), IM_COL32(245, 247, 252, 255));
                        dl->AddRect(ImVec2(pts[i].x - hs, pts[i].y - hs), ImVec2(pts[i].x + hs, pts[i].y + hs), IM_COL32(30, 90, 190, 255));
                        if (hovered && std::abs(io.MousePos.x - pts[i].x) <= hs + 2 && std::abs(io.MousePos.y - pts[i].y) <= hs + 2) hoverHandle = handleBits[i];
                    }
                }
                // size pill
                char label[48]; std::snprintf(label, sizeof(label), "%d x %d", static_cast<int>(std::round(selItem->bounds.w)), static_cast<int>(std::round(selItem->bounds.h)));
                const ImVec2 ts = ImGui::CalcTextSize(label);
                const ImVec2 pp(std::min(std::max(mx - ts.x * 0.5f - 5, view0.x + 2), view1.x - ts.x - 12), c.w + 10);
                dl->AddRectFilled(pp, ImVec2(pp.x + ts.x + 10, pp.y + ts.y + 4), IM_COL32(20, 22, 28, 230), 4.0f);
                dl->AddText(ImVec2(pp.x + 5, pp.y + 2), IM_COL32(220, 226, 238, 255), label);
            }
            const int cursorHandle = m_resizing ? m_activeHandle : hoverHandle;
            if (cursorHandle) {
                const bool l = cursorHandle & 1, r = cursorHandle & 2, t = cursorHandle & 4, b = cursorHandle & 8;
                ImGui::SetMouseCursor((l && t) || (r && b) ? ImGuiMouseCursor_ResizeNWSE : (r && t) || (l && b) ? ImGuiMouseCursor_ResizeNESW : (l || r) ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
            }
            dl->PopClipRect();
            DrawRulers(dl, topLeft, view0, view1, origin, zoom, io.MousePos, hovered);
            {   // a one-line reminder of how to use the view, and where the pointer is
                const float bh = fh * 1.6f;
                dl->AddRectFilled(ImVec2(view0.x, view1.y - bh), view1, IM_COL32(18, 19, 24, 215));
                const char* tips[] = { "Click: select    Drag: move    Squares: resize    Wheel: zoom    Space + drag: pan    Ctrl+Z: undo",
                                       "Click: select    Drag: move    Wheel: zoom", "Wheel: zoom" };
                const float room = viewSize.x - fh * 9.0f;   // leave space for the pointer position
                for (const char* tip : tips)
                    if (ImGui::CalcTextSize(tip).x < room || tip == tips[2]) { dl->AddText(ImVec2(view0.x + 8, view1.y - bh + (bh - fh) * 0.5f), IM_COL32(135, 141, 156, 255), tip); break; }
                if (hovered) {
                    char pos[40]; std::snprintf(pos, sizeof(pos), "x %d  y %d", static_cast<int>(std::floor((io.MousePos.x - origin.x) / zoom)), static_cast<int>(std::floor((io.MousePos.y - origin.y) / zoom)));
                    const ImVec2 ts = ImGui::CalcTextSize(pos);
                    dl->AddText(ImVec2(view1.x - ts.x - 10, view1.y - bh + (bh - fh) * 0.5f), IM_COL32(190, 196, 210, 255), pos);
                }
            }

            // ---- picking, moving, resizing ----
            const float snap = m_snap ? static_cast<float>(m_snapSize) : 0.0f;
            const ImVec2 mouse = io.MousePos;
            const UiEdit::V2 p{ (mouse.x - origin.x) / zoom, (mouse.y - origin.y) / zoom };
            const bool handTool = m_tool == 1 || ImGui::IsKeyDown(ImGuiKey_Space);
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !handTool) {
                m_moving = false; m_resizing = false;
                if (hoverHandle && selItem) {
                    m_resizing = true; m_activeHandle = hoverHandle;
                    m_dragStart = *UiEdit::Resolve(m_doc, m_sel); m_dragBounds = selItem->bounds; m_dragTotal = ImVec2(0, 0);
                } else {
                    bool picked = false;
                    for (int i = static_cast<int>(m_items.size()) - 1; i >= 0; --i) {
                        const UiEdit::Item& it = m_items[static_cast<size_t>(i)];
                        if (EditorHidden(it.path) || EditorLocked(it.path)) continue;
                        if (it.bounds.Contains(p) && UiEdit::Intersect(it.bounds, it.clip).Contains(p)) {
                            m_sel = it.path; picked = true;
                            if (FreePlacement(it.path)) { m_moving = true; m_dragStart = *UiEdit::Resolve(m_doc, it.path); m_dragBounds = it.bounds; m_dragTotal = ImVec2(0, 0); }
                            break;
                        }
                    }
                    if (!picked) m_sel.clear();
                }
            }
            if (!m_moving && !m_resizing && active && !handTool && !m_sel.empty() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f) && !FreePlacement(m_sel))
                ImGui::SetTooltip("This widget is arranged by the box around it, so it can't be dragged.\nDrag its row in the list to reorder it, or set that box's Layout to None.");
            if ((m_moving || m_resizing) && active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && !m_sel.empty()) {
                const ImVec2 d = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f);
                m_dragTotal = ImVec2(d.x / zoom, d.y / zoom);
                json* w = UiEdit::Resolve(m_doc, m_sel);
                if (w) {
                    json next = m_dragStart;
                    const std::string type = next.value("type", std::string("Panel"));
                    bool ok = false;
                    if (m_resizing) ok = UiEdit::ResizeWidget(next, type, m_dragBounds, m_activeHandle, { m_dragTotal.x, m_dragTotal.y }, snap);
                    else {
                        // a stretched widget's Offset is a margin: leave it to the Inspector
                        float ax, ay;
                        if (UiEdit::AnchorFactors(UiEdit::Str(next, type, "Anchor"), ax, ay)) {
                            UiEdit::V2 off = UiEdit::Vec(next, type, "Offset");
                            float nx = off.x + m_dragTotal.x, ny = off.y + m_dragTotal.y;
                            if (snap > 0.0f) {   // snap the widget's top-left edge, not the raw offset
                                const float lx = m_dragBounds.x + m_dragTotal.x, ly = m_dragBounds.y + m_dragTotal.y;
                                nx += std::round(lx / snap) * snap - lx; ny += std::round(ly / snap) * snap - ly;
                            }
                            UiEdit::SetProp(next, type, "Offset", json::array({ std::round(nx), std::round(ny) }));
                            ok = true;
                        }
                    }
                    if (ok && next != *w) { *w = next; Touch(); }
                }
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) { m_moving = false; m_resizing = false; m_activeHandle = 0; }
            // keyboard: Delete, Ctrl+D, arrows nudge (Shift = 10)
            if (hovered && !m_sel.empty() && !io.WantTextInput) {
                if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) Delete(m_sel);
                else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) Duplicate(m_sel);
                else if (!EditorLocked(m_sel) && FreePlacement(m_sel)) {
                    const float step = io.KeyShift ? 10.0f : 1.0f;
                    float dx = 0, dy = 0;
                    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) dx = -step;
                    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) dx = step;
                    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) dy = -step;
                    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) dy = step;
                    json* w = (dx != 0 || dy != 0) ? UiEdit::Resolve(m_doc, m_sel) : nullptr;
                    if (w) {
                        const std::string type = w->value("type", std::string("Panel"));
                        float ax, ay;
                        if (UiEdit::AnchorFactors(UiEdit::Str(*w, type, "Anchor"), ax, ay)) {
                            const UiEdit::V2 off = UiEdit::Vec(*w, type, "Offset");
                            UiEdit::SetProp(*w, type, "Offset", json::array({ off.x + dx, off.y + dy }));
                            Touch();
                        }
                    }
                }
            }
            // reserve the space so the child does not scroll
            ImGui::SetCursorScreenPos(topLeft);
        }

        void DrawWidget(ImDrawList* dl, const UiEdit::Item& it, UiEdit::Layouter& layouter, ImVec2 origin, float zoom) {
            const json& w = *it.widget;
            const std::string& t = it.type;
            const float o = it.opacity;
            auto P = [&](float x, float y) { return ImVec2(origin.x + x * zoom, origin.y + y * zoom); };
            const UiEdit::R b = it.bounds;
            const ImVec2 a = P(b.x, b.y), z = P(b.Right(), b.Bottom());
            ImFont* font = ImGui::GetFont();
            auto text = [&](const std::string& s, float x, float y, float size, ImU32 col) {
                if (s.empty()) return;
                dl->AddText(font, size * zoom, P(x, y), col, s.c_str());
            };
            auto textMeasure = [&](const std::string& s, float size) { return ImGui::CalcTextSize(s.c_str()).x * (size / ImGui::GetFontSize()); };
            auto textIn = [&](const UiEdit::R& r, const std::string& s, float size, ImU32 col, int hAlign /*0 start 1 center 2 end*/) {
                const float tw = textMeasure(s, size);
                const float x = hAlign == 0 ? r.x : hAlign == 1 ? r.x + (r.w - tw) * 0.5f : r.Right() - tw;
                text(s, x, r.y + (r.h - size) * 0.5f, size, col);
            };
            const float font0 = layouter.FontOf(w, t);
            const ImU32 textCol = w.contains("props") && w["props"].contains("TextColor") ? ColV(w["props"]["TextColor"], o, 0.93f, 0.94f, 0.96f, 1.0f) : Col(0.93f, 0.94f, 0.96f, 1.0f, o);
            const ImU32 dim = Col(0.62f, 0.65f, 0.70f, 1.0f, o), border = Col(0.30f, 0.32f, 0.38f, 1.0f, o);
            const ImU32 button = Col(0.22f, 0.24f, 0.30f, 1.0f, o), accent = Col(0.25f, 0.52f, 0.96f, 1.0f, o), panelAlt = Col(0.16f, 0.17f, 0.21f, 0.95f, o);

            if (t == "Panel") {
                json fill = UiEdit::Value(w, t, "Fill");
                const bool hasFill = w.contains("props") && w["props"].contains("Fill");
                const ImU32 fc = hasFill ? ColV(fill, o, 0, 0, 0, 0) : Col(0.11f, 0.12f, 0.15f, 0.92f, o);
                dl->AddRectFilled(a, z, fc);
                json bc = UiEdit::Value(w, t, "BorderColor");
                if (bc.is_array() && bc.size() >= 4 && bc[3].get<float>() > 0.0f) dl->AddRect(a, z, ColV(bc, o, 0, 0, 0, 0));
                else if (!hasFill || (fill.is_array() && fill[3].get<float>() > 0.0f)) {}
                if (UiEdit::Str(w, t, "Picture").size()) text("[" + UiEdit::Str(w, t, "Picture") + "]", b.x + 4, b.y + 4, 12, dim);
            } else if (t == "Label") {
                const auto lines = layouter.Wrap(UiEdit::Str(w, t, "Text"), font0, UiEdit::Num(w, t, "WrapWidth"));
                const std::string al = UiEdit::Str(w, t, "HAlign");
                const float width = UiEdit::Vec(w, t, "Size").x > 0.0f ? b.w : (UiEdit::Num(w, t, "WrapWidth") > 0.0f ? UiEdit::Num(w, t, "WrapWidth") : b.w);
                for (size_t i = 0; i < lines.size(); ++i) {
                    const float tw = textMeasure(lines[i], font0);
                    const float x = al == "Center" ? b.x + (width - tw) * 0.5f : al == "End" ? b.x + width - tw : b.x;
                    text(lines[i], x, b.y + static_cast<float>(i) * font0 * 1.2f, font0, textCol);
                }
            } else if (t == "Button") {
                json c = UiEdit::Value(w, t, "Color");
                const bool hasColor = w.contains("props") && w["props"].contains("Color");
                dl->AddRectFilled(a, z, hasColor ? ColV(c, o, 0.22f, 0.24f, 0.30f, 1.0f) : button);
                dl->AddRect(a, z, border);
                textIn(b, UiEdit::Str(w, t, "Text"), font0, textCol, 1);
            } else if (t == "Image") {
                dl->AddRectFilled(a, z, panelAlt);
                dl->AddLine(a, z, border); dl->AddLine(ImVec2(a.x, z.y), ImVec2(z.x, a.y), border);
                dl->AddRect(a, z, border);
                const std::string src = UiEdit::Str(w, t, "Source");
                text(src.empty() ? "sprite sheet" : src, b.x + 4, b.y + 2, 12, dim);
            } else if (t == "ProgressBar") {
                dl->AddRectFilled(a, z, panelAlt);
                const float mn = UiEdit::Num(w, t, "Min"), mx = UiEdit::Num(w, t, "Max");
                const float f = mx > mn ? std::clamp((UiEdit::Num(w, t, "Value") - mn) / (mx - mn), 0.0f, 1.0f) : 0.0f;
                const UiEdit::R r = b.Inset(2.0f);
                const ImU32 fillCol = w.contains("props") && w["props"].contains("FillColor") ? ColV(w["props"]["FillColor"], o, 0.25f, 0.52f, 0.96f, 1.0f) : accent;
                const bool vertical = UiEdit::Flag(w, t, "Vertical");
                const int seg = static_cast<int>(UiEdit::Num(w, t, "Segments"));
                if (seg > 1) {
                    const int on = static_cast<int>(std::ceil(f * seg - 0.001f));
                    for (int i = 0; i < on; ++i) {
                        if (vertical) { const float h = (r.h - 2.0f * (seg - 1)) / seg; dl->AddRectFilled(P(r.x, r.Bottom() - (i + 1) * h - i * 2.0f), P(r.Right(), r.Bottom() - i * (h + 2.0f)), fillCol); }
                        else { const float ww = (r.w - 2.0f * (seg - 1)) / seg; dl->AddRectFilled(P(r.x + i * (ww + 2.0f), r.y), P(r.x + i * (ww + 2.0f) + ww, r.Bottom()), fillCol); }
                    }
                } else if (vertical) dl->AddRectFilled(P(r.x, r.Bottom() - r.h * f), P(r.Right(), r.Bottom()), fillCol);
                else dl->AddRectFilled(P(r.x, r.y), P(r.x + r.w * f, r.Bottom()), fillCol);
                dl->AddRect(a, z, border);
            } else if (t == "Slider") {
                const float mn = UiEdit::Num(w, t, "Min"), mx = UiEdit::Num(w, t, "Max");
                const float f = mx > mn ? std::clamp((UiEdit::Num(w, t, "Value") - mn) / (mx - mn), 0.0f, 1.0f) : 0.0f;
                const UiEdit::R tr{ b.x + 8, b.y + b.h * 0.5f - 3, b.w - 16, 6 };
                dl->AddRectFilled(P(tr.x, tr.y), P(tr.Right(), tr.Bottom()), panelAlt);
                dl->AddRectFilled(P(tr.x, tr.y), P(tr.x + tr.w * f, tr.Bottom()), accent);
                const float kx = tr.x + tr.w * f;
                dl->AddRectFilled(P(kx - 8, b.y + b.h * 0.5f - 10), P(kx + 8, b.y + b.h * 0.5f + 10), button);
                dl->AddRect(P(kx - 8, b.y + b.h * 0.5f - 10), P(kx + 8, b.y + b.h * 0.5f + 10), border);
            } else if (t == "Toggle") {
                const std::string style = UiEdit::Str(w, t, "Style");
                const bool on = UiEdit::Flag(w, t, "Checked");
                const float cy = b.y + b.h * 0.5f;
                float used = 20.0f;
                if (style == "Switch") {
                    dl->AddRectFilled(P(b.x, cy - 10), P(b.x + 40, cy + 10), on ? accent : button);
                    dl->AddRect(P(b.x, cy - 10), P(b.x + 40, cy + 10), border);
                    dl->AddRectFilled(P(on ? b.x + 22 : b.x + 2, cy - 8), P(on ? b.x + 38 : b.x + 18, cy + 8), textCol);
                    used = 40.0f;
                } else {
                    dl->AddRectFilled(P(b.x, cy - 10), P(b.x + 20, cy + 10), button);
                    dl->AddRect(P(b.x, cy - 10), P(b.x + 20, cy + 10), border);
                    if (on) { const float in = style == "Radio" ? 6.0f : 4.0f; dl->AddRectFilled(P(b.x + in, cy - 10 + in), P(b.x + 20 - in, cy + 10 - in), accent); }
                }
                text(UiEdit::Str(w, t, "Text"), b.x + used + 8, cy - font0 * 0.5f, font0, textCol);
            } else if (t == "InputField") {
                dl->AddRectFilled(a, z, panelAlt); dl->AddRect(a, z, border);
                std::string s = UiEdit::Str(w, t, "Text");
                if (UiEdit::Flag(w, t, "Password")) s = std::string(s.size(), '*');
                const bool empty = s.empty();
                if (empty) s = UiEdit::Str(w, t, "Placeholder");
                text(s, b.x + 8, b.y + (b.h - font0) * 0.5f, font0, empty ? dim : textCol);
            } else if (t == "Stepper") {
                dl->AddRectFilled(P(b.x, b.y), P(b.x + 30, b.Bottom()), button); dl->AddRect(P(b.x, b.y), P(b.x + 30, b.Bottom()), border);
                dl->AddRectFilled(P(b.x + 98, b.y), P(b.x + 128, b.Bottom()), button); dl->AddRect(P(b.x + 98, b.y), P(b.x + 128, b.Bottom()), border);
                textIn({ b.x, b.y, 30, b.h }, "-", font0, textCol, 1); textIn({ b.x + 98, b.y, 30, b.h }, "+", font0, textCol, 1);
                char v[32]; std::snprintf(v, sizeof(v), "%g", UiEdit::Num(w, t, "Value"));
                textIn({ b.x + 34, b.y, 64, b.h }, v, font0, textCol, 1);
            } else if (t == "Dropdown") {
                dl->AddRectFilled(a, z, button); dl->AddRect(a, z, border);
                const json opts = UiEdit::Value(w, t, "Options");
                const int sel = static_cast<int>(UiEdit::Num(w, t, "SelectedIndex"));
                const bool has = opts.is_array() && sel >= 0 && sel < static_cast<int>(opts.size());
                textIn({ b.x + 8, b.y, b.w - 28, b.h }, has ? opts[static_cast<size_t>(sel)].get<std::string>() : UiEdit::Str(w, t, "Placeholder"), font0, has ? textCol : dim, 0);
                textIn({ b.Right() - 24, b.y, 20, b.h }, "v", font0, dim, 1);
            } else if (t == "ListBox") {
                dl->AddRectFilled(a, z, panelAlt);
                const json items = UiEdit::Value(w, t, "Items");
                const float rowH = std::max(24.0f, font0 + 10.0f);
                const int sel = static_cast<int>(UiEdit::Num(w, t, "SelectedIndex"));
                if (items.is_array())
                    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
                        const UiEdit::R row{ b.x, b.y + i * rowH, b.w, rowH };
                        if (i == sel) dl->AddRectFilled(P(row.x, row.y), P(row.Right(), row.Bottom()), Col(0.18f, 0.37f, 0.67f, 1.0f, o));
                        textIn({ row.x + 8, row.y, row.w - 12, row.h }, items[static_cast<size_t>(i)].get<std::string>(), font0, textCol, 0);
                    }
                dl->AddRect(a, z, border);
            } else if (t == "ScrollView") {
                if (w.contains("props") && w["props"].contains("Fill")) dl->AddRectFilled(a, z, ColV(w["props"]["Fill"], o, 0, 0, 0, 0));
                dl->AddRect(a, z, Col(0.3f, 0.32f, 0.38f, 0.5f, o));
            } else if (t == "TabView") {
                const float hh = std::max(30.0f, font0 + 12.0f);
                dl->AddRectFilled(P(b.x, b.y + hh), z, Col(0.11f, 0.12f, 0.15f, 0.92f, o));
                const json titles = UiEdit::Value(w, t, "Titles");
                const int sel = static_cast<int>(UiEdit::Num(w, t, "SelectedIndex"));
                float x = b.x;
                if (titles.is_array())
                    for (int i = 0; i < static_cast<int>(titles.size()); ++i) {
                        const std::string s = titles[static_cast<size_t>(i)].get<std::string>();
                        const float tw = textMeasure(s, font0) + 28.0f;
                        dl->AddRectFilled(P(x, b.y), P(x + tw, b.y + hh), i == sel ? Col(0.11f, 0.12f, 0.15f, 0.92f, o) : button);
                        if (i == sel) dl->AddRectFilled(P(x, b.y), P(x + tw, b.y + 3), accent);
                        textIn({ x, b.y, tw, hh }, s, font0, i == sel ? textCol : dim, 1);
                        x += tw + 2.0f;
                    }
                dl->AddRect(P(b.x, b.y + hh), z, border);
            } else if (t == "Separator") {
                dl->AddRectFilled(a, z, border);
            } else if (t == "Joystick") {
                const float r = std::min(b.w, b.h) * 0.5f;
                const UiEdit::V2 c{ b.x + b.w * 0.5f, b.y + b.h * 0.5f };
                dl->AddCircleFilled(P(c.x, c.y), r * zoom, Col(0.11f, 0.12f, 0.15f, 0.92f, o), 32);
                dl->AddCircle(P(c.x, c.y), r * zoom, border, 32);
                dl->AddCircleFilled(P(c.x, c.y), r * 0.35f * zoom, button, 24);
            } else if (t == "Spacer") {
                dl->AddRect(a, z, IM_COL32(120, 120, 140, 90));
            }
            if (!UiEdit::Flag(w, t, "Enabled")) dl->AddRectFilled(a, z, IM_COL32(0, 0, 0, 80));
        }

        // ---- inspector ----
        // a 3 x 3 grid of anchor points and a stretch button; the widget keeps its place on the canvas when the anchor changes
        void DrawAnchorPicker(json& w, const std::string& type) {
            const std::string cur = UiEdit::Str(w, type, "Anchor");
            static const char* grid[3][3] = { { "TopLeft", "Top", "TopRight" }, { "Left", "Center", "Right" }, { "BottomLeft", "Bottom", "BottomRight" } };
            const float fh = ImGui::GetFontSize();
            const float cell = fh * 1.25f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::TextUnformatted("Anchor");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", PropHelp("Anchor"));
            ImGui::SameLine(fh * 9.5f);
            const ImVec2 start = ImGui::GetCursorScreenPos();
            std::string pick;
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) {
                    const ImVec2 a(start.x + c * (cell + 2), start.y + r * (cell + 2));
                    ImGui::SetCursorScreenPos(a);
                    ImGui::PushID(r * 3 + c);
                    if (ImGui::InvisibleButton("##a", ImVec2(cell, cell))) pick = grid[r][c];
                    const bool on = cur == grid[r][c], hot = ImGui::IsItemHovered();
                    dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), on ? IM_COL32(50, 120, 220, 255) : hot ? IM_COL32(70, 76, 92, 255) : IM_COL32(44, 47, 58, 255), 3.0f);
                    dl->AddRect(a, ImVec2(a.x + cell, a.y + cell), IM_COL32(90, 96, 112, 255), 3.0f);
                    dl->AddCircleFilled(ImVec2(a.x + cell * 0.5f, a.y + cell * 0.5f), cell * 0.12f, on ? IM_COL32(255, 255, 255, 255) : IM_COL32(150, 156, 170, 255));
                    if (hot) ImGui::SetTooltip("%s", grid[r][c]);
                    ImGui::PopID();
                }
            const ImVec2 sb(start.x + 3 * (cell + 2) + fh * 0.6f, start.y);
            ImGui::SetCursorScreenPos(sb);
            const bool stretchOn = cur == "Stretch";
            ImGui::PushStyleColor(ImGuiCol_Button, stretchOn ? ImVec4(0.20f, 0.47f, 0.86f, 1.0f) : ImVec4(0.17f, 0.18f, 0.23f, 1.0f));
            if (ImGui::Button("Stretch", ImVec2(fh * 4.5f, cell))) pick = "Stretch";
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fill the whole parent, with Offset as the margin");
            ImGui::PopStyleColor();
            ImGui::SetCursorScreenPos(ImVec2(p0.x, start.y + 3 * (cell + 2) + 2));
            ImGui::Dummy(ImVec2(1, 1));
            if (!pick.empty() && pick != cur) {
                const UiEdit::Item* item = nullptr;
                for (const UiEdit::Item& it : m_items) if (it.path == m_sel) item = &it;
                float ax = 0, ay = 0;
                if (pick == "Stretch" || !item) { UiEdit::SetProp(w, type, "Anchor", pick); if (pick == "Stretch") UiEdit::SetProp(w, type, "Offset", json::array({ 0, 0 })); }
                else {
                    UiEdit::AnchorFactors(pick, ax, ay);
                    const V2f res = Res(m_resolution);
                    UiEdit::R parent{ 0, 0, res.x, res.y };
                    if (m_doc.value("scaleMode", std::string("ConstantPoints")) == "ReferenceHeight") { const float h = m_doc.value("referenceHeight", 720.0f); parent = { 0, 0, h * res.x / res.y, h }; }
                    if (item->parent >= 0 && item->parent < static_cast<int>(m_items.size())) parent = m_items[static_cast<size_t>(item->parent)].bounds;
                    const UiEdit::R b = item->bounds;
                    UiEdit::SetProp(w, type, "Anchor", pick);
                    if (cur != "Stretch") {
                        UiEdit::SetProp(w, type, "Offset", json::array({ std::round(b.x - parent.x - parent.w * ax + b.w * ax), std::round(b.y - parent.y - parent.h * ay + b.h * ay) }));
                        if (UiEdit::Vec(w, type, "Size").x <= 0.0f && UiEdit::Vec(w, type, "Size").y <= 0.0f) {}   // an auto-sized widget stays auto-sized
                    } else {
                        UiEdit::SetProp(w, type, "Size", json::array({ std::round(b.w), std::round(b.h) }));
                        UiEdit::SetProp(w, type, "Offset", json::array({ std::round(b.x - parent.x - parent.w * ax + b.w * ax), std::round(b.y - parent.y - parent.h * ay + b.h * ay) }));
                    }
                }
                Touch();
            }
        }

        void DrawScriptSection(json& w, const std::string& type) {
            if (m_scriptsStale) RefreshScripts();
            const float fh = ImGui::GetFontSize();
            std::string cur = UiEdit::Str(w, type, "Script");
            ImGui::PushID("script");
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Script");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", PropHelp("Script"));
            ImGui::SameLine(fh * 9.5f);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##scriptpick", cur.empty() ? "None" : cur.c_str())) {
                if (ImGui::Selectable("None", cur.empty())) { UiEdit::ResetProp(w, "Script"); Touch(); }
                for (const std::string& c : m_scripts)
                    if (ImGui::Selectable(c.c_str(), c == cur)) { UiEdit::SetProp(w, type, "Script", c); Touch(); }
                ImGui::Separator();
                if (ImGui::Selectable("Rescan project scripts")) m_scriptsStale = true;
                ImGui::EndCombo();
            }
            if (!cur.empty() && std::find(m_scripts.begin(), m_scripts.end(), cur) == m_scripts.end())
                ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.35f, 1.0f), "No UiScript class named %s in the project's scripts.", cur.c_str());
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("New script");
            ImGui::SameLine(fh * 9.5f);
            ImGui::SetNextItemWidth(-fh * 4.5f);
            ImGui::InputTextWithHint("##newscript", cur.empty() ? "ClassName" : "ClassName", m_newScript, sizeof(m_newScript));
            ImGui::SameLine();
            if (ImGui::Button("Create")) {
                std::string problem;
                const std::string className = m_newScript;
                if (CreateScript(className, problem)) { UiEdit::SetProp(w, type, "Script", className); m_newScript[0] = 0; m_status = "Created Scripts/" + className + ".cs"; m_dirty = true; }
                else m_status = problem;
            }
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("Type a class name and press Create: it makes Scripts/<Name>.cs for you. When the screen loads, that class runs on this widget - OnStart once, then OnUpdate every frame.");
            ImGui::PopTextWrapPos();
            ImGui::PopID();
        }

        void DrawInspector() {
            if (m_sel.empty()) { DrawCanvasProps(); return; }
            json* w = UiEdit::Resolve(m_doc, m_sel);
            if (!w) { m_sel.clear(); return; }
            const std::string type = w->value("type", std::string("Panel"));
            const float fh = ImGui::GetFontSize();
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.150f, 0.158f, 0.196f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.200f, 0.215f, 0.270f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.230f, 0.250f, 0.310f, 1.0f));
            // header: badge, name, type
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p = ImGui::GetCursorScreenPos();
                TypeBadge(dl, p, fh * 2.2f, type);
                ImGui::Dummy(ImVec2(fh * 2.2f, fh * 2.2f));
                ImGui::SameLine();
                ImGui::BeginGroup();
                if (const UiEdit::PropDef* name = UiEdit::FindProp(type, "Name")) {
                    char buf[256]; const json cur = UiEdit::Value(*w, type, "Name");
                    std::snprintf(buf, sizeof(buf), "%s", cur.is_string() ? cur.get<std::string>().c_str() : "");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::InputTextWithHint("##hname", "Name (scripts find the widget by this)", buf, sizeof(buf))) { UiEdit::SetProp(*w, type, name->name, std::string(buf)); Touch(); }
                }
                { const int kids = w->contains("children") ? static_cast<int>((*w)["children"].size()) : 0;
                  if (kids > 0) ImGui::TextDisabled("%s, %d inside", type.c_str(), kids); else ImGui::TextDisabled("%s - %s", type.c_str(), TypeHelp(type)); }
                ImGui::EndGroup();
                bool vis = UiEdit::Flag(*w, type, "Visible"), en = UiEdit::Flag(*w, type, "Enabled");
                if (ImGui::Checkbox("Visible", &vis)) { UiEdit::SetProp(*w, type, "Visible", vis); Touch(); }
                ImGui::SameLine();
                if (ImGui::Checkbox("Enabled", &en)) { UiEdit::SetProp(*w, type, "Enabled", en); Touch(); }
                if (type == "TabView") { ImGui::SameLine(); if (ImGui::SmallButton("Add tab")) AddTab(*w); }
            }
            ImGui::Spacing();
            ImGui::PushItemWidth(-FLT_MIN);
            if (ImGui::CollapsingHeader("Position and size", ImGuiTreeNodeFlags_DefaultOpen)) {
                const bool placedByParent = !FreePlacement(m_sel);
                if (placedByParent) {
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.40f, 1.0f), "The box around this widget arranges it, so Anchor and Offset are ignored. To place it by hand, set that box's Layout to None.");
                    ImGui::PopTextWrapPos();
                    ImGui::Spacing();
                }
                ImGui::BeginDisabled(placedByParent);
                DrawAnchorPicker(*w, type);
                for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == "Placement" && d.name == "Offset") EditProp(*w, type, d);
                ImGui::EndDisabled();
                for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == "Placement" && d.name != "Anchor" && d.name != "Offset") EditProp(*w, type, d);
                ImGui::Spacing();
            }
            bool anyLayout = false;
            for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == "Layout") anyLayout = true;
            if (anyLayout && ImGui::CollapsingHeader("Layout (arranges the children)", ImGuiTreeNodeFlags_DefaultOpen)) {
                for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == "Layout") EditProp(*w, type, d);
                ImGui::Spacing();
            }
            bool anyWidget = false;
            for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == "Widget") anyWidget = true;
            if (anyWidget && ImGui::CollapsingHeader(type.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == "Widget") EditProp(*w, type, d);
                ImGui::Spacing();
            }
            if (ImGui::CollapsingHeader("Behavior", ImGuiTreeNodeFlags_DefaultOpen)) {
                for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == "State" && d.name != "Name" && d.name != "Visible" && d.name != "Enabled") EditProp(*w, type, d);
                ImGui::Spacing();
            }
            if (ImGui::CollapsingHeader("Script (make it do something)", ImGuiTreeNodeFlags_DefaultOpen)) DrawScriptSection(*w, type);
            ImGui::PopItemWidth();
            ImGui::PopStyleColor(3);
        }

        void DrawCanvasProps() {
            ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "Settings for the whole screen");
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("Nothing is selected. Click a widget in the middle or in the list to edit it instead.");
            ImGui::PopTextWrapPos();
            ImGui::Separator();
            ImGui::Spacing();
            const float fh = ImGui::GetFontSize();
            auto row = [&](const char* label, const char* tip, auto&& fn) {
                ImGui::PushID(label);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(label);
                if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
                ImGui::SameLine(fh * 9.5f);
                ImGui::SetNextItemWidth(-FLT_MIN);
                fn();
                ImGui::PopID();
            };
            row("Draw order", "When several screens are showing, the one with the higher number is drawn on top.", [&] { int v = m_doc.value("sortOrder", 0); if (ImGui::DragInt("##v", &v)) { m_doc["sortOrder"] = v; Touch(); } });
            row("Visible", "Untick to hide the whole screen when it loads.", [&] { bool v = m_doc.value("visible", true); if (ImGui::Checkbox("##v", &v)) { if (v) m_doc.erase("visible"); else m_doc["visible"] = false; Touch(); } });
            row("Opacity", "1 = solid, 0 = invisible. Fades everything on the screen.", [&] { float v = m_doc.value("opacity", 1.0f); if (ImGui::SliderFloat("##v", &v, 0, 1, "%.2f")) { m_doc["opacity"] = v; Touch(); } });
            row("Scale mode", "ConstantPoints: one unit is always one point, so on a big monitor everything looks small.\nReferenceHeight: the screen is always \"Reference height\" units tall and everything grows or shrinks to fit.", [&] {
                int m = m_doc.value("scaleMode", std::string("ConstantPoints")) == "ReferenceHeight" ? 1 : 0;
                if (ImGui::Combo("##v", &m, "ConstantPoints\0ReferenceHeight\0")) { m_doc["scaleMode"] = m == 1 ? "ReferenceHeight" : "ConstantPoints"; Touch(); }
            });
            row("Scale", "Makes everything bigger (above 1) or smaller (below 1).", [&] { float v = m_doc.value("scale", 1.0f); if (ImGui::DragFloat("##v", &v, 0.01f, 0.1f, 8.0f, "%.2f")) { m_doc["scale"] = v; Touch(); } });
            if (m_doc.value("scaleMode", std::string("ConstantPoints")) == "ReferenceHeight")
                row("Reference height", "The screen is this many units tall. 720 is a good start.", [&] { float v = m_doc.value("referenceHeight", 720.0f); if (ImGui::DragFloat("##v", &v, 1.0f, 100.0f, 4000.0f, "%.0f")) { m_doc["referenceHeight"] = v; Touch(); } });
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("To show this in the game, a script calls  Canvas.Load(\"%s\").", m_name.c_str());
            ImGui::TextDisabled("To make a button do something, select it, give it a Name, and pick or create a Script at the bottom of the Inspector.");
            ImGui::PopTextWrapPos();
        }

        // whole numbers show without decimals ("6", not "6.000")
        static const char* NumFmt(float a, float b) {
            return std::fabs(a - std::round(a)) < 0.0005f && std::fabs(b - std::round(b)) < 0.0005f ? "%.0f" : "%.2f";
        }

        void EditProp(json& w, const std::string& type, const UiEdit::PropDef& d) {
            using UiEdit::Kind;
            ImGui::PushID(d.name.c_str());
            const bool has = w.contains("props") && w["props"].contains(d.name);
            json cur = UiEdit::Value(w, type, d.name.c_str());
            const float resetW = ImGui::GetFrameHeight();
            bool changed = false;
            json next = cur;
            const std::string hidden = "##" + d.name;
            const char* label = hidden.c_str();
            if (d.kind != Kind::StrList) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(d.name.c_str());
                if (const char* help = PropHelp(d.name)) if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
                ImGui::SameLine(ImGui::GetFontSize() * 9.5f);
            }
            ImGui::SetNextItemWidth(-resetW - ImGui::GetStyle().ItemSpacing.x);
            switch (d.kind) {
            case Kind::Str: {
                char buf[512]; std::snprintf(buf, sizeof(buf), "%s", cur.is_string() ? cur.get<std::string>().c_str() : "");
                if (ImGui::InputText(label, buf, sizeof(buf))) { next = std::string(buf); changed = true; }
                break; }
            case Kind::Bool: { bool v = cur.is_boolean() && cur.get<bool>(); if (ImGui::Checkbox(label, &v)) { next = v; changed = true; } break; }
            case Kind::Int: { int v = cur.is_number() ? cur.get<int>() : 0; if (ImGui::DragInt(label, &v)) { next = v; changed = true; } break; }
            case Kind::Float: { float v = cur.is_number() ? cur.get<float>() : 0.0f;
                if (d.name == "Opacity") { if (ImGui::SliderFloat(label, &v, 0.0f, 1.0f, "%.2f")) { next = v; changed = true; } break; }
                if (ImGui::DragFloat(label, &v, 0.5f, 0.0f, 0.0f, NumFmt(v, v))) { next = v; changed = true; } break; }
            case Kind::Vec2: {
                float v[2] = { 0, 0 };
                if (cur.is_array() && cur.size() >= 2) { v[0] = cur[0].get<float>(); v[1] = cur[1].get<float>(); }
                const char* fmt = NumFmt(v[0], v[1]);
                if (v[0] == 0.0f && v[1] == 0.0f) { if (d.name == "Size") fmt = "auto"; else if (d.name == "MinSize") fmt = "none"; else if (d.name == "MaxSize") fmt = "no limit"; }
                if (ImGui::DragFloat2(label, v, 0.5f, 0.0f, 0.0f, fmt)) { next = json::array({ v[0], v[1] }); changed = true; }
                break; }
            case Kind::Color: {
                float c[4] = { 0, 0, 0, 0 };
                if (cur.is_array() && cur.size() >= 4) for (int i = 0; i < 4; ++i) c[i] = cur[static_cast<size_t>(i)].get<float>();
                if (ImGui::ColorEdit4(label, c, ImGuiColorEditFlags_AlphaBar)) { next = json::array({ c[0], c[1], c[2], c[3] }); changed = true; }
                break; }
            case Kind::OptColor: {
                bool on = has;
                if (ImGui::Checkbox("##on", &on)) {
                    if (on) { UiEdit::SetProp(w, type, d.name, json::array({ 1.0f, 1.0f, 1.0f, 1.0f })); } else UiEdit::ResetProp(w, d.name);
                    Touch();
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tick to pick your own colour. Untick to use the theme's colour");
                ImGui::SameLine();
                ImGui::BeginDisabled(!on);
                float c[4] = { 1, 1, 1, 1 };
                if (has && cur.is_array() && cur.size() >= 4) for (int i = 0; i < 4; ++i) c[i] = cur[static_cast<size_t>(i)].get<float>();
                if (ImGui::ColorEdit4(label, c, ImGuiColorEditFlags_AlphaBar)) { next = json::array({ c[0], c[1], c[2], c[3] }); changed = true; }
                ImGui::EndDisabled();
                break; }
            case Kind::Enum: {
                int idx = 0;
                const std::string s = cur.is_string() ? cur.get<std::string>() : "";
                for (size_t i = 0; i < d.options.size(); ++i) if (d.options[i] == s) idx = static_cast<int>(i);
                if (ImGui::BeginCombo(label, d.options.empty() ? "" : d.options[static_cast<size_t>(idx)].c_str())) {
                    for (size_t i = 0; i < d.options.size(); ++i)
                        if (ImGui::Selectable(d.options[i].c_str(), static_cast<int>(i) == idx)) { next = d.options[i]; changed = true; }
                    ImGui::EndCombo();
                }
                break; }
            case Kind::StrList: {
                ImGui::TextUnformatted(d.name.c_str());
                json list = cur.is_array() ? cur : json::array();
                int remove = -1;
                for (int i = 0; i < static_cast<int>(list.size()); ++i) {
                    ImGui::PushID(i);
                    char buf[256]; std::snprintf(buf, sizeof(buf), "%s", list[static_cast<size_t>(i)].get<std::string>().c_str());
                    ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
                    if (ImGui::InputText("##item", buf, sizeof(buf))) { list[static_cast<size_t>(i)] = std::string(buf); next = list; changed = true; }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("x")) remove = i;
                    ImGui::PopID();
                }
                if (remove >= 0) { list.erase(list.begin() + remove); next = list; changed = true; }
                if (ImGui::SmallButton("Add")) { list.push_back("Item " + std::to_string(list.size() + 1)); next = list; changed = true; }
                break; }
            }
            if (changed) { UiEdit::SetProp(w, type, d.name, next); Touch(); }
            if (d.kind != Kind::StrList) {
                ImGui::SameLine();
                ImGui::BeginDisabled(!has);
                if (ImGui::SmallButton("R")) { UiEdit::ResetProp(w, d.name); Touch(); }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip(has ? "Put this back to its default value" : "Already the default value");
            }
            ImGui::PopID();
        }
    };

} // namespace Sage
