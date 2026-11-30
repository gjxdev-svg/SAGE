// Put this file in Editor/UI/VisualScriptPanel.cpp
#include "UI/VisualScriptPanel.h"

#include "Core/Log.h"
#include "UI/EditorProject.h"   // PathToUtf8

#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include "imgui.h"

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

constexpr float kNodeW = 184.0f, kHeaderH = 26.0f, kRowH = 24.0f, kPadX = 10.0f;

struct PinInfo { std::string name; bool output; bool flow; PinType type; ImVec2 pos; float localY; };
struct NodeBox { int id = 0; const NodeDesc* desc = nullptr; ImVec2 min, max; std::vector<PinInfo> pins; };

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

// Cubic curve between two pins, solid or dashed.
void DrawWire(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness, bool dashed) {
    const float dx = std::max(50.0f, std::fabs(b.x - a.x) * 0.5f);
    const ImVec2 p2(a.x + dx, a.y), p3(b.x - dx, b.y);
    if (!dashed) { dl->AddBezierCubic(a, p2, p3, b, col, thickness); return; }
    constexpr int N = 40;
    ImVec2 prev = a;
    for (int i = 1; i <= N; ++i) {
        const float t = static_cast<float>(i) / N, u = 1.0f - t;
        const ImVec2 p(u*u*u*a.x + 3*u*u*t*p2.x + 3*u*t*t*p3.x + t*t*t*b.x,
                       u*u*u*a.y + 3*u*u*t*p2.y + 3*u*t*t*p3.y + t*t*t*b.y);
        if ((i % 2) == 1) dl->AddLine(prev, p, col, thickness);   // every other segment: a dashed look
        prev = p;
    }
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
    LoadSuggestions();
    Rescan();
}

VisualScriptPanel::~VisualScriptPanel() {
    if (m_dirty && m_loadError.empty() && !m_path.empty()) Save();
}

fs::path VisualScriptPanel::GeneratedPath(const fs::path& blueprint) {
    return blueprint.parent_path() / (blueprint.stem().string() + ".g.cs");
}

void VisualScriptPanel::LoadSuggestions() {
    m_keys = { "Space", "Enter", "Esc", "Tab", "Shift", "Ctrl", "Alt", "Left", "Right", "Up", "Down" };
    for (char c = 'A'; c <= 'Z'; ++c) m_keys.push_back(std::string(1, c));
    m_keys.insert(m_keys.end(), { "LeftClick", "RightClick", "MiddleClick" });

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

void VisualScriptPanel::Rescan() {
    m_entries.clear();
    std::error_code ec;
    const fs::path dir = BlueprintsDir();
    if (fs::exists(dir, ec)) {
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec) || it->path().extension() != ".blueprint") continue;
            m_entries.push_back({ fs::relative(it->path(), dir, ec).replace_extension("").generic_string(), it->path() });
        }
    }
    std::sort(m_entries.begin(), m_entries.end(), [](const Entry& a, const Entry& b) { return Lower(a.label) < Lower(b.label); });
}

void VisualScriptPanel::Open(const fs::path& path) {
    if (m_dirty && m_loadError.empty() && !m_path.empty()) Save();

    m_path = path;
    m_dirty = false;
    m_loadError.clear();
    m_loadWarnings.clear();
    m_undo.clear();
    m_redo.clear();
    m_selected.clear();
    m_order.clear();
    m_link = {};

    const json doc = json::parse(ReadFile(path), nullptr, false);
    ScriptGraph g;
    std::string error;
    if (doc.is_discarded()) m_loadError = "The file is not valid JSON.";
    else if (!ScriptGraph::FromJson(doc, g, &error, &m_loadWarnings)) m_loadError = error;

    if (m_loadError.empty()) m_graph = std::move(g);
    else m_graph = ScriptGraph::MakeEmpty(path.stem().string());   // shown read-only; never saved over the broken file
    m_graph.name = path.stem().string();                           // the file name is the class name

    float minX = 1e9f, minY = 1e9f;
    for (const GraphNode& n : m_graph.nodes) { minX = std::min(minX, n.x); minY = std::min(minY, n.y); }
    m_panX = m_graph.nodes.empty() ? 24.0f : 24.0f - minX;
    m_panY = m_graph.nodes.empty() ? 24.0f : 24.0f - minY;

    m_code = m_graph.GenerateCSharp();
    m_codeLines.clear();
    std::istringstream in(m_code.text);
    for (std::string l; std::getline(in, l);) m_codeLines.push_back(l);
    m_status.clear();
}

