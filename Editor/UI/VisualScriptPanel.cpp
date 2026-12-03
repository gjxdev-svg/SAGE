// Put this file in Editor/UI/VisualScriptPanel.cpp
#include "UI/VisualScriptPanel.h"

#include "Core/Log.h"
#include "Scene/VisualScript/ScriptFiles.h"
#include "Scene/VisualScript/ScriptSource.h"
#include "UI/EditorProject.h"   // PathToUtf8

#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include "imgui.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_version.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace Sage {

    namespace fs = std::filesystem;
    using nlohmann::json;

    namespace {

        // Sizes in graph units (at 100 % zoom and 100 % screen scale).
        constexpr float kNodeW = 196.0f, kHeaderH = 28.0f, kRowH = 26.0f, kPadX = 11.0f, kFontSize = 15.0f;
        constexpr float kMinZoom = 0.4f, kMaxZoom = 2.0f;

        struct PinInfo { std::string name; bool output; bool flow; PinType type; ImVec2 pos; ImVec2 local; };
        struct NodeBox { int id = 0; const NodeDesc* desc = nullptr; ImVec2 min, max, size; std::vector<PinInfo> pins; };

        // Where a node's pins are and how big it is, in graph units.
        NodeBox Layout(const GraphNode& n) {
            NodeBox b;
            b.id = n.id;
            b.desc = FindNodeDesc(n.type);
            float y = kHeaderH + 2.0f;
            auto addPin = [&](const std::string& name, bool output, bool flow, PinType type, float lx, float ly) {
                b.pins.push_back({ name, output, flow, type, ImVec2(), ImVec2(lx, ly) });
                };
            if (b.desc) {
                const NodeDesc& d = *b.desc;
                if (d.kind == NodeKind::Value) {
                    addPin(d.outputs[0].name, true, false, d.outputs[0].type, kNodeW, y + kRowH * 0.5f);
                    y += kRowH;
                }
                else if (d.flowIn || !d.flowOuts.empty()) {
                    if (d.flowIn) addPin(kFlowInPin, false, true, PinType::Flow, 0.0f, y + kRowH * 0.5f);
                    for (size_t i = 0; i < d.flowOuts.size(); ++i)
                        addPin(d.flowOuts[i], true, true, PinType::Flow, kNodeW, y + static_cast<float>(i) * kRowH + kRowH * 0.5f);
                    y += static_cast<float>(std::max<size_t>(1, d.flowOuts.size())) * kRowH;
                }
                for (const PinDesc& p : d.inputs) { addPin(p.name, false, false, p.type, 0.0f, y + kRowH * 0.5f); y += kRowH; }
            }
            else {
                y += kRowH;
            }
            b.size = ImVec2(kNodeW, y + 7.0f);
            return b;
        }

        float UiScale() {
            const ImGuiStyle& style = ImGui::GetStyle();
            return std::max(0.5f, style.FontScaleMain * style.FontScaleDpi);
        }

        bool SDLCALL OnPinch(void* userdata, SDL_Event* event) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
            PinchGesture& pinch = *static_cast<PinchGesture*>(userdata);
            if (event->type == SDL_EVENT_PINCH_BEGIN) {
                pinch.previous = 1.0f;
            }
            else if (event->type == SDL_EVENT_PINCH_UPDATE && event->pinch.scale > 0.0f) {
                float step = event->pinch.scale;   // macOS: the change since the last event
                const char* driver = SDL_GetCurrentVideoDriver();
                if (!driver || std::strcmp(driver, "cocoa") != 0) {   // X11 / Wayland: the scale since the gesture began
                    step = event->pinch.scale / pinch.previous;
                    pinch.previous = event->pinch.scale;
                }
                pinch.factor *= std::clamp(step, 0.5f, 2.0f);
            }
#else
            (void)userdata; (void)event;
#endif
            return true;
        }

        std::string ReadFile(const fs::path& p) {
            std::ifstream in(p, std::ios::binary);
            std::stringstream ss;
            ss << in.rdbuf();
            return ss.str();
        }

        bool WriteIfChanged(const fs::path& p, const std::string& text) {
            if (fs::exists(p) && ReadFile(p) == text) return true;
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
            std::ofstream out(p, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            out << text;
            return static_cast<bool>(out);
        }

        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        ImU32 CategoryColor(const std::string& c) {
            if (c == "Events")   return IM_COL32(150, 40, 40, 255);
            if (c == "Logic")    return IM_COL32(72, 72, 78, 255);
            if (c == "Input")    return IM_COL32(35, 70, 135, 255);
            if (c == "Movement") return IM_COL32(30, 105, 98, 255);
            if (c == "Physics")  return IM_COL32(36, 98, 52, 255);
            if (c == "Sprites")  return IM_COL32(125, 72, 30, 255);
            if (c == "Camera")   return IM_COL32(105, 58, 130, 255);
            if (c == "Math")     return IM_COL32(95, 92, 38, 255);
            if (c == "Time")     return IM_COL32(70, 70, 120, 255);
            if (c == "Screen")   return IM_COL32(50, 92, 118, 255);
            if (c == "Objects")  return IM_COL32(120, 52, 78, 255);
            if (c == "My Functions") return IM_COL32(110, 70, 150, 255);   // your own methods
            if (c == "My Variables") return IM_COL32(150, 90, 60, 255);    // your own fields and properties
            return IM_COL32(80, 80, 80, 255);
        }

        ImU32 PinColor(PinType t) {
            switch (t) {
            case PinType::Bool:   return IM_COL32(238, 112, 112, 255);
            case PinType::Float:  return IM_COL32(120, 190, 240, 255);
            case PinType::Int:    return IM_COL32(90, 215, 190, 255);
            case PinType::String: return IM_COL32(230, 190, 100, 255);
            default:              return IM_COL32(240, 240, 240, 255);
            }
        }

        // Cubic curve between two pins.
        void DrawWire(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness, float scale) {
            const float dx = std::max(48.0f * scale, std::fabs(b.x - a.x) * 0.5f);
            dl->AddBezierCubic(a, ImVec2(a.x + dx, a.y), ImVec2(b.x - dx, b.y), b, col, thickness);
        }

        // A button that stands out: the next thing to do.
        bool PrimaryButton(const char* label, bool primary = true) {
            if (primary) {
                ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(42, 105, 196, 255));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(56, 126, 224, 255));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(34, 88, 168, 255));
            }
            const bool pressed = ImGui::Button(label);
            if (primary) ImGui::PopStyleColor(3);
            return pressed;
        }

        float ButtonWidth(const char* label) {
            return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        }

        // Stays on the line when `width` still fits before `right`, else wraps.
        void SameLineIfFits(float width, float right, float spacing = -1.0f) {
            if (spacing < 0.0f) spacing = ImGui::GetStyle().ItemSpacing.x;
            if (ImGui::GetItemRectMax().x + spacing + width <= right) ImGui::SameLine(0.0f, spacing);
        }

        void ToolbarDivider(float width, float right) {
            const float gap = ImGui::GetStyle().ItemSpacing.x * 2.0f + 1.0f;
            if (ImGui::GetItemRectMax().x + gap + width > right) return;   // the next group starts a new line
            ImGui::SameLine(0.0f, gap);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x - gap * 0.5f, p.y + 3.0f),
                ImVec2(p.x - gap * 0.5f, p.y + ImGui::GetFrameHeight() - 3.0f), ImGui::GetColorU32(ImGuiCol_Separator));
        }

        void DrawCodeLine(ImDrawList* dl, ImVec2 pos, const std::string& s, bool lit) {
            static const std::set<std::string> kKeywords = { "public", "sealed", "class", "void", "if", "else", "true", "false",
                "new", "float", "int", "bool", "string", "return", "static", "private", "readonly", "const" };
            const ImU32 cText = lit ? IM_COL32(235, 242, 255, 255) : IM_COL32(212, 212, 216, 255);
            const ImU32 cKey = IM_COL32(86, 156, 214, 255), cFn = IM_COL32(220, 220, 170, 255), cStr = IM_COL32(214, 157, 133, 255),
                cNum = IM_COL32(181, 206, 168, 255), cCom = IM_COL32(106, 153, 85, 255), cType = IM_COL32(78, 201, 176, 255);
            float x = pos.x;
            const size_t n = s.size();
            auto emit = [&](size_t a, size_t b, ImU32 col) {
                if (b <= a) return;
                const char* pb = s.data() + a; const char* pe = s.data() + b;
                dl->AddText(ImVec2(x, pos.y), col, pb, pe);
                x += ImGui::CalcTextSize(pb, pe).x;
                };
            size_t i = 0;
            while (i < n) {
                const unsigned char c = static_cast<unsigned char>(s[i]);
                size_t j = i;
                if (c == ' ') { while (j < n && s[j] == ' ') ++j; emit(i, j, cText); }
                else if (c == '/' && i + 1 < n && s[i + 1] == '/') { j = n; emit(i, j, cCom); }
                else if (c == '"') { j = i + 1; while (j < n && s[j] != '"') { if (s[j] == '\\') ++j; ++j; } j = std::min(j + 1, n); emit(i, j, cStr); }
                else if (std::isdigit(c)) { while (j < n && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '.')) ++j; emit(i, j, cNum); }
                else if (std::isalpha(c) || c == '_') {
                    while (j < n && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_')) ++j;
                    const std::string w = s.substr(i, j - i);
                    ImU32 col = cText;
                    if (kKeywords.count(w)) col = cKey;
                    else if (j < n && s[j] == '(') col = cFn;
                    else if (std::isupper(static_cast<unsigned char>(w[0]))) col = cType;
                    emit(i, j, col);
                }
                else { j = i + 1; emit(i, j, cText); }
                i = j;
            }
        }

    } // namespace

    // ============================================================================================================
    //  Files
    // ============================================================================================================
    VisualScriptPanel::VisualScriptPanel(fs::path scriptsDir) : m_dir(std::move(scriptsDir)) {
        if (ImGui::GetCurrentContext()) {
            const fs::path font = (m_dir / ".." / ".." / "Assets" / "Fonts" / "Roboto-Medium.ttf").lexically_normal();
            std::error_code ec;
            if (fs::exists(font, ec)) {
                ImFontAtlas* fonts = ImGui::GetIO().Fonts;
                if (fonts->Fonts.empty()) fonts->AddFontDefault();   // keep the rest of the editor on the normal font
                m_font = fonts->AddFontFromFileTTF(PathToUtf8(font).c_str(), kFontSize);
            }
        }
        SDL_AddEventWatch(OnPinch, &m_pinch);
        LoadSuggestions();
        Rescan();
    }

    VisualScriptPanel::~VisualScriptPanel() {
        SDL_RemoveEventWatch(OnPinch, &m_pinch);
        SaveIfDirty();
    }

    void VisualScriptPanel::SaveIfDirty() {
        if (!m_dirty || !m_loadError.empty() || m_path.empty() || m_saveBlocked) return;
        Save();
        if (m_code.HasErrors())
            SAGE_LOG_WARN("Script '%s' has graph problems (marked ! in Visual Scripting), so the graph was not written to its .cs",
                PathToUtf8(m_path.stem()).c_str());
    }

    void VisualScriptPanel::SetStatus(std::string text, bool error) {
        m_status = std::move(text);
        m_statusError = error;
        m_statusTime = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
    }

    void VisualScriptPanel::LoadSuggestions() {
        m_keys = { "Space", "Enter", "Esc", "Tab", "Shift", "Ctrl", "Alt", "Left", "Right", "Up", "Down" };
        for (char c = 'A'; c <= 'Z'; ++c) m_keys.push_back(std::string(1, c));
        m_keys.insert(m_keys.end(), { "LeftClick", "RightClick", "MiddleClick" });
        m_actions.clear();

        std::istringstream in(ReadFile(m_dir / "controls.input"));   // optional: action names of the project
        std::string line;
        while (std::getline(in, line)) {
            const size_t a = line.find_first_not_of(" \t");
            if (a == std::string::npos || line[a] == '#' || line[a] == '[') continue;
            const size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string name = line.substr(a, eq - a);
            const size_t stop = name.find_first_of(" (\t");
            if (stop != std::string::npos) name = name.substr(0, stop);
            if (!name.empty()) m_actions.push_back(name);
        }
    }

    // The scripts: every .cs that has a class deriving from Script. Old three-file scripts are folded into one first.
    void VisualScriptPanel::Rescan() {
        std::error_code ec;
        const fs::path blueprints = BlueprintsDir();
        if (fs::exists(blueprints, ec)) {
            std::vector<std::string> legacy;
            for (fs::directory_iterator it(blueprints, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_regular_file(ec) && it->path().extension() == ".blueprint") legacy.push_back(it->path().stem().string());
            for (const std::string& name : legacy) {
                if (m_migrateFailed.count(name)) continue;
                const ScriptFiles::Result r = ScriptFiles::MigrateLegacy(m_dir, name);
                if (r.ok) {
                    SAGE_LOG_INFO("[script] %s is one file now: its blueprint was merged into %s.cs (the old files were kept as .migrated)", name.c_str(), name.c_str());
                    if (m_path == ScriptFiles::HandPath(m_dir, name)) m_mtime = {};   // reload it
                    if (onGenerated) onGenerated(ScriptFiles::HandPath(m_dir, name));
                }
                else { m_migrateFailed.insert(name); SAGE_LOG_ERROR("[script] could not merge blueprint %s into one file: %s", name.c_str(), r.error.c_str()); }
            }
        }

        m_entries.clear();
        if (fs::exists(m_dir, ec)) {
            for (fs::recursive_directory_iterator it(m_dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
                const std::string dirName = it->path().filename().string();
                if (it->is_directory(ec) && (dirName == "obj" || dirName == "bin" || dirName == "Blueprints")) { it.disable_recursion_pending(); continue; }
                if (!it->is_regular_file(ec) || it->path().extension() != ".cs") continue;
                const std::string key = it->path().string();
                const auto t = fs::last_write_time(it->path(), ec);
                auto cached = m_scriptCache.find(key);
                if (cached == m_scriptCache.end() || cached->second.first != t)
                    cached = m_scriptCache.insert_or_assign(key, std::make_pair(t, ScriptSource::DerivesFromScript(ReadFile(it->path())))).first;
                if (!cached->second.second) continue;
                m_entries.push_back({ fs::relative(it->path(), m_dir, ec).replace_extension("").generic_string(), it->path() });
            }
        }
        std::sort(m_entries.begin(), m_entries.end(), [](const Entry& a, const Entry& b) { return Lower(a.label) < Lower(b.label); });
    }

    void VisualScriptPanel::Open(const fs::path& path) {
        if (m_dirty && m_loadError.empty() && !m_path.empty()) Save();

        m_path = path;
        m_dirty = false;
        m_saveBlocked = false;
        m_undo.clear();
        m_redo.clear();
        m_selected.clear();
        m_order.clear();
        m_link = {};
        m_source = ReadFile(path);
        m_layout = ReadFile(LayoutPath());
        std::error_code ec;
        m_mtime = fs::last_write_time(path, ec);
        m_status.clear();
        LoadFromText(true);
        // An older file still ends with the "// #sage-graph" line: the next save moves it to the layout file.
        if (m_loadError.empty() && ScriptSource::HasEmbeddedLayout(m_source)) {
            m_dirty = true;
            m_saveAt = ImGui::GetCurrentContext() ? ImGui::GetTime() + 0.4 : 0.0;
        }
    }

    fs::path VisualScriptPanel::LayoutPath() const { return m_dir / "Layout" / (m_path.stem().string() + ".layout.json"); }

    // m_source -> m_graph. Used when a script is opened and whenever the file changed under us.
    void VisualScriptPanel::LoadFromText(bool resetView) {
        m_loadError.clear();
        m_loadWarnings.clear();
        const std::string cls = m_path.stem().string();
        ScriptSource::ReadResult r = ScriptSource::Read(m_source, cls, m_layout);
        if (!r.foundClass) m_loadError = r.warnings.empty() ? "No class that derives from Script was found." : r.warnings.front();
        else m_loadWarnings = r.warnings;
        for (const std::string& w : m_loadWarnings)   // e.g. "No node for 'where': ..." once per script, not on every reload
            if (m_loggedWarnings.insert(m_path.stem().string() + "|" + w).second) SAGE_LOG_WARN("[script] %s: %s", m_path.stem().string().c_str(), w.c_str());

        if (m_loadError.empty()) m_graph = std::move(r.graph);
        else m_graph = ScriptGraph::MakeEmpty(cls);   // shown read-only; never written over the file
        m_graph.name = cls;
        m_selected.clear();
        m_link = {};

        if (resetView) {
            m_zoom = 1.0f;
            m_panX = m_panY = 24.0f;
            m_fitZoom = 0.7f;   // show the whole graph, without making it hard to read
        }
        RefreshCode();
    }

    // What the file would contain with the graph as it is now: shown underneath, and the source of the node -> line map.
    void VisualScriptPanel::RefreshCode() {
        const ScriptSource::WriteResult w = ScriptSource::Write(m_source, m_graph);
        m_code = GeneratedCode{};
        m_code.diagnostics = w.diagnostics;
        const std::string& shown = w.ok ? w.text : m_source;
        if (w.ok) m_code.nodeLines = w.nodeLines;
        else m_code.diagnostics.push_back({ Diagnostic::Severity::Error, 0, w.error });
        m_code.text = shown;
        m_codeLines.clear();
        std::istringstream in(shown);
        for (std::string l; std::getline(in, l);) m_codeLines.push_back(l);
    }

    // The code editor (or Visual Studio, or git) changed the file: show it.
    void VisualScriptPanel::PollDisk() {
        if (m_path.empty()) return;
        std::error_code ec;
        const auto t = fs::last_write_time(m_path, ec);
        if (ec || t == m_mtime) return;
        m_mtime = t;
        const std::string text = ReadFile(m_path);
        if (text == m_source) return;
        if (m_dirty) {
            SAGE_LOG_WARN("[script] %s.cs changed while the graph had unsaved edits: showing the file's version", m_path.stem().string().c_str());
            m_dirty = false;
        }
        m_source = text;
        m_saveBlocked = false;
        m_undo.clear();
        m_redo.clear();
        LoadFromText(false);
        SetStatus("Updated from the code.", false);
    }

    bool VisualScriptPanel::Save() {
        if (m_path.empty() || !m_loadError.empty()) return false;
        std::error_code ec;
        // somebody else wrote the file since we read it: theirs wins, so typed code is never lost
        if (fs::exists(m_path, ec) && ReadFile(m_path) != m_source) {
            SAGE_LOG_WARN("[script] %s.cs changed on disk; the graph edits made since were dropped", m_path.stem().string().c_str());
            m_source = ReadFile(m_path);
            m_mtime = fs::last_write_time(m_path, ec);
            m_dirty = false;
            LoadFromText(false);
            return false;
        }

        const ScriptSource::WriteResult w = ScriptSource::Write(m_source, m_graph);
        if (!w.ok) { SetStatus(w.error, true); return false; }
        m_code.diagnostics = w.diagnostics;
        if (w.HasErrors()) {
            m_saveBlocked = true;
            SetStatus("Not written to the .cs yet: fix the problems marked ! first.", true);
            return false;
        }

        auto withoutLayout = [](const std::string& t) {
            const size_t at = t.rfind(ScriptSource::TrailerPrefix());
            return at == std::string::npos ? t : t.substr(0, at);
            };
        const bool codeChanged = withoutLayout(w.text) != withoutLayout(m_source);
        const bool layoutLineRemoved = ScriptSource::HasEmbeddedLayout(m_source);   // the old line at the end of the file goes away now
        if (w.text != m_source) {
            if (!WriteIfChanged(m_path, w.text)) {
                SetStatus("Could not write " + PathToUtf8(m_path), true);
                return false;
            }
            m_source = w.text;
            m_mtime = fs::last_write_time(m_path, ec);
        }
        if (w.layout != m_layout) {   // where the nodes sit: its own small file, so the script holds only code
            if (!WriteIfChanged(LayoutPath(), w.layout)) SAGE_LOG_WARN("[script] could not write %s (node positions are not saved)", PathToUtf8(LayoutPath()).c_str());
            else m_layout = w.layout;
        }
        m_dirty = false;
        SetStatus(codeChanged ? "Saved to the script. Press Play to use it." : "Saved.", false);
        if ((codeChanged || layoutLineRemoved) && onGenerated) onGenerated(m_path);
        return true;
    }

    bool VisualScriptPanel::Create(const std::string& name, bool example, std::string& error) {
        for (const Entry& e : m_entries)
            if (Lower(fs::path(e.label).stem().string()) == Lower(name)) { error = "A script with that name already exists."; return false; }

        // One script, one file: Name.cs. The graph is a view of it.
        const ScriptFiles::Result made = ScriptFiles::Create(m_dir, name, example);
        if (!made.ok) { error = made.error; return false; }
        for (const std::string& f : made.created) SAGE_LOG_INFO("[script] created %s", f.c_str());
        const fs::path path = ScriptFiles::HandPath(m_dir, name);
        if (onGenerated) onGenerated(path);
        Rescan();
        Open(path);
        return true;
    }

    // ============================================================================================================
    //  Graph editing
    // ============================================================================================================
    void VisualScriptPanel::GraphChanged() {
        m_dirty = true;
        m_saveBlocked = false;
        m_saveAt = ImGui::GetCurrentContext() ? ImGui::GetTime() + 0.4 : 0.0;   // written to the .cs a moment after the last change
        RefreshCode();
    }

    void VisualScriptPanel::PushUndo(json before) {
        if (m_undo.size() >= 100) m_undo.erase(m_undo.begin());
        m_undo.push_back(std::move(before));
        m_redo.clear();
    }

    void VisualScriptPanel::Restore(const json& snapshot) {
        ScriptGraph g;
        if (!ScriptGraph::FromJson(snapshot, g)) return;
        g.name = m_graph.name;
        m_graph = std::move(g);
        m_selected.clear();
        m_link = {};
        GraphChanged();
    }

    void VisualScriptPanel::Undo() {
        if (m_undo.empty()) return;
        m_redo.push_back(m_graph.ToJson());
        const json snap = m_undo.back();
        m_undo.pop_back();
        Restore(snap);
    }

    void VisualScriptPanel::Redo() {
        if (m_redo.empty()) return;
        m_undo.push_back(m_graph.ToJson());
        const json snap = m_redo.back();
        m_redo.pop_back();
        Restore(snap);
    }

    int VisualScriptPanel::AddNodeAt(const std::string& type, float x, float y) {
        const json before = m_graph.ToJson();
        const int id = m_graph.AddNode(type, x, y);
        if (!id) return 0;
        PushUndo(before);
        m_selected = { id };
        m_selectionChanged = true;
        GraphChanged();
        return id;
    }

    void VisualScriptPanel::DeleteSelected() {
        if (m_selected.empty()) return;
        PushUndo(m_graph.ToJson());
        for (const int id : m_selected) m_graph.RemoveNode(id);
        m_selected.clear();
        GraphChanged();
    }

    // ============================================================================================================
    //  View
    // ============================================================================================================
    void VisualScriptPanel::ZoomAround(float zoom, float viewX, float viewY) {
        zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
        if (std::fabs(zoom - 1.0f) < 0.02f) zoom = 1.0f;
        const float ratio = zoom / m_zoom;
        m_panX = viewX - (viewX - m_panX) * ratio;
        m_panY = viewY - (viewY - m_panY) * ratio;
        m_zoom = zoom;
    }

    void VisualScriptPanel::FitView(float smallestZoom) {
        const float k = UiScale(), margin = 24.0f;
        if (m_graph.nodes.empty()) { m_zoom = 1.0f; m_panX = m_panY = margin; return; }
        ImVec2 lo(1e9f, 1e9f), hi(-1e9f, -1e9f);
        for (const GraphNode& n : m_graph.nodes) {
            const NodeBox b = Layout(n);
            lo.x = std::min(lo.x, n.x); lo.y = std::min(lo.y, n.y);
            hi.x = std::max(hi.x, n.x + b.size.x); hi.y = std::max(hi.y, n.y + b.size.y);
        }
        const float fit = std::min((m_viewW - margin * 2.0f) / ((hi.x - lo.x) * k), (m_viewH - margin * 2.0f) / ((hi.y - lo.y) * k));
        m_zoom = std::clamp(fit, smallestZoom, 1.0f);
        const float s = m_zoom * k;
        // centred; a graph too big for the view starts at its top left corner
        m_panX = std::max(margin, (m_viewW - (hi.x - lo.x) * s) * 0.5f) - lo.x * s;
        m_panY = std::max(margin, (m_viewH - (hi.y - lo.y) * s) * 0.5f) - lo.y * s;
    }

    // ============================================================================================================
    //  Drawing
    // ============================================================================================================
    void VisualScriptPanel::Draw() {
        if (!ImGui::GetCurrentContext()) return;

        const double now = ImGui::GetTime();
        if (now - m_lastScan > 2.0) { m_lastScan = now; Rescan(); }
        if (now - m_lastPoll > 0.4) { m_lastPoll = now; PollDisk(); }
        if (m_dirty && !m_saveBlocked && now >= m_saveAt && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) SaveIfDirty();
        if (!m_autoOpened) {
            m_autoOpened = true;
            if (!m_entries.empty()) Open(m_entries.front().path);
        }

        ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) Save();

        DrawToolbar();

        if (m_path.empty()) {
            ImGui::Spacing();
            ImGui::TextUnformatted("No script is open.");
            ImGui::TextWrapped("The graph is another way to see and edit a script's C# code (<Name>.cs). Nodes you add write code into the file; "
                "code you type in the Script Editor shows up here as nodes.");
            ImGui::Spacing();
            if (PrimaryButton("New script...")) m_openNew = true;
            m_pinch.factor = 1.0f;
            DrawPopups();
            return;
        }

        if (m_loadError.empty()) DrawRunsOn();
        else ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "Cannot read this script as a graph: %s (it is shown empty and the file will not be touched)", m_loadError.c_str());

        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        const float captionH = ImGui::GetTextLineHeightWithSpacing() * 2.0f + 2.0f;
        const float codeBarH = ImGui::GetFrameHeight();
        constexpr float kSplitH = 5.0f;
        const float fixed = captionH + codeBarH + spacing * 2.0f + (m_showCode ? kSplitH + spacing * 2.0f : 0.0f);
        const float body = std::max(150.0f, ImGui::GetContentRegionAvail().y - fixed);
        const float graphH = m_showCode ? std::clamp(body * m_split, 90.0f, std::max(90.0f, body - 50.0f)) : body;

        if (m_showPalette && m_loadError.empty() && ImGui::GetContentRegionAvail().x > 430.0f * UiScale()) {
            DrawPalette(graphH);
            ImGui::SameLine();
        }
        DrawCanvas(graphH);

        if (m_showCode) {   // splitter between the graph and the code
            ImGui::InvisibleButton("##split", ImVec2(-1.0f, kSplitH));
            const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            if (ImGui::IsItemActive()) m_split = std::clamp(m_split + io.MouseDelta.y / body, 0.15f, 0.9f);
            if (hot) {
                const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, (a.y + b.y) * 0.5f), ImVec2(b.x, (a.y + b.y) * 0.5f),
                    ImGui::GetColorU32(ImGuiCol_SeparatorHovered), 2.0f);
            }
        }

        // "Generated C#" bar: click to show or hide the code
        if (ImGui::ArrowButton("##codetoggle", m_showCode ? ImGuiDir_Down : ImGuiDir_Right)) m_showCode = !m_showCode;
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Generated C#");
        if (ImGui::IsItemClicked()) m_showCode = !m_showCode;
        ImGui::SameLine();
        ImGui::TextDisabled("%s  -  %zu nodes, %zu lines", ScriptGraph::ClassNameFor(m_graph.name).c_str(), m_graph.nodes.size(), m_codeLines.size());

        if (m_showCode) DrawCode(std::max(30.0f, body - graphH));
        DrawCaption();
        DrawPopups();
        m_selectionChanged = false;
    }

    void VisualScriptPanel::DrawToolbar() {
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const bool open = !m_path.empty();
        const bool editable = open && m_loadError.empty();

        std::string preview = "Select a script";
        for (const Entry& e : m_entries) if (e.path == m_path) preview = e.label;
        if (m_dirty) preview += " *";
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 13.0f);
        if (ImGui::BeginCombo("##bp", preview.c_str())) {
            for (const Entry& e : m_entries)
                if (ImGui::Selectable(e.label.c_str(), e.path == m_path)) Open(e.path);
            ImGui::EndCombo();
        }
        SameLineIfFits(ButtonWidth("New"), right);
        if (ImGui::Button("New")) m_openNew = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("New script");
        if (!open) return;

        ImGui::BeginDisabled(!editable);
        const float editW = ButtonWidth("Save") + ButtonWidth("Undo") + ButtonWidth("Redo") + ImGui::GetStyle().ItemSpacing.x * 2.0f;
        ToolbarDivider(editW, right);
        if (ImGui::Button("Save")) Save();
        ImGui::SameLine();
        ImGui::BeginDisabled(m_undo.empty());
        if (ImGui::Button("Undo")) Undo();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(m_redo.empty());
        if (ImGui::Button("Redo")) Redo();
        ImGui::EndDisabled();

        const bool building = isBuilding && isBuilding();
        const char* buildLabel = building ? "Building..." : "Build";
        ToolbarDivider(ButtonWidth(buildLabel) + ButtonWidth("Code") + ImGui::GetStyle().ItemSpacing.x, right);
        ImGui::BeginDisabled(!onBuild || building);
        if (ImGui::Button(buildLabel)) { SaveIfDirty(); onBuild(); }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Saves, then compiles all C# scripts.\nPlay does this by itself; use it to reload a running game.");
        ImGui::SameLine();
        ImGui::BeginDisabled(!onOpenCode);
        if (ImGui::Button("Code")) { SaveIfDirty(); onOpenCode(m_path); }
        ImGui::EndDisabled();
        ImGui::EndDisabled();   // editable

        // view controls, pushed to the right
        char percent[16];
        std::snprintf(percent, sizeof(percent), "%d%%###zoom", static_cast<int>(std::lround(m_zoom * 100.0f)));
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float percentW = ImGui::CalcTextSize("200%").x + ImGui::GetStyle().FramePadding.x * 2.0f;
        const float side = ImGui::GetFrameHeight();
        const float viewW = ButtonWidth("Nodes") + side * 2.0f + percentW + ButtonWidth("Fit") + gap * 6.0f;
        if (ImGui::GetItemRectMax().x + gap + viewW <= right) ImGui::SameLine(0.0f, right - ImGui::GetItemRectMax().x - viewW);

        const bool showing = m_showPalette;
        if (!showing) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(0, 0, 0, 0));
        if (ImGui::Button("Nodes")) m_showPalette = !m_showPalette;
        if (!showing) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show or hide the node list");
        ImGui::SameLine(0.0f, gap * 3.0f);
        if (ImGui::Button("-##zoomout", ImVec2(side, 0.0f))) ZoomAround(m_zoom / 1.2f, m_viewW * 0.5f, m_viewH * 0.5f);
        ImGui::SameLine();
        if (ImGui::Button(percent, ImVec2(percentW, 0.0f))) ZoomAround(1.0f, m_viewW * 0.5f, m_viewH * 0.5f);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Zoom: %s + wheel, or pinch on a trackpad.\nClick for 100%%.",
                ImGui::GetIO().ConfigMacOSXBehaviors ? "Cmd" : "Ctrl");
        ImGui::SameLine();
        if (ImGui::Button("+##zoomin", ImVec2(side, 0.0f))) ZoomAround(m_zoom * 1.2f, m_viewW * 0.5f, m_viewH * 0.5f);
        ImGui::SameLine();
        if (ImGui::Button("Fit")) m_fitZoom = kMinZoom;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show the whole graph");
    }

    // Which objects run this blueprint.
    void VisualScriptPanel::DrawRunsOn() {
        if (!runsOn) return;
        const std::string cls = ScriptGraph::ClassNameFor(m_graph.name);
        const std::vector<RunTarget> targets = runsOn(cls);
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const bool playing = isPlaying && isPlaying();
        const bool broken = m_code.HasErrors();

        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Runs on");
        const RunTarget* remove = nullptr;
        if (targets.empty()) {
            const char* none = "no object yet, so it never runs";
            SameLineIfFits(ImGui::CalcTextSize(none).x, right);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImVec4(1.0f, 0.81f, 0.29f, 1.0f), "%s", none);
        }
        for (size_t i = 0; i < targets.size(); ++i) {   // one chip per object, with a button that takes the script off it
            const RunTarget& t = targets[i];
            const std::string name = (t.spawned ? "every " : "") + t.name;
            ImGui::PushID(static_cast<int>(i));
            SameLineIfFits(ButtonWidth(name.c_str()) + ButtonWidth("x"), right);
            ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(38, 92, 62, 255));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(38, 92, 62, 255));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(38, 92, 62, 255));
            ImGui::Button((name + "##name").c_str());
            ImGui::PopStyleColor(3);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(t.spawned ? "Every '%s' the game creates runs this" : "The object '%s' runs this", t.name.c_str());
            ImGui::SameLine(0.0f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(38, 92, 62, 255));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(170, 60, 55, 255));
            if (ImGui::Button("x") && onDetach) remove = &t;
            ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Take it off '%s'", t.name.c_str());
            ImGui::PopID();
        }
        if (remove) {
            const Result r = onDetach(cls, *remove);
            SetStatus(r.message, !r.ok);
        }

        SameLineIfFits(ButtonWidth("Add to game"), right, ImGui::GetStyle().ItemSpacing.x * 3.0f);
        ImGui::BeginDisabled(!onAddToGame || broken || playing || !targets.empty());
        if (PrimaryButton("Add to game", targets.empty())) {
            SaveIfDirty();
            const Result r = onAddToGame(cls);
            SetStatus(r.message, !r.ok);
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", broken ? "Fix the problems marked ! first" : playing ? "Stop the game first" :
                !targets.empty() ? "It is in the game already" : "Makes a new object that runs this blueprint");

        const std::string selected = selectionName ? selectionName() : std::string();
        const std::string attach = (selected.empty() ? std::string("Attach to selected") : "Attach to " + selected) + "###attach";
        SameLineIfFits(ButtonWidth(attach.c_str()), right);
        ImGui::BeginDisabled(!onAttach || broken || selected.empty());
        if (ImGui::Button(attach.c_str())) {
            SaveIfDirty();
            const Result r = onAttach(cls);
            SetStatus(r.message, !r.ok);
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", broken ? "Fix the problems marked ! first" : selected.empty() ?
                "Select an object in the Hierarchy first.\nPress Play to see the objects the game creates, such as the Player." :
                "The selected object runs this blueprint (\"this object\" in the nodes means it)");

        if (!m_status.empty() && (m_statusError || ImGui::GetTime() - m_statusTime < 12.0)) {
            ImGui::PushStyleColor(ImGuiCol_Text, m_statusError ? ImVec4(1.0f, 0.5f, 0.4f, 1.0f) : ImVec4(0.6f, 0.9f, 0.6f, 1.0f));
            ImGui::TextWrapped("%s", m_status.c_str());
            ImGui::PopStyleColor();
            if (ImGui::IsItemClicked()) m_status.clear();
        }
    }

    // The list of nodes: click one, or drag it onto the graph.
    void VisualScriptPanel::DrawPalette(float height) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(26, 27, 32, 255));
        ImGui::BeginChild("##palette", ImVec2(168.0f * UiScale(), height), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX);
        ImGui::PopStyleColor();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##find", "Find a node", m_paletteFilter, sizeof(m_paletteFilter));
        const std::string needle = Lower(m_paletteFilter);

        auto dot = [](ImVec2 at, const std::string& category) {
            ImGui::GetWindowDrawList()->AddCircleFilled(at, ImGui::GetFontSize() * 0.28f, CategoryColor(category));
            ImGui::GetWindowDrawList()->AddCircle(at, ImGui::GetFontSize() * 0.28f, IM_COL32(255, 255, 255, 70));
            };
        auto item = [&](const NodeDesc& d) {
            if (ImGui::Selectable((d.title + "##" + d.type).c_str())) {   // into the middle of what is visible
                const float s = m_zoom * UiScale(), step = static_cast<float>(m_addOffset++ % 6) * 24.0f;
                AddNodeAt(d.type, (m_viewW * 0.5f - m_panX) / s - kNodeW * 0.5f + step, (m_viewH * 0.3f - m_panY) / s + step);
            }
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("SAGE_NODE", d.type.c_str(), d.type.size() + 1);
                ImGui::TextUnformatted(d.title.c_str());
                ImGui::EndDragDropSource();
            }
            else if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay)) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
                ImGui::TextUnformatted(d.doc.c_str());
                ImGui::PopTextWrapPos();
                ImGui::TextDisabled("Click, or drag onto the graph");
                ImGui::EndTooltip();
            }
            };

        ImGui::Spacing();
        if (!needle.empty()) {
            bool any = false;
            for (const NodeDesc* dp : AllNodeDescPtrs()) {
                const NodeDesc& d = *dp;
                if (Lower(d.title).find(needle) == std::string::npos && Lower(d.category).find(needle) == std::string::npos) continue;
                const ImVec2 p = ImGui::GetCursorScreenPos();
                dot(ImVec2(p.x + ImGui::GetFontSize() * 0.4f, p.y + ImGui::GetTextLineHeight() * 0.5f), d.category);
                ImGui::Indent(ImGui::GetFontSize());
                item(d);
                ImGui::Unindent(ImGui::GetFontSize());
                any = true;
            }
            if (!any) ImGui::TextDisabled("No node matches");
        }
        else {
            for (const std::string& cat : NodeCategories()) {
                const bool first = cat == "Events" || cat == "Logic" || cat == "Input" || cat == "Movement";
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const bool isOpen = ImGui::TreeNodeEx(cat.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth |
                    (first ? ImGuiTreeNodeFlags_DefaultOpen : 0), "    %s", cat.c_str());
                dot(ImVec2(p.x + ImGui::GetTreeNodeToLabelSpacing() + ImGui::GetFontSize() * 0.35f,
                    p.y + ImGui::GetTextLineHeight() * 0.5f), cat);
                if (!isOpen) continue;
                for (const NodeDesc* d : AllNodeDescPtrs()) if (d->category == cat) item(*d);
                ImGui::TreePop();
            }
        }
        ImGui::EndChild();
    }

    void VisualScriptPanel::DrawNodeMenu(const char* popupId, float x, float y) {
        if (!ImGui::BeginPopup(popupId)) return;

        auto item = [&](const NodeDesc& d, bool showCategory) {
            std::string label = d.title;
            if (showCategory) label += "   (" + d.category + ")";
            if (ImGui::Selectable(label.c_str())) {
                AddNodeAt(d.type, x, y);
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", d.doc.c_str());
            };

        if (m_focusFilter) { ImGui::SetKeyboardFocusHere(); m_focusFilter = false; }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
        ImGui::InputTextWithHint("##filter", "Search nodes...", m_menuFilter, sizeof(m_menuFilter));
        const std::string needle = Lower(m_menuFilter);
        ImGui::Separator();
        if (needle.empty()) {
            for (const std::string& cat : NodeCategories()) {
                if (!ImGui::BeginMenu(cat.c_str())) continue;
                for (const NodeDesc* d : AllNodeDescPtrs()) if (d->category == cat) item(*d, false);
                ImGui::EndMenu();
            }
        }
        else {
            for (const NodeDesc* d : AllNodeDescPtrs())
                if (Lower(d->title).find(needle) != std::string::npos || Lower(d->category).find(needle) != std::string::npos) item(*d, true);
        }
        ImGui::EndPopup();
    }

    void VisualScriptPanel::DrawCanvas(float height) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##canvas", ImVec2(0.0f, height), ImGuiChildFlags_Borders,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();

        ImGuiIO& io = ImGui::GetIO();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImVec2 size = ImGui::GetContentRegionAvail();
        size.x = std::max(size.x, 1.0f);
        size.y = std::max(size.y, 1.0f);
        m_viewW = size.x;
        m_viewH = size.y;
        const bool editable = m_loadError.empty();
        const ImVec2 mouse = io.MousePos;

        if (m_fitZoom > 0.0f && size.x > 50.0f) { FitView(m_fitZoom); m_fitZoom = 0.0f; }

        // zoom: Ctrl + wheel (Dear ImGui reports Cmd as Ctrl on a Mac) and trackpad pinch; plain wheel / two fingers pan
        const float pinch = m_pinch.factor;
        m_pinch.factor = 1.0f;
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
            if (pinch != 1.0f) ZoomAround(m_zoom * pinch, mouse.x - origin.x, mouse.y - origin.y);
            if (io.KeyCtrl) {
                if (io.MouseWheel != 0.0f)
                    ZoomAround(m_zoom * std::pow(1.12f, std::clamp(io.MouseWheel, -3.0f, 3.0f)), mouse.x - origin.x, mouse.y - origin.y);
            }
            else {
                float wheelX = io.MouseWheelH, wheelY = io.MouseWheel;
                if (io.KeyShift && wheelX == 0.0f) { wheelX = wheelY; wheelY = 0.0f; }
                m_panX += wheelX * 40.0f;
                m_panY += wheelY * 40.0f;
            }
        }

        const float s = m_zoom * UiScale();   // screen pixels per graph unit

        // background + grid
        dl->AddRectFilled(origin, origin + size, IM_COL32(21, 22, 26, 255));
        float step = 24.0f * s;
        while (step < 12.0f) step *= 5.0f;
        for (int axis = 0; axis < 2; ++axis) {
            const float pan = axis == 0 ? m_panX : m_panY, length = axis == 0 ? size.x : size.y;
            for (int i = static_cast<int>(std::ceil(-pan / step)); pan + static_cast<float>(i) * step < length; ++i) {
                const float at = std::floor(pan + static_cast<float>(i) * step);
                const ImU32 col = (i % 5 == 0) ? IM_COL32(255, 255, 255, 13) : IM_COL32(255, 255, 255, 5);
                if (axis == 0) dl->AddLine(origin + ImVec2(at, 0.0f), origin + ImVec2(at, size.y), col);
                else           dl->AddLine(origin + ImVec2(0.0f, at), origin + ImVec2(size.x, at), col);
            }
        }

        // empty canvas: pan, deselect, add-node menu
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##bg", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
        if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyShift) { m_selected.clear(); m_selectionChanged = true; }
        if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f))) {
            m_panX += io.MouseDelta.x;
            m_panY += io.MouseDelta.y;
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        }
        bool openNodeMenu = false, openContext = false, openPick = false;
        std::string tip;   // tooltips and menus are shown after the zoomed font is gone
        if (editable && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            m_menuX = (mouse.x - origin.x - m_panX) / s;
            m_menuY = (mouse.y - origin.y - m_panY) / s;
            openNodeMenu = true;
        }

        // z-order bookkeeping
        m_order.erase(std::remove_if(m_order.begin(), m_order.end(), [&](int id) { return !m_graph.Find(id); }), m_order.end());
        for (const GraphNode& n : m_graph.nodes)
            if (std::find(m_order.begin(), m_order.end(), n.id) == m_order.end()) m_order.push_back(n.id);

        // diagnostics per node
        std::unordered_map<int, Diagnostic::Severity> diag;
        for (const Diagnostic& d : m_code.diagnostics) {
            auto it = diag.find(d.node);
            if (it == diag.end() || d.severity == Diagnostic::Severity::Error) diag[d.node] = d.severity;
        }

        // layout, on screen
        std::vector<NodeBox> boxes;
        for (const GraphNode& n : m_graph.nodes) {
            NodeBox b = Layout(n);
            b.min = origin + ImVec2(m_panX + n.x * s, m_panY + n.y * s);
            b.max = b.min + b.size * s;
            for (PinInfo& p : b.pins) p.pos = b.min + p.local * s;
            boxes.push_back(std::move(b));
        }
        auto findBox = [&](int id) -> const NodeBox* { for (const NodeBox& b : boxes) if (b.id == id) return &b; return nullptr; };
        auto pinPos = [&](int id, const std::string& pin, bool output, ImVec2& out) {
            const NodeBox* b = findBox(id);
            if (!b) return false;
            for (const PinInfo& p : b->pins) if (p.name == pin && p.output == output) { out = p.pos; return true; }
            return false;
            };

        // links (under the nodes)
        for (const GraphLink& l : m_graph.links) {
            ImVec2 a, b;
            if (!pinPos(l.from, l.fromPin, true, a) || !pinPos(l.to, l.toPin, false, b)) continue;
            const NodeBox* fb = findBox(l.from);
            const bool flow = (l.toPin == kFlowInPin);
            PinType type = PinType::Flow;
            if (!flow && fb) for (const PinInfo& p : fb->pins) if (p.name == l.fromPin && p.output) type = p.type;
            const bool hot = m_selected.count(l.from) || m_selected.count(l.to);
            const ImU32 col = flow ? IM_COL32(232, 234, 240, hot ? 255 : 190) : (PinColor(type) & 0x00FFFFFF) | (hot ? 0xFF000000 : 0xC4000000);
            DrawWire(dl, a, b, col, std::max(1.2f, (flow ? 2.8f : 2.0f) * s * (hot ? 1.35f : 1.0f)), s);
        }

        // The nodes use their own font at the zoomed size, and widgets that shrink and grow with it.
        ImGui::PushFont(m_font, kFontSize * m_zoom);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(5.0f * s, 2.5f * s));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f * s);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f * s, 3.0f * s));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(3.0f * s, 3.0f * s));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(15, 16, 20, 255));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(42, 47, 60, 255));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(52, 60, 80, 255));
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(52, 56, 68, 255));

        ImFont* font = ImGui::GetFont();
        const float fontPx = ImGui::GetFontSize();
        const float lineH = ImGui::GetTextLineHeight();
        auto text = [&](ImVec2 at, ImU32 col, const char* t) { dl->AddText(font, fontPx, at, col, t); };

        int pendingDelete = 0;
        const std::vector<int> order = m_order;
        for (const int id : order) {
            GraphNode* gn = m_graph.Find(id);
            const NodeBox* bp = findBox(id);
            if (!gn || !bp) continue;
            const NodeBox& box = *bp;
            const NodeDesc* d = box.desc;
            const bool selected = m_selected.count(id) != 0;
            ImGui::PushID(id);

            // body: select, drag, context menu
            ImGui::SetCursorScreenPos(box.min);
            ImGui::SetNextItemAllowOverlap();
            ImGui::InvisibleButton("##body", box.max - box.min, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                if (io.KeyShift) { if (selected) m_selected.erase(id); else m_selected.insert(id); }
                else if (!selected) m_selected = { id };
                m_selectionChanged = true;
                m_editSnapshot = m_graph.ToJson();
                m_dragMoved = false;
                m_order.erase(std::remove(m_order.begin(), m_order.end(), id), m_order.end());
                m_order.push_back(id);   // bring to front
            }
            if (editable && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f) && !m_link.active &&
                (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
                for (const int sid : m_selected)
                    if (GraphNode* sn = m_graph.Find(sid)) { sn->x += io.MouseDelta.x / s; sn->y += io.MouseDelta.y / s; }
                m_dragMoved = true;
                GraphChanged();
            }
            if (ImGui::IsItemDeactivated()) {
                if (m_dragMoved) PushUndo(m_editSnapshot);
                else if (!io.KeyShift && m_selected.size() > 1 && ImGui::IsItemHovered()) { m_selected = { id }; m_selectionChanged = true; }
                m_dragMoved = false;
            }
            if (editable && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                if (!selected) { m_selected = { id }; m_selectionChanged = true; }
                m_menuNode = id;
                openContext = true;
            }

            // visuals
            const auto dit = diag.find(id);
            ImU32 border = IM_COL32(66, 70, 84, 255);
            float thick = 1.0f;
            if (dit != diag.end()) border = dit->second == Diagnostic::Severity::Error ? IM_COL32(230, 80, 70, 255) : IM_COL32(230, 180, 60, 255);
            if (selected) { border = IM_COL32(100, 168, 255, 255); thick = 2.0f; }
            const float round = 9.0f * s;
            const ImU32 head = d ? CategoryColor(d->category) : IM_COL32(150, 40, 40, 255);
            dl->AddRectFilled(box.min + ImVec2(0.0f, 5.0f * s), box.max + ImVec2(0.0f, 6.0f * s), IM_COL32(0, 0, 0, 55), round + 2.0f);
            dl->AddRectFilled(box.min, box.max, IM_COL32(34, 36, 44, 250), round);
            dl->AddRectFilled(box.min, ImVec2(box.max.x, box.min.y + kHeaderH * s), head, round, ImDrawFlags_RoundCornersTop);
            dl->AddLine(ImVec2(box.min.x, box.min.y + kHeaderH * s), ImVec2(box.max.x, box.min.y + kHeaderH * s), IM_COL32(255, 255, 255, 34));
            dl->AddRect(box.min, box.max, border, round, 0, thick);
            auto rowY = [&](float top) { return box.min.y + top * s + (kRowH * s - lineH) * 0.5f; };
            text(ImVec2(box.min.x + kPadX * s, box.min.y + (kHeaderH * s - lineH) * 0.5f), IM_COL32(248, 249, 252, 255),
                d ? d->title.c_str() : gn->type.c_str());
            if (dit != diag.end()) {
                const ImVec2 c(box.max.x - 14.0f * s, box.min.y + kHeaderH * s * 0.5f);
                dl->AddCircleFilled(c, 8.0f * s, border);
                text(ImVec2(c.x - font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, "!").x * 0.5f, c.y - lineH * 0.5f), IM_COL32(25, 20, 10, 255), "!");
            }

            const ImU32 cLabel = IM_COL32(200, 203, 212, 255), cDim = IM_COL32(135, 140, 154, 255);
            auto rightText = [&](float top, ImU32 col, const char* t) {
                text(ImVec2(box.max.x - 15.0f * s - font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, t).x, rowY(top)), col, t);
                };
            if (!d) {
                text(ImVec2(box.min.x + kPadX * s, rowY(kHeaderH + 2.0f)), cDim, "Unknown node type");
            }
            else {
                if (d->kind == NodeKind::Event) text(ImVec2(box.min.x + kPadX * s, rowY(kHeaderH + 2.0f)), cDim, d->subtitle.c_str());
                if (d->kind == NodeKind::Value) rightText(kHeaderH + 2.0f, cDim, PinTypeName(d->outputs[0].type));
                if (d->flowOuts.size() > 1 || (d->flowOuts.size() == 1 && d->flowOuts[0] != "then"))   // True / False, or a loop's Body
                    for (size_t i = 0; i < d->flowOuts.size(); ++i)
                        rightText(kHeaderH + 2.0f + static_cast<float>(i) * kRowH, cLabel, d->flowOuts[i].c_str());
            }

            // input rows: label + inline editor (or just the label when a wire is plugged in)
            if (d) {
                for (const PinDesc& pin : d->inputs) {
                    float top = 0.0f;
                    for (const PinInfo& pi : box.pins) if (!pi.output && !pi.flow && pi.name == pin.name) top = pi.local.y - kRowH * 0.5f;
                    text(ImVec2(box.min.x + 14.0f * s, rowY(top)), cLabel, pin.name.c_str());
                    if (m_graph.LinkIntoInput(id, pin.name) || !editable) continue;

                    const float labelEnd = 14.0f * s + font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, pin.name.c_str()).x + 8.0f * s;
                    const float wx = std::max(kNodeW * 0.42f * s, labelEnd), ww = std::max(20.0f * s, kNodeW * s - wx - 9.0f * s);
                    ImGui::PushID(pin.name.c_str());
                    const float fh = ImGui::GetFrameHeight();
                    ImGui::SetCursorScreenPos(ImVec2(box.min.x + wx, box.min.y + top * s + (kRowH * s - fh) * 0.5f));
                    const json v = m_graph.GetValue(*gn, pin);
                    if (IsExprValue(v) || gn->type == "Code.Statement") {
                        // C# text from the script: shown as it is. It is edited in the code editor, so a long line can never be cut here.
                        const std::string full = IsExprValue(v) ? v["expr"].get<std::string>() : (v.is_string() ? v.get<std::string>() : std::string());
                        std::string first = full;
                        if (const size_t nl = first.find('\n'); nl != std::string::npos) first = first.substr(0, nl) + " ...";
                        char shown[256];
                        std::snprintf(shown, sizeof(shown), "%s", first.c_str());
                        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(150, 200, 150, 255));
                        ImGui::SetNextItemWidth(ww);
                        ImGui::InputText("##v", shown, sizeof(shown), ImGuiInputTextFlags_ReadOnly);
                        ImGui::PopStyleColor();
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n\nThis is C# code from your script. Edit it in the code editor (the Code button), or plug a wire into this pin.", full.c_str());
                        ImGui::PopID();
                        continue;
                    }
                    json nv = v;
                    bool changed = false;
                    switch (pin.type) {
                    case PinType::Float: {
                        float f = v.get<float>();
                        ImGui::SetNextItemWidth(ww);
                        changed = ImGui::DragFloat("##v", &f, std::max(0.01f, std::fabs(f) * 0.01f), 0.0f, 0.0f, "%.3g");
                        if (changed) nv = f;
                        break;
                    }
                    case PinType::Int: {
                        int n = static_cast<int>(std::llround(v.get<double>()));
                        ImGui::SetNextItemWidth(ww);
                        changed = ImGui::DragInt("##v", &n, 0.2f);
                        if (changed) nv = n;
                        break;
                    }
                    case PinType::Bool: {
                        bool b = v.get<bool>();
                        changed = ImGui::Checkbox("##v", &b);
                        if (changed) nv = b;
                        break;
                    }
                    case PinType::String: {
                        char buf[128];
                        std::snprintf(buf, sizeof(buf), "%s", v.get<std::string>().c_str());
                        const bool pick = !pin.suggest.empty();
                        ImGui::SetNextItemWidth(pick ? ww - fh - 2.0f * s : ww);
                        changed = ImGui::InputText("##v", buf, sizeof(buf));
                        if (changed) nv = std::string(buf);
                        break;
                    }
                    default: break;
                    }
                    if (ImGui::IsItemActivated()) m_editSnapshot = m_graph.ToJson();
                    if (changed) { gn->values[pin.name] = nv; GraphChanged(); }
                    if (ImGui::IsItemDeactivatedAfterEdit()) PushUndo(m_editSnapshot);

                    if (pin.type == PinType::String && !pin.suggest.empty()) {
                        ImGui::SameLine(0.0f, 2.0f * s);
                        if (ImGui::ArrowButton("##pick", ImGuiDir_Down)) { m_menuNode = id; m_menuPin = pin.name; openPick = true; }
                    }
                    ImGui::PopID();
                }
            }

            // pins
            const float grab = std::max(7.0f, 10.0f * s);
            for (const PinInfo& pin : box.pins) {
                const bool linked = m_graph.HasLinkTouching(id, pin.name) &&
                    (pin.flow ? true : (pin.output ? true : m_graph.LinkIntoInput(id, pin.name) != nullptr));
                const bool near = (mouse.x - pin.pos.x) * (mouse.x - pin.pos.x) + (mouse.y - pin.pos.y) * (mouse.y - pin.pos.y) < grab * grab;
                const ImU32 col = PinColor(pin.type);
                const float r = 5.2f * s * (near ? 1.2f : 1.0f);
                if (pin.flow) {
                    const ImVec2 a(pin.pos.x - r, pin.pos.y - r * 1.15f), b(pin.pos.x - r, pin.pos.y + r * 1.15f), c(pin.pos.x + r * 1.15f, pin.pos.y);
                    dl->AddTriangleFilled(a, b, c, (linked || near) ? col : IM_COL32(34, 36, 44, 255));
                    dl->AddTriangle(a, b, c, col, std::max(1.0f, 1.5f * s));
                }
                else {
                    dl->AddCircleFilled(pin.pos, r, (linked || near) ? col : IM_COL32(34, 36, 44, 255));
                    dl->AddCircle(pin.pos, r, col, 0, std::max(1.0f, 1.7f * s));
                }
                if (!editable) continue;

                ImGui::SetCursorScreenPos(pin.pos - ImVec2(grab * 0.85f, grab * 0.85f));
                const std::string pid = std::string("##pin_") + (pin.output ? "o_" : "i_") + pin.name;
                ImGui::InvisibleButton(pid.c_str(), ImVec2(grab * 1.7f, grab * 1.7f));
                if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                {
                    m_editSnapshot = m_graph.ToJson();
                    m_link = { true, id, pin.name, pin.output };
                    if (!pin.output && !pin.flow) {   // pick up the wire that is plugged in
                        if (const GraphLink* l = m_graph.LinkIntoInput(id, pin.name)) {
                            const GraphLink copy = *l;
                            m_graph.RemoveLink(copy);
                            GraphChanged();
                            m_link = { true, copy.from, copy.fromPin, true };
                        }
                    }
                }
                if (ImGui::IsItemHovered() && !m_link.active)
                    tip = PinHelpText(pin.type, pin.output) + "\nDrag from here to connect.";
            }
            ImGui::PopID();
        }

        if (m_graph.nodes.empty())
            dl->AddText(origin + ImVec2(20, 20), IM_COL32(140, 144, 156, 255), "Empty graph. Pick a node on the left, or right-click here.");

        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(4);
        ImGui::PopFont();

        // a wire being dragged
        if (m_link.active) {
            ImVec2 src;
            if (pinPos(m_link.node, m_link.pin, m_link.fromOutput, src)) {
                const NodeBox* sb = findBox(m_link.node);
                PinType t = PinType::Flow;
                if (sb) for (const PinInfo& p : sb->pins) if (p.name == m_link.pin && p.output == m_link.fromOutput) t = p.type;
                const ImU32 col = PinColor(t);
                const float thickness = std::max(1.5f, 2.5f * s);
                if (m_link.fromOutput) DrawWire(dl, src, mouse, col, thickness, s);
                else                   DrawWire(dl, mouse, src, col, thickness, s);

                // find the pin the wire would connect to
                const float reach = std::max(14.0f, 18.0f * s);
                const PinInfo* best = nullptr; const NodeBox* bestBox = nullptr; float bestD = reach * reach;
                std::string why;                       // why the closest pin in reach refuses the wire
                const NodeBox* overBox = nullptr;      // the node under the mouse (for a drop on its body)
                for (const NodeBox& b : boxes) {
                    if (b.id == m_link.node) continue;
                    if (mouse.x >= b.min.x && mouse.x <= b.max.x && mouse.y >= b.min.y && mouse.y <= b.max.y) overBox = &b;
                    for (const PinInfo& p : b.pins) {
                        if (p.output == m_link.fromOutput) continue;   // an output only meets inputs and the other way round
                        const float dd = (mouse.x - p.pos.x) * (mouse.x - p.pos.x) + (mouse.y - p.pos.y) * (mouse.y - p.pos.y);
                        std::string w;
                        const bool ok = m_link.fromOutput ? m_graph.CanConnect(m_link.node, m_link.pin, b.id, p.name, &w)
                            : m_graph.CanConnect(b.id, p.name, m_link.node, m_link.pin, &w);
                        if (ok) {
                            dl->AddCircle(p.pos, 9.0f * s, IM_COL32(120, 230, 140, 160), 0, 1.5f);          // fits: green ring
                        }
                        else {                                                                              // does not fit: greyed out with a red cross
                            const float r = 6.5f * s;
                            dl->AddCircleFilled(p.pos, r + 1.5f * s, IM_COL32(24, 25, 30, 215));
                            dl->AddLine(p.pos + ImVec2(-r * 0.6f, -r * 0.6f), p.pos + ImVec2(r * 0.6f, r * 0.6f), IM_COL32(235, 90, 85, 200), 1.6f * s);
                            dl->AddLine(p.pos + ImVec2(-r * 0.6f, r * 0.6f), p.pos + ImVec2(r * 0.6f, -r * 0.6f), IM_COL32(235, 90, 85, 200), 1.6f * s);
                        }
                        if (dd < bestD) { if (ok) { best = &p; bestBox = &b; bestD = dd; why.clear(); } else { why = w; } }
                    }
                }
                if (best) dl->AddCircle(best->pos, 10.0f * s, IM_COL32(120, 255, 150, 255), 0, 2.5f);

                // A line at the bottom of the canvas always says what letting go here would do.
                std::string verdict; bool verdictOk = false;
                if (best) { verdict = "Release to connect."; verdictOk = true; }
                else if (!why.empty()) verdict = why;
                else if (overBox) verdict = "Release on a pin. Green rings show where this wire fits.";
                else verdict = std::string("Drag to a pin with a green ring. This is a ") + PinTypeName(t) + (m_link.fromOutput ? " output." : " input.");
                {
                    const ImVec2 ts = ImGui::CalcTextSize(verdict.c_str());
                    const ImVec2 p0(origin.x + 12.0f, origin.y + size.y - ts.y - 22.0f);
                    dl->AddRectFilled(p0 - ImVec2(8, 5), p0 + ts + ImVec2(8, 5), IM_COL32(18, 19, 24, 235), 4.0f);
                    dl->AddRect(p0 - ImVec2(8, 5), p0 + ts + ImVec2(8, 5), verdictOk ? IM_COL32(120, 230, 140, 255) : IM_COL32(235, 90, 85, 255), 4.0f);
                    dl->AddText(p0, verdictOk ? IM_COL32(150, 245, 165, 255) : IM_COL32(255, 150, 145, 255), verdict.c_str());
                }

                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {   // released
                    std::string refused;
                    if (best) {
                        const bool made = m_link.fromOutput ? m_graph.Connect(m_link.node, m_link.pin, bestBox->id, best->name, &refused)
                            : m_graph.Connect(bestBox->id, best->name, m_link.node, m_link.pin, &refused);
                        if (made) GraphChanged();
                    }
                    else if (!why.empty()) {
                        refused = why;                                           // let go on a pin that does not fit
                    }
                    else if (overBox) {                                          // let go on the node itself: use the first pin that fits
                        const PinInfo* pick = nullptr;
                        for (const PinInfo& p : overBox->pins) {
                            if (p.output == m_link.fromOutput) continue;
                            const bool ok = m_link.fromOutput ? m_graph.CanConnect(m_link.node, m_link.pin, overBox->id, p.name)
                                : m_graph.CanConnect(overBox->id, p.name, m_link.node, m_link.pin);
                            if (ok) { pick = &p; break; }
                        }
                        if (pick) {
                            if (m_link.fromOutput) m_graph.Connect(m_link.node, m_link.pin, overBox->id, pick->name);
                            else                   m_graph.Connect(overBox->id, pick->name, m_link.node, m_link.pin);
                            GraphChanged();
                        }
                        else {
                            refused = std::string("'") + (overBox->desc ? overBox->desc->title : "That node") + "' has no " +
                                (m_link.fromOutput ? "input" : "output") + " that takes a " + PinTypeName(t) + " " +
                                (m_link.fromOutput ? "output." : "input.");
                        }
                    }
                    if (!refused.empty()) {
                        m_toast = refused;
                        m_toastUntil = ImGui::GetTime() + 4.0;
                        SAGE_LOG_WARN("[blueprint] could not connect: %s", refused.c_str());
                    }
                    if (m_graph.ToJson() != m_editSnapshot) PushUndo(m_editSnapshot);
                    m_link = {};
                }
            }
            else {
                m_link = {};
            }
        }

        if (!m_toast.empty()) {   // the reason the last wire was refused, for a few seconds
            if (ImGui::GetTime() > m_toastUntil) m_toast.clear();
            else {
                const ImVec2 ts = ImGui::CalcTextSize(m_toast.c_str());
                const ImVec2 p0(origin.x + 12.0f, origin.y + size.y - ts.y - 22.0f);
                dl->AddRectFilled(p0 - ImVec2(8, 5), p0 + ts + ImVec2(8, 5), IM_COL32(48, 20, 20, 245), 4.0f);
                dl->AddRect(p0 - ImVec2(8, 5), p0 + ts + ImVec2(8, 5), IM_COL32(235, 90, 85, 255), 4.0f);
                dl->AddText(p0, IM_COL32(255, 175, 170, 255), m_toast.c_str());
            }
        }

        // menus, in the editor's normal font
        if (openNodeMenu) { m_menuFilter[0] = '\0'; m_focusFilter = true; ImGui::OpenPopup("##nodemenu"); }
        DrawNodeMenu("##nodemenu", m_menuX, m_menuY);

        if (openContext) ImGui::OpenPopup("##nodectx");
        if (ImGui::BeginPopup("##nodectx")) {
            if (ImGui::MenuItem("Delete")) pendingDelete = m_menuNode;
            if (ImGui::MenuItem("Disconnect all")) {
                PushUndo(m_graph.ToJson());
                const int id = m_menuNode;
                m_graph.links.erase(std::remove_if(m_graph.links.begin(), m_graph.links.end(),
                    [id](const GraphLink& l) { return l.from == id || l.to == id; }), m_graph.links.end());
                GraphChanged();
            }
            ImGui::EndPopup();
        }

        if (openPick) { LoadSuggestions(); ImGui::OpenPopup("##picklist"); }
        if (ImGui::BeginPopup("##picklist")) {
            GraphNode* n = m_graph.Find(m_menuNode);
            const NodeDesc* d = n ? FindNodeDesc(n->type) : nullptr;
            std::string suggest;
            if (d) for (const PinDesc& pin : d->inputs) if (pin.name == m_menuPin) suggest = pin.suggest;
            auto choose = [&](const std::string& value) {
                if (ImGui::Selectable(value.c_str()) && n) {
                    PushUndo(m_graph.ToJson());
                    n->values[m_menuPin] = value;
                    GraphChanged();
                }
                };
            if (!m_actions.empty()) { ImGui::TextDisabled("Input actions"); for (const std::string& a : m_actions) choose(a); }
            if (suggest == "inputs") { ImGui::TextDisabled("Keys and mouse"); for (const std::string& k : m_keys) choose(k); }
            ImGui::EndPopup();
        }
        if (!tip.empty()) ImGui::SetTooltip("%s", tip.c_str());

        // keys: Delete removes the selection (Ctrl+Z is left to the scene's undo; use the Undo / Redo buttons here)
        if (editable && ImGui::IsWindowFocused() && !io.WantTextInput &&
            (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)))
            DeleteSelected();
        if (pendingDelete) { m_selected = { pendingDelete }; DeleteSelected(); }

        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::EndChild();

        // a node dragged from the list
        if (editable && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SAGE_NODE")) {
                const std::string type(static_cast<const char*>(payload->Data));
                AddNodeAt(type, (mouse.x - origin.x - m_panX) / s - kNodeW * 0.5f, (mouse.y - origin.y - m_panY) / s - kHeaderH * 0.5f);
            }
            ImGui::EndDragDropTarget();
        }
    }

    void VisualScriptPanel::DrawCode(float height) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(16, 16, 18, 255));
        ImGui::BeginChild("##gen", ImVec2(0.0f, height), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
        ImGui::PopStyleColor();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float lh = ImGui::GetTextLineHeight() + 3.0f;
        const ImVec2 p0 = ImGui::GetCursorScreenPos() + ImVec2(4.0f, 2.0f);

        std::set<int> lit;
        for (const int id : m_selected) {
            const auto it = m_code.nodeLines.find(id);
            if (it != m_code.nodeLines.end()) lit.insert(it->second.begin(), it->second.end());
        }
        float maxW = 0.0f;
        for (const std::string& l : m_codeLines) maxW = std::max(maxW, ImGui::CalcTextSize(l.c_str()).x);
        const float rectW = std::max(maxW + 16.0f, ImGui::GetWindowWidth());

        for (size_t i = 0; i < m_codeLines.size(); ++i) {
            const float y = p0.y + static_cast<float>(i) * lh;
            const bool on = lit.count(static_cast<int>(i)) != 0;
            if (on) dl->AddRectFilled(ImVec2(p0.x - 4.0f, y - 1.0f), ImVec2(p0.x - 4.0f + rectW, y + lh - 1.0f), IM_COL32(40, 80, 150, 170));
            DrawCodeLine(dl, ImVec2(p0.x, y), m_codeLines[i], on);
        }
        ImGui::Dummy(ImVec2(maxW + 16.0f, static_cast<float>(m_codeLines.size()) * lh + 4.0f));

        if (m_selectionChanged && !lit.empty()) {   // scroll the selected node's code into view
            const float y = static_cast<float>(*lit.begin()) * lh;
            if (y < ImGui::GetScrollY() || y + lh > ImGui::GetScrollY() + ImGui::GetWindowHeight())
                ImGui::SetScrollY(std::max(0.0f, y - ImGui::GetWindowHeight() * 0.3f));
        }
        ImGui::EndChild();
    }

    void VisualScriptPanel::DrawCaption() {
        ImGui::BeginChild("##caption", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 2.0f + 2.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
        const ImVec4 red(1.0f, 0.5f, 0.4f, 1.0f), yellow(1.0f, 0.82f, 0.4f, 1.0f);
        if (m_selected.size() == 1) {
            const int id = *m_selected.begin();
            const GraphNode* n = m_graph.Find(id);
            const NodeDesc* d = n ? FindNodeDesc(n->type) : nullptr;
            for (const Diagnostic& dg : m_code.diagnostics)
                if (dg.node == id)
                    ImGui::TextColored(dg.severity == Diagnostic::Severity::Error ? red : yellow, "%s", dg.message.c_str());
            ImGui::TextUnformatted(d ? d->doc.c_str() : "Unknown node type.");
        }
        else {
            const Diagnostic* first = nullptr;
            for (const Diagnostic& dg : m_code.diagnostics)
                if (dg.node == 0 || dg.severity == Diagnostic::Severity::Error) { first = &dg; break; }
            if (first) ImGui::TextColored(red, "%s", first->message.c_str());
            const bool mac = ImGui::GetIO().ConfigMacOSXBehaviors;
            ImGui::TextDisabled("%s + wheel or pinch: zoom.  Drag the background: move.  Right-click: add a node.  Delete: remove.",
                mac ? "Cmd" : "Ctrl");
        }
        ImGui::EndChild();
    }

    void VisualScriptPanel::DrawPopups() {
        if (m_openNew) {
            m_newName[0] = '\0';
            m_newError.clear();
            ImGui::OpenPopup("New script");
            m_openNew = false;
        }
        if (ImGui::BeginPopupModal("New script", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Name (this is also the C# class name):");
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            const bool enter = ImGui::InputText("##name", m_newName, sizeof(m_newName), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::RadioButton("Empty (just an Update event)", &m_newKind, 0);
            ImGui::RadioButton("Jump example (Space makes the object jump)", &m_newKind, 1);
            if (!m_newError.empty()) ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "%s", m_newError.c_str());
            if (ImGui::Button("Create") || enter) {
                if (Create(m_newName, m_newKind == 1, m_newError)) ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

} // namespace Sage