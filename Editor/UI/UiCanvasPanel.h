#pragma once

// Window > UI Editor. Edits the canvas files in Assets/UI (*.ui): a widget tree, a preview that follows the game's layout
// rules, and the properties of the selected widget. Scripts load the same files with Canvas.Load("Name").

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
            if (m_files.empty() || ImGui::IsWindowAppearing()) RefreshFiles();
            if (m_name.empty() && !m_files.empty() && !m_openedOnce) { m_openedOnce = true; Open(m_files.front()); }
            DrawToolbar();
            ImGui::Separator();
            if (m_name.empty()) {
                ImGui::TextDisabled("Pick a canvas above, or press New. Canvas files live in Assets/UI.");
                DrawNewPopup();
                return;
            }
            const float font = ImGui::GetFontSize();
            ImGui::BeginChild("##uitree", ImVec2(font * 17.0f, 0), ImGuiChildFlags_Borders);
            DrawTree();
            ImGui::EndChild();
            ImGui::SameLine();
            const float inspectorWidth = font * 24.0f;
            ImGui::BeginChild("##uipreview", ImVec2(-inspectorWidth - ImGui::GetStyle().ItemSpacing.x, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
            DrawPreview();
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("##uiinspector", ImVec2(0, 0), ImGuiChildFlags_Borders);
            DrawInspector();
            ImGui::EndChild();
            DrawNewPopup();

            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) Save();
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
        bool m_dragging = false;
        bool m_openedOnce = false;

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

        void Open(const std::string& name) {
            std::ifstream in(FileOf(name));
            if (!in) { m_status = "Could not open " + name + ".ui"; return; }
            try { m_doc = json::parse(in); }
            catch (const std::exception& e) { m_status = std::string("Not a valid canvas file: ") + e.what(); return; }
            if (!m_doc.contains("widgets")) m_doc["widgets"] = json::array();
            m_name = name; m_sel.clear(); m_dirty = false; m_status.clear();
        }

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

        void Touch() { m_dirty = true; m_status.clear(); }

        // ---- toolbar ----
        void DrawToolbar() {
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0f);
            if (ImGui::BeginCombo("##uifile", m_name.empty() ? "(no canvas)" : (m_name + (m_dirty ? " *" : "")).c_str())) {
                for (const std::string& f : m_files)
                    if (ImGui::Selectable(f.c_str(), f == m_name)) Open(f);
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("New")) { m_newName[0] = 0; m_openNew = true; }
            ImGui::SameLine();
            ImGui::BeginDisabled(m_name.empty());
            if (ImGui::Button("Save")) Save();
            ImGui::SameLine();
            if (ImGui::Button("Revert")) Open(m_name);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
            static const char* kRes[kResCount] = { "1280 x 720", "1920 x 1080", "1024 x 768", "844 x 390 (phone, landscape)", "390 x 844 (phone, portrait)" };
            if (ImGui::BeginCombo("##uires", kRes[m_resolution])) {
                for (int i = 0; i < kResCount; ++i) if (ImGui::Selectable(kRes[i], i == m_resolution)) m_resolution = i;
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
            const char* zoomText = m_zoom <= 0.0f ? "Fit" : nullptr;
            char buf[16]; if (!zoomText) { std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(m_zoom * 100.0f)); zoomText = buf; }
            if (ImGui::BeginCombo("##uizoom", zoomText)) {
                if (ImGui::Selectable("Fit", m_zoom <= 0.0f)) m_zoom = 0.0f;
                for (float z : { 0.5f, 0.75f, 1.0f, 1.5f, 2.0f }) {
                    char l[16]; std::snprintf(l, sizeof(l), "%d%%", static_cast<int>(z * 100.0f));
                    if (ImGui::Selectable(l, m_zoom == z)) m_zoom = z;
                }
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            if (!m_status.empty()) { ImGui::SameLine(); ImGui::TextDisabled("%s", m_status.c_str()); }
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
        void DrawTree() {
            const bool canvasSel = m_sel.empty();
            ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Leaf;
            if (canvasSel) f |= ImGuiTreeNodeFlags_Selected;
            ImGui::TreeNodeEx("Canvas", f | ImGuiTreeNodeFlags_Leaf);
            if (ImGui::IsItemClicked()) m_sel.clear();
            ImGui::TreePop();
            ImGui::Indent(ImGui::GetFontSize() * 0.4f);
            std::vector<int> path;
            json& list = m_doc["widgets"];
            DrawList(list, path);
            ImGui::Unindent(ImGui::GetFontSize() * 0.4f);
            if (ImGui::BeginPopupContextWindow("##treebg", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
                AddMenu(nullptr);
                ImGui::EndPopup();
            }
            ImGui::Spacing();
            if (ImGui::Button("Add widget", ImVec2(-FLT_MIN, 0))) { m_pendingParent = m_sel; ImGui::OpenPopup("##addroot"); }
            if (ImGui::BeginPopup("##addroot")) { AddMenu(m_sel.empty() ? nullptr : UiEdit::Resolve(m_doc, m_sel)); ImGui::EndPopup(); }
        }

        // Adds as a child of `parent` (null = the canvas).
        void AddMenu(json* parent) {
            ImGui::TextDisabled(parent ? "Add inside the selected widget" : "Add to the canvas");
            for (const std::string& t : UiEdit::WidgetTypes())
                if (ImGui::MenuItem(t.c_str())) {
                    json* list = parent ? &(*parent)["children"] : &m_doc["widgets"];
                    if (!list->is_array()) *list = json::array();
                    list->push_back(UiEdit::NewWidget(t));
                    m_sel = parent ? m_pendingParent : std::vector<int>();
                    m_sel.push_back(static_cast<int>(list->size()) - 1);
                    Touch();
                }
        }
        std::vector<int> m_pendingParent;

        void DrawList(json& list, std::vector<int>& path) {
            if (!list.is_array()) return;
            for (int i = 0; i < static_cast<int>(list.size()); ++i) {
                json& w = list[static_cast<size_t>(i)];
                path.push_back(i);
                const std::string type = w.value("type", std::string("Panel"));
                const std::string name = UiEdit::Str(w, type, "Name");
                const bool hasKids = w.contains("children") && !w["children"].empty();
                ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
                if (!hasKids) f |= ImGuiTreeNodeFlags_Leaf;
                if (path == m_sel) f |= ImGuiTreeNodeFlags_Selected;
                const std::string label = name.empty() ? type : type + "  " + name;
                const bool open = ImGui::TreeNodeEx(("##n" + PathId(path)).c_str(), f, "%s", label.c_str());
                if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) m_sel = path;
                if (ImGui::BeginPopupContextItem()) {
                    m_sel = path;
                    m_pendingParent = path;
                    if (ImGui::BeginMenu("Add inside")) { AddMenu(&w); ImGui::EndMenu(); }
                    if (ImGui::MenuItem("Duplicate")) { Duplicate(path); }
                    if (ImGui::MenuItem("Move up", nullptr, false, i > 0)) { Move(path, -1); }
                    if (ImGui::MenuItem("Move down", nullptr, false, i + 1 < static_cast<int>(list.size()))) { Move(path, +1); }
                    if (type == "TabView" && ImGui::MenuItem("Add tab")) { AddTab(w); }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Delete")) { Delete(path); ImGui::EndPopup(); if (open) ImGui::TreePop(); path.pop_back(); return; }
                    ImGui::EndPopup();
                }
                if (open) {
                    if (hasKids) DrawList(w["children"], path);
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

        void DrawPreview() {
            const V2f res = Res(m_resolution);
            float canvasH = res.y, canvasW = res.x;
            const std::string mode = m_doc.value("scaleMode", std::string("ConstantPoints"));
            if (mode == "ReferenceHeight") {
                canvasH = m_doc.value("referenceHeight", 720.0f);
                canvasW = canvasH * res.x / res.y;
            }
            const ImVec2 avail = ImGui::GetContentRegionAvail();
            float zoom = m_zoom;
            if (zoom <= 0.0f) zoom = std::max(0.05f, std::min((avail.x - 8.0f) / canvasW, (avail.y - 8.0f) / canvasH));
            const ImVec2 size(canvasW * zoom, canvasH * zoom);
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##uicanvas", ImVec2(std::max(size.x, 1.0f), std::max(size.y, 1.0f)));
            const bool hovered = ImGui::IsItemHovered();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(26, 28, 34, 255));
            // a faint grid, 50 units
            for (float gx = 50.0f; gx < canvasW; gx += 50.0f) dl->AddLine(ImVec2(origin.x + gx * zoom, origin.y), ImVec2(origin.x + gx * zoom, origin.y + size.y), IM_COL32(255, 255, 255, 10));
            for (float gy = 50.0f; gy < canvasH; gy += 50.0f) dl->AddLine(ImVec2(origin.x, origin.y + gy * zoom), ImVec2(origin.x + size.x, origin.y + gy * zoom), IM_COL32(255, 255, 255, 10));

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
                const UiEdit::R vis = UiEdit::Intersect(it.bounds, it.clip);
                if (vis.w <= 0.0f || vis.h <= 0.0f) continue;
                const ImVec4 c = toScreen(vis);
                dl->PushClipRect(ImVec2(c.x, c.y), ImVec2(c.z, c.w), true);
                DrawWidget(dl, it, layouter, origin, zoom);
                dl->PopClipRect();
            }
            // selection outline
            if (!m_sel.empty())
                for (const UiEdit::Item& it : m_items)
                    if (it.path == m_sel) {
                        const ImVec4 c = toScreen(it.bounds);
                        dl->AddRect(ImVec2(c.x, c.y), ImVec2(c.z, c.w), IM_COL32(255, 190, 60, 255), 0.0f, 0, 2.0f);
                    }
            dl->PopClipRect();
            dl->AddRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(90, 95, 110, 255));

            // picking and dragging
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const UiEdit::V2 p{ (mouse.x - origin.x) / zoom, (mouse.y - origin.y) / zoom };
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                m_dragging = false;
                for (int i = static_cast<int>(m_items.size()) - 1; i >= 0; --i) {
                    const UiEdit::Item& it = m_items[static_cast<size_t>(i)];
                    if (it.bounds.Contains(p) && UiEdit::Intersect(it.bounds, it.clip).Contains(p)) { m_sel = it.path; m_dragging = true; break; }
                }
                if (!m_dragging) m_sel.clear();
            }
            if (m_dragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && !m_sel.empty()) {
                json* w = UiEdit::Resolve(m_doc, m_sel);
                if (w) {
                    const std::string type = w->value("type", std::string("Panel"));
                    json* siblings = UiEdit::SiblingList(m_doc, m_sel);
                    bool freeLayout = true;
                    if (m_sel.size() > 1) {
                        std::vector<int> parentPath(m_sel.begin(), m_sel.end() - 1);
                        json* parent = UiEdit::Resolve(m_doc, parentPath);
                        if (parent) freeLayout = UiEdit::Str(*parent, parent->value("type", std::string("Panel")), "Layout") == "None";
                    }
                    (void)siblings;
                    if (freeLayout) {
                        const ImVec2 d = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f);
                        ImGui::ResetMouseDragDelta(ImGuiMouseButton_Left);
                        UiEdit::V2 off = UiEdit::Vec(*w, type, "Offset");
                        const bool stretch = UiEdit::Str(*w, type, "Anchor") == "Stretch";
                        const float sign = stretch ? 0.0f : 1.0f;   // a stretched widget's offset is a margin; leave it to the Inspector
                        off.x += d.x / zoom * sign; off.y += d.y / zoom * sign;
                        UiEdit::SetProp(*w, type, "Offset", json::array({ std::round(off.x), std::round(off.y) }));
                        Touch();
                    }
                }
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) m_dragging = false;
            if (hovered && !m_sel.empty() && ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !ImGui::GetIO().WantTextInput) Delete(m_sel);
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
        void DrawInspector() {
            if (m_sel.empty()) { DrawCanvasProps(); return; }
            json* w = UiEdit::Resolve(m_doc, m_sel);
            if (!w) { m_sel.clear(); return; }
            const std::string type = w->value("type", std::string("Panel"));
            ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "%s", type.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(%d children)", w->contains("children") ? static_cast<int>((*w)["children"].size()) : 0);
            if (type == "TabView") { if (ImGui::SmallButton("Add tab")) AddTab(*w); }
            ImGui::Separator();
            std::string lastGroup;
            // Name first, then the groups in the order the types list them.
            for (const char* group : { "State", "Widget", "Placement", "Layout" }) {
                bool any = false;
                for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == group) { any = true; break; }
                if (!any) continue;
                const bool open = std::strcmp(group, "State") == 0 || ImGui::CollapsingHeader(group == std::string("Widget") ? type.c_str() : group, ImGuiTreeNodeFlags_DefaultOpen);
                if (!open) continue;
                if (std::strcmp(group, "State") == 0) {
                    // Name stays on top and the other state flags sit in their own section further down.
                    const UiEdit::PropDef* name = UiEdit::FindProp(type, "Name");
                    if (name) EditProp(*w, type, *name);
                    continue;
                }
                for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == group) EditProp(*w, type, d);
            }
            if (ImGui::CollapsingHeader("State", ImGuiTreeNodeFlags_DefaultOpen))
                for (const UiEdit::PropDef& d : UiEdit::PropsFor(type)) if (d.group == "State" && d.name != "Name") EditProp(*w, type, d);
        }

        void DrawCanvasProps() {
            ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "Canvas");
            ImGui::Separator();
            ImGui::PushItemWidth(-ImGui::GetFontSize() * 8.0f);
            auto edit = [&](const char* label, auto&& fn) { ImGui::PushID(label); fn(); ImGui::PopID(); };
            edit("sort", [&] { int v = m_doc.value("sortOrder", 0); if (ImGui::DragInt("Sort order", &v)) { m_doc["sortOrder"] = v; Touch(); } });
            edit("vis", [&] { bool v = m_doc.value("visible", true); if (ImGui::Checkbox("Visible", &v)) { if (v) m_doc.erase("visible"); else m_doc["visible"] = false; Touch(); } });
            edit("op", [&] { float v = m_doc.value("opacity", 1.0f); if (ImGui::SliderFloat("Opacity", &v, 0, 1)) { m_doc["opacity"] = v; Touch(); } });
            edit("mode", [&] {
                int m = m_doc.value("scaleMode", std::string("ConstantPoints")) == "ReferenceHeight" ? 1 : 0;
                if (ImGui::Combo("Scale mode", &m, "ConstantPoints\0ReferenceHeight\0")) { m_doc["scaleMode"] = m == 1 ? "ReferenceHeight" : "ConstantPoints"; Touch(); }
            });
            edit("scale", [&] { float v = m_doc.value("scale", 1.0f); if (ImGui::DragFloat("Scale", &v, 0.01f, 0.1f, 8.0f)) { m_doc["scale"] = v; Touch(); } });
            edit("ref", [&] { float v = m_doc.value("referenceHeight", 720.0f); if (ImGui::DragFloat("Reference height", &v, 1.0f, 100.0f, 4000.0f)) { m_doc["referenceHeight"] = v; Touch(); } });
            ImGui::PopItemWidth();
            ImGui::Spacing();
            ImGui::TextWrapped("Load it in a script with Canvas.Load(\"%s\"), then find widgets by name to give them behavior.", m_name.c_str());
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
                ImGui::SameLine(ImGui::GetFontSize() * 7.5f);
            }
            ImGui::SetNextItemWidth(-resetW - ImGui::GetStyle().ItemSpacing.x);
            switch (d.kind) {
            case Kind::Str: {
                char buf[512]; std::snprintf(buf, sizeof(buf), "%s", cur.is_string() ? cur.get<std::string>().c_str() : "");
                if (ImGui::InputText(label, buf, sizeof(buf))) { next = std::string(buf); changed = true; }
                break; }
            case Kind::Bool: { bool v = cur.is_boolean() && cur.get<bool>(); if (ImGui::Checkbox(label, &v)) { next = v; changed = true; } break; }
            case Kind::Int: { int v = cur.is_number() ? cur.get<int>() : 0; if (ImGui::DragInt(label, &v)) { next = v; changed = true; } break; }
            case Kind::Float: { float v = cur.is_number() ? cur.get<float>() : 0.0f; if (ImGui::DragFloat(label, &v, 0.5f)) { next = v; changed = true; } break; }
            case Kind::Vec2: {
                float v[2] = { 0, 0 };
                if (cur.is_array() && cur.size() >= 2) { v[0] = cur[0].get<float>(); v[1] = cur[1].get<float>(); }
                if (ImGui::DragFloat2(label, v, 0.5f)) { next = json::array({ v[0], v[1] }); changed = true; }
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
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Back to the default");
            }
            ImGui::PopID();
        }
    };

} // namespace Sage