bool VisualScriptPanel::Save() {
    if (m_path.empty() || !m_loadError.empty()) return false;
    m_code = m_graph.GenerateCSharp();
    if (!WriteIfChanged(m_path, m_graph.ToJson().dump(2) + "\n")) {
        m_status = "Could not write " + PathToUtf8(m_path);
        m_statusError = true;
        return false;
    }
    m_dirty = false;
    m_statusError = false;
    if (m_code.HasErrors()) {
        m_status = "Saved, but the C# was not updated: fix the errors first.";
        m_statusError = true;
        return true;
    }
    const fs::path gen = GeneratedPath(m_path);
    const bool existed = fs::exists(gen);
    const bool changed = !existed || ReadFile(gen) != m_code.text;
    if (!WriteIfChanged(gen, m_code.text)) {
        m_status = "Could not write " + PathToUtf8(gen);
        m_statusError = true;
        return false;
    }
    m_status = changed ? "Saved. Press Build to compile it." : "Saved.";
    if (changed && onGenerated) onGenerated(gen);
    return true;
}

bool VisualScriptPanel::Create(const std::string& name, bool example, std::string& error) {
    if (name.empty() || ScriptGraph::ClassNameFor(name) != name) {
        error = "Use letters, digits and _ only (not starting with a digit, not a C# keyword).";
        return false;
    }
    const fs::path path = BlueprintsDir() / (name + ".blueprint");
    std::error_code ec;
    if (fs::exists(path, ec) || fs::exists(m_dir / (name + ".cs"), ec)) { error = "A script with that name already exists."; return false; }
    for (const Entry& e : m_entries)
        if (Lower(fs::path(e.label).stem().string()) == Lower(name)) { error = "A blueprint with that name already exists."; return false; }

    const ScriptGraph g = example ? ScriptGraph::MakeJumpExample(name) : ScriptGraph::MakeEmpty(name);
    if (!WriteIfChanged(path, g.ToJson().dump(2) + "\n")) { error = "Could not write " + PathToUtf8(path); return false; }
    const GeneratedCode code = g.GenerateCSharp();
    const fs::path gen = GeneratedPath(path);
    WriteIfChanged(gen, code.text);
    if (onGenerated) onGenerated(gen);
    Rescan();
    Open(path);
    return true;
}

// ============================================================================================================
//  Graph editing
// ============================================================================================================
void VisualScriptPanel::GraphChanged() {
    m_dirty = true;
    m_code = m_graph.GenerateCSharp();
    m_codeLines.clear();
    std::istringstream in(m_code.text);
    for (std::string l; std::getline(in, l);) m_codeLines.push_back(l);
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
//  Drawing
// ============================================================================================================
void VisualScriptPanel::Draw() {
    if (!ImGui::GetCurrentContext()) return;

    const double now = ImGui::GetTime();
    if (now - m_lastScan > 2.0) { m_lastScan = now; Rescan(); }
    if (!m_autoOpened) {
        m_autoOpened = true;
        if (!m_entries.empty()) Open(m_entries.front().path);
    }

    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) Save();

    DrawHeader();

    if (m_path.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("No blueprint is open.");
        ImGui::TextWrapped("Press New to make one. A blueprint is a graph of nodes; it turns into a normal C# script "
                           "(Blueprints/<Name>.g.cs) that you attach to an object like any other script.");
        if (ImGui::Button("New blueprint...")) m_openNew = true;
        DrawPopups();
        return;
    }

    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float captionH = ImGui::GetTextLineHeightWithSpacing() * 2.0f + 6.0f;
    const float body = std::max(160.0f, ImGui::GetContentRegionAvail().y - captionH - 6.0f - spacing * 3.0f);
    const float graphH = std::clamp(body * m_split, 90.0f, std::max(90.0f, body - 60.0f));

    DrawCanvas(graphH);

    // splitter between the graph and the code
    ImGui::InvisibleButton("##split", ImVec2(-1.0f, 6.0f));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsItemActive()) m_split = std::clamp(m_split + io.MouseDelta.y / body, 0.15f, 0.85f);
    {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, (a.y + b.y) * 0.5f), ImVec2(b.x, (a.y + b.y) * 0.5f), IM_COL32(90, 90, 98, 255), 2.0f);
    }

    DrawCode(std::max(40.0f, body - graphH));
    DrawCaption();
    DrawPopups();
    m_selectionChanged = false;
}

void VisualScriptPanel::DrawHeader() {
    ImGui::AlignTextToFramePadding();
    std::string preview = "Select a blueprint";
    for (const Entry& e : m_entries) if (e.path == m_path) preview = e.label;
    if (m_dirty) preview += " *";
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    if (ImGui::BeginCombo("##bp", preview.c_str())) {
        for (const Entry& e : m_entries)
            if (ImGui::Selectable(e.label.c_str(), e.path == m_path)) Open(e.path);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("New...")) m_openNew = true;

    const bool open = !m_path.empty();
    const bool editable = open && m_loadError.empty();
    ImGui::SameLine();
    ImGui::BeginDisabled(!editable);
    if (ImGui::Button("Save")) Save();
    ImGui::SameLine();
    ImGui::BeginDisabled(m_undo.empty());
    if (ImGui::Button("Undo")) Undo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(m_redo.empty());
    if (ImGui::Button("Redo")) Redo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool building = isBuilding && isBuilding();
    ImGui::BeginDisabled(!onBuild || building);
    if (ImGui::Button(building ? "Building..." : "Build")) { if (m_dirty) Save(); onBuild(); }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Saves, then compiles all C# scripts. Run the game and it uses the new version.");
    ImGui::SameLine();
    ImGui::BeginDisabled(!onOpenCode);
    if (ImGui::Button("Open C#")) { if (m_dirty) Save(); onOpenCode(GeneratedPath(m_path)); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!onAttach || m_code.HasErrors());
    if (ImGui::Button("Attach to selected")) {
        if (m_dirty) Save();
        const bool ok = onAttach(ScriptGraph::ClassNameFor(m_graph.name));
        m_status = ok ? "Attached " + ScriptGraph::ClassNameFor(m_graph.name) + " to the selected object (Build first if you have not yet)."
                      : "Select an object in the Hierarchy first.";
        m_statusError = !ok;
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();   // editable

    if (!m_status.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(m_statusError ? ImVec4(1.0f, 0.5f, 0.4f, 1.0f) : ImVec4(0.6f, 0.9f, 0.6f, 1.0f), "%s", m_status.c_str());
    }

    // category chips: click one to add a node of that kind
    if (editable) {
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        bool first = true;
        for (const std::string& cat : NodeCategories()) {
            const float w = ImGui::CalcTextSize(cat.c_str()).x + 18.0f;
            if (!first) {
                if (ImGui::GetItemRectMax().x + 4.0f + w <= right) ImGui::SameLine(0.0f, 4.0f);
            }
            first = false;
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::ColorConvertU32ToFloat4(CategoryColor(cat)));
            if (ImGui::Button((cat + "##chip").c_str(), ImVec2(w, 0.0f))) {
                m_paletteCategory = cat;
                ImGui::OpenPopup("##palette");
            }
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }
        const float cx = m_viewW * 0.5f - m_panX - kNodeW * 0.5f + static_cast<float>(m_addOffset % 6) * 24.0f;
        const float cy = m_viewH * 0.3f - m_panY + static_cast<float>(m_addOffset % 6) * 24.0f;
        DrawNodeMenu("##palette", m_paletteCategory, cx, cy);
    } else if (!m_loadError.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "Cannot open this blueprint: %s (it is shown empty and will not be saved over)", m_loadError.c_str());
    }
}

void VisualScriptPanel::DrawNodeMenu(const char* popupId, const std::string& onlyCategory, float x, float y) {
    if (!ImGui::BeginPopup(popupId)) return;

    auto item = [&](const NodeDesc& d, bool showCategory) {
        std::string label = d.title;
        if (showCategory) label += "   (" + d.category + ")";
        if (ImGui::Selectable(label.c_str())) {
            AddNodeAt(d.type, x, y);
            ++m_addOffset;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", d.doc.c_str());
    };

    if (!onlyCategory.empty()) {
        for (const NodeDesc& d : AllNodeDescs()) if (d.category == onlyCategory) item(d, false);
    } else {
        if (m_focusFilter) { ImGui::SetKeyboardFocusHere(); m_focusFilter = false; }
        ImGui::SetNextItemWidth(220.0f);
        ImGui::InputTextWithHint("##filter", "Search nodes...", m_menuFilter, sizeof(m_menuFilter));
        const std::string needle = Lower(m_menuFilter);
        ImGui::Separator();
        if (needle.empty()) {
            for (const std::string& cat : NodeCategories()) {
                if (!ImGui::BeginMenu(cat.c_str())) continue;
                for (const NodeDesc& d : AllNodeDescs()) if (d.category == cat) item(d, false);
                ImGui::EndMenu();
            }
        } else {
            for (const NodeDesc& d : AllNodeDescs())
                if (Lower(d.title).find(needle) != std::string::npos || Lower(d.category).find(needle) != std::string::npos) item(d, true);
        }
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

    // background + dotted grid
    dl->AddRectFilled(origin, origin + size, IM_COL32(20, 20, 22, 255));
    constexpr float kGrid = 24.0f;
    for (float gx = std::fmod(m_panX, kGrid); gx < size.x; gx += kGrid)
        for (float gy = std::fmod(m_panY, kGrid); gy < size.y; gy += kGrid)
            dl->AddRectFilled(origin + ImVec2(gx, gy), origin + ImVec2(gx + 1.5f, gy + 1.5f), IM_COL32(70, 70, 78, 255));

    // empty canvas: pan, deselect, add-node menu
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##bg", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyShift) { m_selected.clear(); m_selectionChanged = true; }
    if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f))) {
        m_panX += io.MouseDelta.x;
        m_panY += io.MouseDelta.y;
    }
    if (editable && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        m_menuX = io.MousePos.x - origin.x - m_panX;
        m_menuY = io.MousePos.y - origin.y - m_panY;
        m_menuFilter[0] = '\0';
        m_focusFilter = true;
        ImGui::OpenPopup("##nodemenu");
    }
    if (ImGui::IsWindowHovered() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {   // trackpad / wheel: scroll the graph
        m_panX += io.MouseWheelH * 36.0f;
        m_panY += io.MouseWheel * 36.0f;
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

    // layout
    std::vector<NodeBox> boxes;
    for (const GraphNode& n : m_graph.nodes) {
        NodeBox b;
        b.id = n.id;
        b.desc = FindNodeDesc(n.type);
        b.min = origin + ImVec2(m_panX + n.x, m_panY + n.y);
        float y = kHeaderH;
        auto addPin = [&](const std::string& name, bool output, bool flow, PinType type, float lx, float ly) {
            b.pins.push_back({ name, output, flow, type, b.min + ImVec2(lx, ly), ly });
        };
        if (b.desc) {
            const NodeDesc& d = *b.desc;
            if (d.kind == NodeKind::Value) {
                addPin(d.outputs[0].name, true, false, d.outputs[0].type, kNodeW, y + kRowH * 0.5f);
                y += kRowH;
            } else if (d.flowIn || !d.flowOuts.empty()) {
                if (d.flowIn) addPin(kFlowInPin, false, true, PinType::Flow, 0.0f, y + kRowH * 0.5f);
                for (size_t i = 0; i < d.flowOuts.size(); ++i)
                    addPin(d.flowOuts[i], true, true, PinType::Flow, kNodeW, y + static_cast<float>(i) * kRowH + kRowH * 0.5f);
                y += static_cast<float>(std::max<size_t>(1, d.flowOuts.size())) * kRowH;
            }
            for (const PinDesc& p : d.inputs) { addPin(p.name, false, false, p.type, 0.0f, y + kRowH * 0.5f); y += kRowH; }
        } else {
            y += kRowH;
        }
        b.max = b.min + ImVec2(kNodeW, y + 6.0f);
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
        DrawWire(dl, a, b, flow ? IM_COL32(240, 240, 240, hot ? 255 : 200) : PinColor(type), hot ? 3.0f : 2.0f, !flow);
    }

    const ImVec2 mouse = io.MousePos;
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
                if (GraphNode* sn = m_graph.Find(sid)) { sn->x += io.MouseDelta.x; sn->y += io.MouseDelta.y; }
            m_dragMoved = true;
            GraphChanged();
        }
        if (ImGui::IsItemDeactivated()) {
            if (m_dragMoved) PushUndo(m_editSnapshot);
            else if (!io.KeyShift && m_selected.size() > 1 && ImGui::IsItemHovered()) { m_selected = { id }; m_selectionChanged = true; }
            m_dragMoved = false;
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !selected) { m_selected = { id }; m_selectionChanged = true; }
        if (editable && ImGui::BeginPopupContextItem("##nodectx")) {
            if (ImGui::MenuItem("Delete")) pendingDelete = id;
            if (ImGui::MenuItem("Disconnect all")) {
                PushUndo(m_graph.ToJson());
                m_graph.links.erase(std::remove_if(m_graph.links.begin(), m_graph.links.end(),
                    [id](const GraphLink& l) { return l.from == id || l.to == id; }), m_graph.links.end());
                GraphChanged();
            }
            ImGui::EndPopup();
        }

        // visuals
        const auto dit = diag.find(id);
        ImU32 border = IM_COL32(72, 74, 84, 255);
        float thick = 1.0f;
        if (dit != diag.end()) border = dit->second == Diagnostic::Severity::Error ? IM_COL32(230, 80, 70, 255) : IM_COL32(230, 180, 60, 255);
        if (selected) { border = IM_COL32(110, 165, 255, 255); thick = 2.0f; }
        dl->AddRectFilled(box.min + ImVec2(3, 4), box.max + ImVec2(3, 4), IM_COL32(0, 0, 0, 70), 6.0f);
        dl->AddRectFilled(box.min, box.max, IM_COL32(32, 33, 38, 255), 6.0f);
        dl->AddRectFilled(box.min, ImVec2(box.max.x, box.min.y + kHeaderH),
                          d ? CategoryColor(d->category) : IM_COL32(150, 40, 40, 255), 6.0f, ImDrawFlags_RoundCornersTop);
        dl->AddRect(box.min, box.max, border, 6.0f, 0, thick);
        const float lineH = ImGui::GetTextLineHeight();
        dl->AddText(box.min + ImVec2(kPadX, (kHeaderH - lineH) * 0.5f), IM_COL32(245, 245, 245, 255), d ? d->title.c_str() : gn->type.c_str());
        if (dit != diag.end()) dl->AddText(box.min + ImVec2(kNodeW - 16.0f, (kHeaderH - lineH) * 0.5f), IM_COL32(255, 215, 90, 255), "!");

        const ImU32 cLabel = IM_COL32(190, 190, 196, 255), cDim = IM_COL32(130, 130, 138, 255);
        if (!d) {
            dl->AddText(box.min + ImVec2(kPadX, kHeaderH + 4.0f), cDim, "Unknown node type");
        } else {
            if (d->kind == NodeKind::Event)
                dl->AddText(box.min + ImVec2(kPadX, kHeaderH + (kRowH - lineH) * 0.5f), cDim, d->subtitle.c_str());
            if (d->kind == NodeKind::Value) {
                const char* tn = PinTypeName(d->outputs[0].type);
                dl->AddText(box.min + ImVec2(kNodeW - 16.0f - ImGui::CalcTextSize(tn).x, kHeaderH + (kRowH - lineH) * 0.5f), cDim, tn);
            }
            if (d->flowOuts.size() > 1)
                for (size_t i = 0; i < d->flowOuts.size(); ++i) {
                    const char* t = d->flowOuts[i].c_str();
                    dl->AddText(box.min + ImVec2(kNodeW - 16.0f - ImGui::CalcTextSize(t).x, kHeaderH + static_cast<float>(i) * kRowH + (kRowH - lineH) * 0.5f), cLabel, t);
                }
        }

        // input rows: label + inline editor (or just the label when a wire is plugged in)
        if (d) {
            for (const PinDesc& pin : d->inputs) {
                float rowY = 0.0f;
                for (const PinInfo& pi : box.pins) if (!pi.output && !pi.flow && pi.name == pin.name) rowY = pi.localY;
                const ImVec2 rowTop = box.min + ImVec2(0.0f, rowY - kRowH * 0.5f);
                dl->AddText(rowTop + ImVec2(14.0f, (kRowH - lineH) * 0.5f), cLabel, pin.name.c_str());
                if (m_graph.LinkIntoInput(id, pin.name) || !editable) continue;

                const float wx = kNodeW * 0.38f, ww = kNodeW - wx - 8.0f;
                ImGui::PushID(pin.name.c_str());
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 1.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
                const float fh = ImGui::GetFrameHeight();
                ImGui::SetCursorScreenPos(rowTop + ImVec2(wx, (kRowH - fh) * 0.5f));
                const json v = m_graph.GetValue(*gn, pin);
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
                        ImGui::SetNextItemWidth(pick ? ww - fh - 2.0f : ww);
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
                    ImGui::SameLine(0.0f, 2.0f);
                    if (ImGui::ArrowButton("##pick", ImGuiDir_Down)) ImGui::OpenPopup("##picklist");
                    if (ImGui::BeginPopup("##picklist")) {
                        auto choose = [&](const std::string& s) {
                            if (ImGui::Selectable(s.c_str())) {
                                PushUndo(m_graph.ToJson());
                                gn->values[pin.name] = s;
                                GraphChanged();
                            }
                        };
                        if (!m_actions.empty()) { ImGui::TextDisabled("Actions"); for (const std::string& a : m_actions) choose(a); }
                        if (pin.suggest == "inputs") { ImGui::TextDisabled("Keys and mouse"); for (const std::string& k : m_keys) choose(k); }
                        ImGui::EndPopup();
                    }
                }
                ImGui::PopStyleVar(2);
                ImGui::PopID();
            }
        }

        // pins
        for (const PinInfo& pin : box.pins) {
            const bool linked = m_graph.HasLinkTouching(id, pin.name) &&
                (pin.flow ? true : (pin.output ? true : m_graph.LinkIntoInput(id, pin.name) != nullptr));
            const bool near = (mouse.x - pin.pos.x) * (mouse.x - pin.pos.x) + (mouse.y - pin.pos.y) * (mouse.y - pin.pos.y) < 100.0f;
            const ImU32 col = PinColor(pin.type);
            if (pin.flow) {
                const ImVec2 a(pin.pos.x - 5, pin.pos.y - 6), b(pin.pos.x - 5, pin.pos.y + 6), c(pin.pos.x + 6, pin.pos.y);
                if (linked || near) dl->AddTriangleFilled(a, b, c, col); else dl->AddTriangle(a, b, c, col, 1.5f);
            } else {
                dl->AddCircleFilled(pin.pos, 6.0f, IM_COL32(32, 33, 38, 255));
                if (linked || near) dl->AddCircleFilled(pin.pos, near ? 6.0f : 5.0f, col);
                else dl->AddCircle(pin.pos, 5.0f, col, 0, 1.8f);
            }
            if (!editable) continue;

            ImGui::SetCursorScreenPos(pin.pos - ImVec2(8, 8));
            const std::string pid = std::string("##pin_") + (pin.output ? "o_" : "i_") + pin.name;
            ImGui::InvisibleButton(pid.c_str(), ImVec2(16, 16));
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
            if (ImGui::IsItemHovered() && !m_link.active) ImGui::SetTooltip("%s%s", PinTypeName(pin.type), pin.output ? " (output): drag to connect" : " (input): drag to connect");
        }
        ImGui::PopID();
    }

    // a wire being dragged
    if (m_link.active) {
        ImVec2 src;
        if (pinPos(m_link.node, m_link.pin, m_link.fromOutput, src)) {
            const NodeBox* sb = findBox(m_link.node);
            PinType t = PinType::Flow;
            if (sb) for (const PinInfo& p : sb->pins) if (p.name == m_link.pin && p.output == m_link.fromOutput) t = p.type;
            const ImU32 col = PinColor(t);
            if (m_link.fromOutput) DrawWire(dl, src, mouse, col, 2.5f, t != PinType::Flow);
            else                   DrawWire(dl, mouse, src, col, 2.5f, t != PinType::Flow);

            // find the pin the wire would connect to
            const PinInfo* best = nullptr; const NodeBox* bestBox = nullptr; float bestD = 18.0f * 18.0f;
            std::string why;
            for (const NodeBox& b : boxes) {
                if (b.id == m_link.node) continue;
                for (const PinInfo& p : b.pins) {
                    if (p.output == m_link.fromOutput) continue;
                    const float dd = (mouse.x - p.pos.x) * (mouse.x - p.pos.x) + (mouse.y - p.pos.y) * (mouse.y - p.pos.y);
                    std::string w;
                    const bool ok = m_link.fromOutput ? m_graph.CanConnect(m_link.node, m_link.pin, b.id, p.name, &w)
                                                      : m_graph.CanConnect(b.id, p.name, m_link.node, m_link.pin, &w);
                    if (ok) dl->AddCircle(p.pos, 9.0f, IM_COL32(120, 230, 140, 110), 0, 1.5f);
                    if (dd < bestD) { if (ok) { best = &p; bestBox = &b; bestD = dd; } else why = w; }
                }
            }
            if (best) dl->AddCircle(best->pos, 10.0f, IM_COL32(120, 255, 150, 255), 0, 2.5f);
            else if (!why.empty()) ImGui::SetTooltip("%s", why.c_str());

            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {   // released
                if (best) {
                    if (m_link.fromOutput) m_graph.Connect(m_link.node, m_link.pin, bestBox->id, best->name);
                    else                   m_graph.Connect(bestBox->id, best->name, m_link.node, m_link.pin);
                    GraphChanged();
                }
                if (m_graph.ToJson() != m_editSnapshot) PushUndo(m_editSnapshot);
                m_link = {};
            }
        } else {
            m_link = {};
        }
    }

    if (m_graph.nodes.empty())
        dl->AddText(origin + ImVec2(20, 20), IM_COL32(130, 130, 138, 255), "Empty graph. Right-click to add a node, or use the category buttons above.");

    DrawNodeMenu("##nodemenu", "", m_menuX, m_menuY);

    // keys: Delete removes the selection (Ctrl+Z is left to the scene's undo; use the Undo / Redo buttons here)
    if (editable && ImGui::IsWindowFocused() && !io.WantTextInput &&
        (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)))
        DeleteSelected();
    if (pendingDelete) { m_selected = { pendingDelete }; DeleteSelected(); }

    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(0, 0));
    ImGui::EndChild();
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
    ImGui::BeginChild("##caption", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 2.0f + 6.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    if (m_selected.size() == 1) {
        const int id = *m_selected.begin();
        const GraphNode* n = m_graph.Find(id);
        const NodeDesc* d = n ? FindNodeDesc(n->type) : nullptr;
        ImGui::TextUnformatted(d ? d->doc.c_str() : "Unknown node type.");
        for (const Diagnostic& dg : m_code.diagnostics)
            if (dg.node == id)
                ImGui::TextColored(dg.severity == Diagnostic::Severity::Error ? ImVec4(1.0f, 0.5f, 0.4f, 1.0f) : ImVec4(1.0f, 0.82f, 0.4f, 1.0f), "%s", dg.message.c_str());
    } else {
        ImGui::TextDisabled("%zu nodes  -  %zu lines of C#  -  class %s", m_graph.nodes.size(), m_codeLines.size(), ScriptGraph::ClassNameFor(m_graph.name).c_str());
        for (const Diagnostic& dg : m_code.diagnostics) {
            if (dg.node != 0 && dg.severity != Diagnostic::Severity::Error) continue;
            ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "%s", dg.message.c_str());
            break;
        }
    }
    ImGui::EndChild();
}

void VisualScriptPanel::DrawPopups() {
    if (m_openNew) {
        m_newName[0] = '\0';
        m_newError.clear();
        ImGui::OpenPopup("New blueprint");
        m_openNew = false;
    }
    if (ImGui::BeginPopupModal("New blueprint", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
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
