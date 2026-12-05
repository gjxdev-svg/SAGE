// Put this file in Editor/UI/ScriptGraphView.cpp
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS   // ImVec2 + - * (must come before the first include of imgui.h)
#endif
#include "UI/ScriptGraphView.h"

#include "Scene/VisualScript/CSharpSyntax.h"

#include "imgui.h"

#if __has_include(<SDL3/SDL_events.h>)
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_version.h>
#include <SDL3/SDL_video.h>
#define SAGE_HAS_SDL_PINCH 1
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace Sage {

    using nlohmann::json;

    // ============================================================================================================
    //  Trackpad pinch (SDL 3.4+): a global watch shared by every view
    // ============================================================================================================
    namespace {
        float g_pinchFactor = 1.0f;
#ifdef SAGE_HAS_SDL_PINCH
        float g_pinchPrevious = 1.0f;
        int   g_watchers = 0;
#endif

#ifdef SAGE_HAS_SDL_PINCH
        bool SDLCALL OnPinch(void*, SDL_Event* event) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
            if (event->type == SDL_EVENT_PINCH_BEGIN) g_pinchPrevious = 1.0f;
            else if (event->type == SDL_EVENT_PINCH_UPDATE && event->pinch.scale > 0.0f) {
                float step = event->pinch.scale;   // macOS: the change since the last event
                const char* driver = SDL_GetCurrentVideoDriver();
                if (!driver || std::strcmp(driver, "cocoa") != 0) {   // X11 / Wayland: the scale since the gesture began
                    step = event->pinch.scale / g_pinchPrevious;
                    g_pinchPrevious = event->pinch.scale;
                }
                g_pinchFactor *= std::clamp(step, 0.5f, 2.0f);
            }
#else
            (void)event;
#endif
            return true;
        }
#endif
    }

    ScriptGraphView::ScriptGraphView() {
#ifdef SAGE_HAS_SDL_PINCH
        if (g_watchers++ == 0) SDL_AddEventWatch(OnPinch, nullptr);
#endif
    }

    ScriptGraphView::~ScriptGraphView() {
#ifdef SAGE_HAS_SDL_PINCH
        if (--g_watchers == 0) SDL_RemoveEventWatch(OnPinch, nullptr);
#endif
    }

    // ============================================================================================================
    //  Helpers
    // ============================================================================================================
    namespace {

        ImU32 PinColor(PinType t) {
            switch (t) {
            case PinType::Flow:    return IM_COL32(235, 235, 240, 255);
            case PinType::Bool:    return IM_COL32(230, 90, 90, 255);
            case PinType::Int:     return IM_COL32(80, 205, 190, 255);
            case PinType::Float:   return IM_COL32(120, 215, 100, 255);
            case PinType::String:  return IM_COL32(225, 110, 205, 255);
            case PinType::Vector2: return IM_COL32(240, 205, 80, 255);
            case PinType::Entity:  return IM_COL32(95, 160, 255, 255);
            default:               return IM_COL32(170, 170, 180, 255);
            }
        }

        ImU32 CategoryColor(const std::string& c) {
            if (c == "Events")    return IM_COL32(200, 70, 60, 255);
            if (c == "Functions") return IM_COL32(150, 90, 215, 255);
            if (c == "Control")   return IM_COL32(225, 160, 45, 255);
            if (c == "Variables") return IM_COL32(235, 115, 55, 255);
            if (c == "Operators") return IM_COL32(75, 175, 95, 255);
            if (c == "Code")      return IM_COL32(110, 115, 130, 255);
            if (c == "Input")     return IM_COL32(70, 135, 225, 255);
            if (c == "Movement")  return IM_COL32(60, 150, 235, 255);
            if (c == "Physics")   return IM_COL32(40, 165, 175, 255);
            if (c == "Sprites")   return IM_COL32(215, 95, 160, 255);
            if (c == "Camera")    return IM_COL32(60, 175, 215, 255);
            if (c == "Time" || c == "Math") return IM_COL32(90, 175, 130, 255);
            if (c == "Debug")     return IM_COL32(125, 130, 145, 255);
            if (c == "Objects")   return IM_COL32(110, 120, 230, 255);
            // other engine categories: a stable color from the name
            unsigned h = 2166136261u;
            for (const char ch : c) h = (h ^ static_cast<unsigned char>(ch)) * 16777619u;
            const int r = 90 + static_cast<int>(h & 0x7F), g = 90 + static_cast<int>((h >> 8) & 0x7F), b = 110 + static_cast<int>((h >> 16) & 0x6F);
            return IM_COL32(r, g, b, 255);
        }

        int StdResize(ImGuiInputTextCallbackData* d) {
            if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
                std::string* s = static_cast<std::string*>(d->UserData);
                s->resize(static_cast<size_t>(d->BufTextLen));
                d->Buf = s->data();
            }
            return 0;
        }

        bool InputStd(const char* id, std::string& s, ImGuiInputTextFlags flags = 0, const char* hint = nullptr) {
            flags |= ImGuiInputTextFlags_CallbackResize;
            if (hint) return ImGui::InputTextWithHint(id, hint, s.data(), s.capacity() + 1, flags, StdResize, &s);
            return ImGui::InputText(id, s.data(), s.capacity() + 1, flags, StdResize, &s);
        }

        std::string FloatText(double v) {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%.7g", v);
            return std::string(buf) + "f";
        }

        // What a typed-in value looks like in the box of an "any" pin, and back.
        std::string ValueToText(const json& v) {
            if (IsExprValue(v)) return v["expr"].get<std::string>();
            if (v.is_boolean()) return v.get<bool>() ? "true" : "false";
            if (v.is_number_integer()) return std::to_string(v.get<long long>());
            if (v.is_number()) return FloatText(v.get<double>());
            if (v.is_string()) {
                std::string r = "\"";
                for (const char c : v.get<std::string>()) { if (c == '"' || c == '\\') r += '\\'; r += c; }
                return r + "\"";
            }
            if (v.is_array() && v.size() == 2) return "new Vector2(" + FloatText(v[0].get<double>()) + ", " + FloatText(v[1].get<double>()) + ")";
            return "";
        }

        json TextToValue(const std::string& raw) {
            const std::string t = Cs::Trim(raw);
            if (t.empty()) return MakeExprValue("");
            if (t == "true") return true;
            if (t == "false") return false;
            const Cs::ExprP e = Cs::ParseExpression(t, 0, t.size());
            if (e && e->kind == Cs::Expr::Kind::Number) {
                std::string n = t;
                const bool real = n.find_first_of(".eE") != std::string::npos || n.back() == 'f' || n.back() == 'F';
                while (!n.empty() && (n.back() == 'f' || n.back() == 'F')) n.pop_back();
                try { const double d = std::stod(n); return real ? json(d) : json(static_cast<long long>(d)); }
                catch (...) {}
            }
            if (e && e->kind == Cs::Expr::Kind::Unary && e->op == "-" && e->kids.size() == 1 && e->kids[0]->kind == Cs::Expr::Kind::Number) {
                json inner = TextToValue(t.substr(1));
                if (inner.is_number_integer()) return -inner.get<long long>();
                if (inner.is_number()) return -inner.get<double>();
            }
            if (e && e->kind == Cs::Expr::Kind::String && e->op.empty() && t.size() >= 2 && t.find('\\') == std::string::npos) return t.substr(1, t.size() - 2);
            return MakeExprValue(t);
        }

        const char* const kTypeChoices[] = { "float", "int", "bool", "string", "Vector2", "Entity" };

        ImU32 Mix(ImU32 a, ImU32 b, float t) {
            auto ch = [&](int shift) { return static_cast<int>(((a >> shift) & 255) * (1.0f - t) + ((b >> shift) & 255) * t); };
            return IM_COL32(ch(IM_COL32_R_SHIFT), ch(IM_COL32_G_SHIFT), ch(IM_COL32_B_SHIFT), 255);
        }

        ImU32 WithAlpha(ImU32 c, int alpha) { return (c & 0x00FFFFFF) | (static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT); }

        // Text that does not fit is cut and ends in "..": words never run over their neighbours.
        std::string Ellipsize(ImFont* font, float size, const std::string& text, float maxW) {
            if (maxW < 6.0f || text.empty()) return "";
            if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x <= maxW) return text;
            std::string out = text;
            while (!out.empty()) {
                do { out.pop_back(); } while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80);
                if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, (out + "..").c_str()).x <= maxW) return out + "..";
            }
            return "";
        }

        std::string Lower(std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }

    } // namespace

    // ============================================================================================================
    //  Geometry
    // ============================================================================================================
    ScriptGraphView::Geo ScriptGraphView::GeoOf(const GraphNode& n) const {
        Geo g;
        g.min = ToScreen(n.x, n.y);
        const float h = n.desc ? NodeMetrics::Height(*n.desc) : 40.0f;
        g.max = ImVec2(g.min.x + NodeMetrics::kWidth * m_zoom, g.min.y + h * m_zoom);
        return g;
    }

    int ScriptGraphView::RowOfInput(const NodeDesc& d, size_t i) const { return static_cast<int>(i) + (d.IsHat() ? static_cast<int>(d.outputs.size()) : 0); }

    int ScriptGraphView::RowOfFlowOut(const NodeDesc& d, size_t i) const {
        return static_cast<int>(d.inputs.size()) + (d.IsHat() ? static_cast<int>(d.outputs.size()) : 0) + static_cast<int>(i);
    }

    void ScriptGraphView::CollectPins(const ScriptGraph& g) {
        m_pins.clear();
        m_pinIndex.clear();
        m_geo.clear();
        const float z = m_zoom;
        auto add = [&](int node, const std::string& pin, bool output, bool flow, PinType type, ImVec2 pos) {
            PinRef p; p.node = node; p.pin = pin; p.output = output; p.flow = flow; p.type = type; p.pos = pos;
            m_pinIndex[std::to_string(node) + "|" + pin + (output ? "|o" : "|i")] = m_pins.size();
            m_pins.push_back(std::move(p));
            };
        for (const GraphNode& n : g.nodes) {
            if (!n.desc) continue;
            const NodeDesc& d = *n.desc;
            const Geo geo = GeoOf(n);
            m_geo[n.id] = geo;
            auto rowY = [&](int row) { return geo.min.y + (NodeMetrics::kHeader + NodeMetrics::kRow * (static_cast<float>(row) + 0.5f)) * z; };
            const float headMid = geo.min.y + NodeMetrics::kHeader * 0.5f * z;
            if (d.flowIn) add(n.id, kFlowInPin, false, true, PinType::Flow, ImVec2(geo.min.x, headMid));
            for (size_t i = 0; i < d.inputs.size(); ++i) add(n.id, d.inputs[i].name, false, false, d.inputs[i].type, ImVec2(geo.min.x, rowY(RowOfInput(d, i))));
            if (d.kind == NodeKind::Value) {
                if (!d.outputs.empty()) add(n.id, d.outputs[0].name, true, false, d.outputs[0].type, ImVec2(geo.max.x, geo.min.y + NodeMetrics::kHeader * 0.5f * z));
            }
            else for (size_t i = 0; i < d.outputs.size(); ++i) add(n.id, d.outputs[i].name, true, false, d.outputs[i].type, ImVec2(geo.max.x, rowY(static_cast<int>(i))));
            if (d.flowOuts.size() == 1) add(n.id, d.flowOuts[0], true, true, PinType::Flow, ImVec2(geo.max.x, headMid));
            else for (size_t i = 0; i < d.flowOuts.size(); ++i) add(n.id, d.flowOuts[i], true, true, PinType::Flow, ImVec2(geo.max.x, rowY(RowOfFlowOut(d, i))));
        }
    }

    ScriptGraphView::PinRef ScriptGraphView::FindPin(int node, const std::string& pin, bool output) const {
        const auto it = m_pinIndex.find(std::to_string(node) + "|" + pin + (output ? "|o" : "|i"));
        return it == m_pinIndex.end() ? PinRef{} : m_pins[it->second];
    }

    // ============================================================================================================
    //  Public small things
    // ============================================================================================================
    void ScriptGraphView::Reset(const ScriptGraph& g, bool fit) {
        m_sel.clear(); m_undo.clear(); m_redo.clear();
        m_linking = false; m_dragNode = 0; m_marquee = false; m_panning = false;
        m_lastKey.clear();
        m_fitPending = fit;
        (void)g;
    }

    void ScriptGraphView::Rebased(const ScriptGraph& g) {
        for (auto it = m_sel.begin(); it != m_sel.end();) it = g.Find(*it) ? std::next(it) : m_sel.erase(it);
        m_linking = false; m_dragNode = 0;
    }

    void ScriptGraphView::SetSelection(std::set<int> sel) {
        if (sel == m_sel) return;
        m_sel = std::move(sel);
        if (onSelectionChanged) onSelectionChanged(m_sel.size() == 1 ? *m_sel.begin() : 0);
    }

    void ScriptGraphView::Select(int id, bool center, const ScriptGraph* g) {
        SetSelection(id ? std::set<int>{ id } : std::set<int>{});
        if (center && g && id) {
            if (const GraphNode* n = g->Find(id)) {
                m_pan.x = m_size.x * 0.5f - (n->x + NodeMetrics::kWidth * 0.5f) * m_zoom;
                m_pan.y = m_size.y * 0.35f - n->y * m_zoom;
            }
        }
    }

    void ScriptGraphView::FitView(const ScriptGraph& g) {
        if (g.nodes.empty() || m_size.x < 50 || m_size.y < 50) { m_fitPending = g.nodes.empty() ? false : true; m_pan = ImVec2(40, 40); m_zoom = 1.0f; return; }
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const GraphNode& n : g.nodes) {
            if (!n.desc) continue;
            x0 = std::min(x0, n.x); y0 = std::min(y0, n.y);
            x1 = std::max(x1, n.x + NodeMetrics::kWidth); y1 = std::max(y1, n.y + NodeMetrics::Height(*n.desc));
        }
        const float w = std::max(1.0f, x1 - x0), h = std::max(1.0f, y1 - y0);
        m_zoom = std::clamp(std::min((m_size.x - 80.0f) / w, (m_size.y - 80.0f) / h), 0.05f, 1.0f);
        m_pan = ImVec2(40.0f - x0 * m_zoom, 40.0f - y0 * m_zoom);
        m_fitPending = false;
    }

    // ============================================================================================================
    //  Undo
    // ============================================================================================================
    void ScriptGraphView::RecordEdit(const ScriptGraph& g, const std::string& key) {
        const double now = ImGui::GetTime();
        if (key == m_lastKey && now - m_lastKeyTime < 1.0) { m_lastKeyTime = now; return; }
        m_undo.push_back(g.ToJson());
        if (m_undo.size() > 100) m_undo.erase(m_undo.begin());
        m_redo.clear();
        m_lastKey = key;
        m_lastKeyTime = now;
    }

    void ScriptGraphView::Undo(ScriptGraph& g, Result& out) {
        if (m_undo.empty()) return;
        m_redo.push_back(g.ToJson());
        ScriptGraph restored;
        if (ScriptGraph::FromJson(m_undo.back(), restored)) { restored.name = g.name; g = std::move(restored); }
        m_undo.pop_back();
        m_lastKey.clear();
        Rebased(g);
        out.codeChanged = true;
    }

    void ScriptGraphView::Redo(ScriptGraph& g, Result& out) {
        if (m_redo.empty()) return;
        m_undo.push_back(g.ToJson());
        ScriptGraph restored;
        if (ScriptGraph::FromJson(m_redo.back(), restored)) { restored.name = g.name; g = std::move(restored); }
        m_redo.pop_back();
        m_lastKey.clear();
        Rebased(g);
        out.codeChanged = true;
    }

    // ============================================================================================================
    //  The canvas
    // ============================================================================================================
    ScriptGraphView::Result ScriptGraphView::Draw(ScriptGraph& g, const ImVec2& avail, const std::vector<Diagnostic>& diags, bool readOnly) {
        Result out;
        (void)avail;
        m_problem.clear(); m_problemIsError.clear();
        for (const Diagnostic& d : diags) {
            if (!d.node) continue;
            const bool err = d.severity == Diagnostic::Severity::Error;
            if (!m_problem.count(d.node) || (err && !m_problemIsError[d.node])) { m_problem[d.node] = d.message; m_problemIsError[d.node] = err; }
        }

        DrawToolbar(g, out, readOnly);

        const ImVec2 region = ImGui::GetContentRegionAvail();
        const float sideW = m_showSide ? m_sideWidth : 0.0f;
        ImGui::BeginChild("##sg_canvas", ImVec2(std::max(50.0f, region.x - (m_showSide ? sideW + 6.0f : 0.0f)), region.y), ImGuiChildFlags_Borders,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove);
        DrawCanvas(g, out, readOnly);
        ImGui::EndChild();

        if (m_showSide) {
            ImGui::SameLine();
            ImGui::BeginChild("##sg_side", ImVec2(sideW, region.y), ImGuiChildFlags_Borders);
            DrawSidePanel(g, diags, out, readOnly);
            ImGui::EndChild();
        }

        DrawPalette(g, out);
        DrawPicker(g, out);
        if (out.codeChanged) Normalize(g);
        return out;
    }

    void ScriptGraphView::DrawGrid(ImDrawList* dl, const ImVec2& p0, const ImVec2& size) const {
        dl->AddRectFilled(p0, p0 + size, IM_COL32(20, 21, 26, 255));
        float step = 28.0f * m_zoom;
        while (step < 16.0f) step *= 2.0f;
        const float ox = std::fmod(m_pan.x, step), oy = std::fmod(m_pan.y, step);
        int ix = 0;
        for (float x = ox; x < size.x; x += step, ++ix) {
            int iy = 0;
            for (float y = oy; y < size.y; y += step, ++iy) {
                const bool major = (ix % 4 == 0) && (iy % 4 == 0);
                dl->AddRectFilled(ImVec2(p0.x + x - 0.8f, p0.y + y - 0.8f), ImVec2(p0.x + x + (major ? 1.6f : 0.8f), p0.y + y + (major ? 1.6f : 0.8f)), major ? IM_COL32(255, 255, 255, 34) : IM_COL32(255, 255, 255, 18));
            }
        }
    }

    void ScriptGraphView::DrawLinks(ImDrawList* dl, const ScriptGraph& g) const {
        const float z = m_zoom;
        for (const GraphLink& l : g.links) {
            const auto a = m_pinIndex.find(std::to_string(l.from) + "|" + l.fromPin + "|o");
            const auto b = m_pinIndex.find(std::to_string(l.to) + "|" + l.toPin + "|i");
            if (a == m_pinIndex.end() || b == m_pinIndex.end()) continue;
            const PinRef& pa = m_pins[a->second];
            const PinRef& pb = m_pins[b->second];
            const bool hot = m_sel.count(l.from) || m_sel.count(l.to);
            ImU32 col = PinColor(pa.flow ? PinType::Flow : pa.type);
            if (!hot) col = (col & 0x00FFFFFF) | (static_cast<ImU32>(pa.flow ? 190 : 150) << IM_COL32_A_SHIFT);
            const float width = (pa.flow ? 2.4f : 1.8f) * std::max(0.6f, z) * (hot ? 1.25f : 1.0f);
            const float d = std::max(40.0f * z, std::abs(pb.pos.x - pa.pos.x) * 0.5f);
            const ImVec2 c1(pa.pos.x + d, pa.pos.y), c2(pb.pos.x - d, pb.pos.y);
            dl->AddBezierCubic(pa.pos, c1, c2, pb.pos, IM_COL32(0, 0, 0, 90), width + 2.5f);
            dl->AddBezierCubic(pa.pos, c1, c2, pb.pos, col, width);
        }
    }

    bool ScriptGraphView::DrawCanvas(ScriptGraph& g, Result& out, bool readOnly) {
        ImGuiIO& io = ImGui::GetIO();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        m_origin = ImGui::GetCursorScreenPos();
        m_size = ImGui::GetContentRegionAvail();
        const bool popupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !popupOpen;
        if (m_fitPending) FitView(g);

        dl->PushClipRect(m_origin, m_origin + m_size, true);
        DrawGrid(dl, m_origin, m_size);

        // ---- view: zoom, scroll ----
        if (hovered) {
            auto zoomAt = [&](float factor) {
                const float old = m_zoom;
                m_zoom = std::clamp(m_zoom * factor, 0.05f, 2.0f);
                const ImVec2 m = io.MousePos - m_origin;
                m_pan = m - (m - m_pan) * (m_zoom / old);
                };
            if (io.KeyCtrl && io.MouseWheel != 0.0f) zoomAt(std::pow(1.1f, io.MouseWheel));
            else if (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f) {
                m_pan.y += io.MouseWheel * 48.0f * (io.KeyShift ? 0.0f : 1.0f);
                m_pan.x += (io.MouseWheelH + (io.KeyShift ? io.MouseWheel : 0.0f)) * 48.0f;
            }
            if (g_pinchFactor != 1.0f) zoomAt(g_pinchFactor);
        }
        g_pinchFactor = 1.0f;

        CollectPins(g);
        m_hoverPin = PinRef{};
        if (hovered && !m_dragMoved) {
            float best = (9.0f * std::max(0.8f, m_zoom)) * (9.0f * std::max(0.8f, m_zoom));
            for (const PinRef& p : m_pins) {
                const float dx = io.MousePos.x - p.pos.x, dy = io.MousePos.y - p.pos.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < best) { best = d2; m_hoverPin = p; }
            }
        }

        DrawFrames(dl, g, out, readOnly);
        DrawLinks(dl, g);

        // the wire being dragged
        if (m_linking) {
            const PinRef from = FindPin(m_linkFrom.node, m_linkFrom.pin, m_linkFrom.output);
            if (from.Valid()) {
                const ImVec2 a = from.output ? from.pos : io.MousePos, b = from.output ? io.MousePos : from.pos;
                const float d = std::max(40.0f * m_zoom, std::abs(b.x - a.x) * 0.5f);
                const ImVec2 c1(a.x + d, a.y), c2(b.x - d, b.y);
                dl->AddBezierCubic(a, c1, c2, b, PinColor(from.flow ? PinType::Flow : from.type), 2.5f);
            }
        }

        // ---- nodes (values after statements so they sit on top of the stack's wires) ----
        std::vector<int> order;
        for (const GraphNode& n : g.nodes) if (n.desc && !m_sel.count(n.id)) order.push_back(n.id);
        for (const int id : m_sel) if (g.Find(id)) order.push_back(id);
        m_hoverNode = 0;
        for (const int id : order) {
            GraphNode* n = g.Find(id);
            if (!n || !n->desc) continue;
            const Geo geo = m_geo[id];
            if (geo.max.x < m_origin.x || geo.min.x > m_origin.x + m_size.x || geo.max.y < m_origin.y || geo.min.y > m_origin.y + m_size.y) continue;
            DrawNode(dl, g, *n, geo, out, readOnly);
        }

        // ---- pins: hover, start a wire ----
        if (m_hoverPin.Valid()) {
            const PinRef& p = m_hoverPin;
            dl->AddCircle(p.pos, 8.0f * std::max(0.8f, m_zoom), IM_COL32(255, 255, 255, 220), 0, 2.0f);
            if (!m_linking && hovered) ImGui::SetTooltip("%s", PinHelpText(p.flow ? PinType::Flow : p.type, p.output).c_str());
        }
        if (!readOnly && hovered && m_hoverPin.Valid() && !m_linking && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            m_linking = true;
            m_linkFrom = m_hoverPin;
            m_dragNode = 0;
        }
        if (m_linking) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (m_hoverPin.Valid() && m_hoverPin.node != m_linkFrom.node && m_hoverPin.output != m_linkFrom.output) {
                std::string why;
                const PinRef a = m_linkFrom.output ? m_linkFrom : m_hoverPin, b = m_linkFrom.output ? m_hoverPin : m_linkFrom;
                const bool ok = g.CanConnect(a.node, a.pin, b.node, b.pin, &why);
                dl->AddCircle(m_hoverPin.pos, 10.0f * std::max(0.8f, m_zoom), ok ? IM_COL32(120, 255, 140, 255) : IM_COL32(255, 100, 100, 255), 0, 2.5f);
                if (!ok) ImGui::SetTooltip("%s", why.c_str());
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                m_linking = false;
                if (m_hoverPin.Valid() && m_hoverPin.node != m_linkFrom.node && m_hoverPin.output != m_linkFrom.output) {
                    std::string why;
                    RecordEdit(g, "wire");
                    if (ConnectSmart(g, m_linkFrom, m_hoverPin, &why)) out.codeChanged = true;
                    else { Status(why); m_undo.pop_back(); m_lastKey.clear(); }
                }
                else if (!m_hoverPin.Valid() && hovered) {   // dropped on empty space: search for a node to plug in
                    m_paletteFrom = m_linkFrom;
                    m_paletteAt = io.MousePos;
                    m_openPalette = true;
                }
            }
        }

        // ---- empty space: pan, marquee, menus ----
        if (hovered && !ImGui::IsAnyItemHovered() && !m_hoverPin.Valid() && !m_linking) {
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                if (io.KeyShift) { m_marquee = true; m_marqueeStart = io.MousePos; }
                else { m_panning = true; m_panTravel = 0.0f; }
            }
            if (!readOnly && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { m_paletteFrom = PinRef{}; m_paletteAt = io.MousePos; m_openPalette = true; }
        }
        if (!readOnly && hovered && m_hoverPin.Valid() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {   // remove the wires of a pin
            const PinRef p = m_hoverPin;
            std::vector<GraphLink> doomed;
            for (const GraphLink& l : g.links) if ((p.output && l.from == p.node && l.fromPin == p.pin) || (!p.output && l.to == p.node && l.toPin == p.pin)) doomed.push_back(l);
            if (!doomed.empty()) { RecordEdit(g, "unwire"); for (const GraphLink& l : doomed) g.RemoveLink(l); out.codeChanged = true; }
        }
        if (m_panning) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) { m_pan += io.MouseDelta; m_panTravel += std::abs(io.MouseDelta.x) + std::abs(io.MouseDelta.y); ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll); }
            else { if (m_panTravel < 4.0f) SetSelection({}); m_panning = false; }
        }
        if (m_marquee) {
            const ImVec2 a(std::min(m_marqueeStart.x, io.MousePos.x), std::min(m_marqueeStart.y, io.MousePos.y));
            const ImVec2 b(std::max(m_marqueeStart.x, io.MousePos.x), std::max(m_marqueeStart.y, io.MousePos.y));
            dl->AddRectFilled(a, b, IM_COL32(110, 160, 255, 40));
            dl->AddRect(a, b, IM_COL32(110, 160, 255, 200));
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                std::set<int> sel;
                for (const auto& [id, geo] : m_geo) if (geo.max.x >= a.x && geo.min.x <= b.x && geo.max.y >= a.y && geo.min.y <= b.y) sel.insert(id);
                SetSelection(sel);
                m_marquee = false;
            }
        }

        // ---- keys ----
        if (!readOnly && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsAnyItemActive()) {
            if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
                if (!m_sel.empty()) { RecordEdit(g, "delete"); const std::set<int> doomed = m_sel; DeleteNodes(g, doomed); out.codeChanged = true; }
            }
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false) && !m_sel.empty()) { RecordEdit(g, "duplicate"); DuplicateSelection(g); out.codeChanged = true; }
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) { if (io.KeyShift) Redo(g, out); else Undo(g, out); }
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) Redo(g, out);
            if (ImGui::IsKeyPressed(ImGuiKey_F, false) && !io.KeyCtrl) FitView(g);
        }

        // ---- empty hint ----
        bool anyNode = false;
        for (const GraphNode& n : g.nodes) if (n.desc) anyNode = true;
        if (!anyNode) {
            const char* msg = "Right-click to add a node  -  start with an Update event";
            const ImVec2 sz = ImGui::CalcTextSize(msg);
            dl->AddText(m_origin + (m_size - sz) * 0.5f, IM_COL32(180, 180, 190, 200), msg);
        }
        dl->PopClipRect();
        return true;
    }

    // ============================================================================================================
    //  One framed block per method (like a comment box in a material graph)
    // ============================================================================================================
    void ScriptGraphView::DrawFrames(ImDrawList* dl, ScriptGraph& g, Result& out, bool readOnly) {
        ImGuiIO& io = ImGui::GetIO();
        const float z = m_zoom;
        // which nodes belong to which method: only worked out again when the wiring changes
        size_t key = g.nodes.size() * 1000003u + g.links.size();
        for (const GraphLink& l : g.links) key = key * 31u + static_cast<size_t>(l.from) * 7u + static_cast<size_t>(l.to);
        if (key != m_ownKey) {
            m_ownKey = key;
            m_owned.clear();
            for (const int hat : g.Hats()) m_owned[hat] = g.CanonicalOrder(hat);
        }
        const float pad = 30.0f * z, title = 34.0f * z;
        ImFont* font = ImGui::GetFont();
        for (const int hat : g.Hats()) {
            const GraphNode* h = g.Find(hat);
            const auto it = m_owned.find(hat);
            if (!h || it == m_owned.end()) continue;
            ImVec2 mn(1e9f, 1e9f), mx(-1e9f, -1e9f);
            for (const int id : it->second) {
                const auto gi = m_geo.find(id);
                if (gi == m_geo.end()) continue;
                mn.x = std::min(mn.x, gi->second.min.x); mn.y = std::min(mn.y, gi->second.min.y);
                mx.x = std::max(mx.x, gi->second.max.x); mx.y = std::max(mx.y, gi->second.max.y);
            }
            if (mn.x > mx.x) continue;
            mn = ImVec2(mn.x - pad, mn.y - pad - title);
            mx = ImVec2(mx.x + pad, mx.y + pad);
            if (mx.x < m_origin.x || mn.x > m_origin.x + m_size.x || mx.y < m_origin.y || mn.y > m_origin.y + m_size.y) continue;
            const ImU32 accent = CategoryColor(h->desc->category);
            const bool selected = m_sel.count(hat) != 0;
            dl->AddRectFilled(mn, mx, IM_COL32(255, 255, 255, 7), 12.0f * z);
            dl->AddRectFilled(mn, mx, WithAlpha(accent, 14), 12.0f * z);
            dl->AddRectFilled(mn, ImVec2(mx.x, mn.y + title), WithAlpha(accent, selected ? 70 : 40), 12.0f * z, ImDrawFlags_RoundTop);
            dl->AddRect(mn, mx, WithAlpha(accent, selected ? 220 : 85), 12.0f * z, 0, selected ? 2.0f : 1.2f);
            if (z >= 0.3f) {
                const float tfs = ImGui::GetFontSize() * 1.1f * z;
                dl->AddCircleFilled(ImVec2(mn.x + 18.0f * z, mn.y + title * 0.5f), 4.5f * z, accent);
                const std::string sig = Ellipsize(font, tfs, g.Signature(hat), mx.x - mn.x - 44.0f * z);
                dl->AddText(font, tfs, ImVec2(mn.x + 30.0f * z, mn.y + (title - tfs) * 0.5f), IM_COL32(238, 240, 248, 255), sig.c_str());
            }
            // the title bar moves the whole method
            ImGui::SetNextItemAllowOverlap();
            ImGui::SetCursorScreenPos(mn);
            ImGui::PushID(hat + 0x40000000);
            ImGui::InvisibleButton("##frame", ImVec2(mx.x - mn.x, title));
            const bool hov = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !m_linking) {
                SetSelection({ hat });
                if (!readOnly) {
                    m_frameDrag = hat;
                    m_frameStart = io.MousePos;
                    m_frameMoved = false;
                    m_frameOrigins.clear();
                    for (const int id : it->second) if (const GraphNode* m = g.Find(id)) m_frameOrigins.push_back({ id, ImVec2(m->x, m->y) });
                }
            }
            if (m_frameDrag == hat && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f)) {
                if (!m_frameMoved) { m_frameMoved = true; RecordEdit(g, "frame" + std::to_string(hat)); }
                const ImVec2 delta = io.MousePos - m_frameStart;
                for (const auto& [id, origin] : m_frameOrigins)
                    if (GraphNode* m = g.Find(id)) { m->x = origin.x + delta.x / m_zoom; m->y = origin.y + delta.y / m_zoom; }
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            }
            if (m_frameDrag == hat && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) { if (m_frameMoved) out.layoutChanged = true; m_frameDrag = 0; m_frameMoved = false; }
            if (hov && !m_frameMoved && !m_linking && !m_dragMoved) ImGui::SetTooltip("%s\nDrag the title to move the whole method.", g.Signature(hat).c_str());
            ImGui::PopID();
        }
    }

    // ============================================================================================================
    //  One node
    // ============================================================================================================
    void ScriptGraphView::CollectMoving(const ScriptGraph& g, int root, bool wholeStack, std::set<int>& outSet) const {
        std::vector<int> stack = { root };
        while (!stack.empty()) {
            const int id = stack.back(); stack.pop_back();
            if (!outSet.insert(id).second) continue;
            const GraphNode* n = g.Find(id);
            if (!n || !n->desc) continue;
            for (const PinDesc& pin : n->desc->inputs)   // the values only this node uses
                if (const GraphLink* l = g.LinkIntoInput(id, pin.name)) {
                    const GraphNode* p = g.Find(l->from);
                    if (p && p->desc && p->desc->kind == NodeKind::Value && g.ConsumerCount(p->id) == 1) stack.push_back(p->id);
                }
            if (wholeStack)
                for (const GraphLink& l : g.links) if (l.from == id && l.toPin == kFlowInPin) stack.push_back(l.to);
        }
    }

    void ScriptGraphView::DrawNode(ImDrawList* dl, ScriptGraph& g, GraphNode& n, const Geo& geo, Result& out, bool readOnly) {
        ImGuiIO& io = ImGui::GetIO();
        const NodeDesc& d = *n.desc;
        const float z = m_zoom;
        const bool selected = m_sel.count(n.id) != 0;
        const bool isValue = d.kind == NodeKind::Value;
        const bool hat = d.IsHat();
        const ImU32 accent = CategoryColor(d.category);
        const ImVec2 size = geo.max - geo.min;
        const float round = (isValue ? 12.0f : 6.0f) * z;
        const bool detail = z >= 0.5f;
        const auto prob = m_problem.find(n.id);

        // card: soft shadow, dark body, tinted header, hairline border
        const float headerH = NodeMetrics::kHeader * z;
        for (int i = 3; i >= 1; --i)
            dl->AddRectFilled(geo.min + ImVec2(-0.5f * i, 1.5f * i) * z, geo.max + ImVec2(0.5f * i, 2.0f * i) * z, IM_COL32(0, 0, 0, 22), round + 1.5f * i * z);
        const ImU32 bodyCol = IM_COL32(33, 35, 44, 252);
        dl->AddRectFilled(geo.min, geo.max, bodyCol, round);
        const ImU32 headCol = Mix(bodyCol, accent, hat ? 0.66f : 0.52f);
        dl->AddRectFilled(geo.min, ImVec2(geo.max.x, geo.min.y + headerH), headCol, round, ImDrawFlags_RoundTop);
        dl->AddRectFilled(ImVec2(geo.min.x, geo.min.y + headerH - 1.0f), ImVec2(geo.max.x, geo.min.y + headerH), IM_COL32(0, 0, 0, 50));
        dl->AddRect(geo.min, geo.max, IM_COL32(255, 255, 255, 20), round, 0, 1.0f);
        if (selected) {
            dl->AddRect(geo.min - ImVec2(2, 2) * z, geo.max + ImVec2(2, 2) * z, WithAlpha(accent, 110), round + 2.0f * z, 0, 3.0f * z);
            dl->AddRect(geo.min, geo.max, IM_COL32(255, 255, 255, 235), round, 0, 1.5f);
        }
        if (prob != m_problem.end()) dl->AddRect(geo.min, geo.max, m_problemIsError[n.id] ? IM_COL32(255, 92, 92, 255) : IM_COL32(255, 196, 80, 255), round, 0, 2.0f);

        // title: it gets what the subtitle and the warning badge leave; the subtitle only shows when there is room for both
        ImFont* font = ImGui::GetFont();
        const float fs = ImGui::GetFontSize() * z;
        if (detail) {
            const float padL = (isValue ? 12.0f : 26.0f) * z;
            const float padR = (10.0f + (prob != m_problem.end() ? 20.0f : 0.0f)) * z;
            const float avail = size.x - padL - padR;
            const float sfs = fs * 0.8f;
            const float sw = d.subtitle.empty() ? 0.0f : font->CalcTextSizeA(sfs, FLT_MAX, 0.0f, d.subtitle.c_str()).x;
            const float tw = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, d.title.c_str()).x;
            const bool showSub = !d.subtitle.empty() && z >= 0.7f && tw + 14.0f * z + sw <= avail;
            const std::string title = Ellipsize(font, fs, d.title, showSub ? avail - sw - 14.0f * z : avail);
            const float th = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, "Ag").y;
            dl->AddText(font, fs, ImVec2(geo.min.x + padL, geo.min.y + (headerH - th) * 0.5f), IM_COL32(250, 250, 253, 255), title.c_str());
            if (showSub) {
                const float sh = font->CalcTextSizeA(sfs, FLT_MAX, 0.0f, "Ag").y;
                dl->AddText(font, sfs, ImVec2(geo.max.x - padR - sw, geo.min.y + (headerH - sh) * 0.5f), IM_COL32(255, 255, 255, 140), d.subtitle.c_str());
            }
            if (prob != m_problem.end()) {
                const ImVec2 c(geo.max.x - 14.0f * z, geo.min.y + headerH * 0.5f);
                dl->AddCircleFilled(c, 7.0f * z, m_problemIsError[n.id] ? IM_COL32(255, 92, 92, 255) : IM_COL32(255, 196, 80, 255));
                const ImVec2 ts = font->CalcTextSizeA(fs * 0.85f, FLT_MAX, 0.0f, "!");
                dl->AddText(font, fs * 0.85f, c - ts * 0.5f, IM_COL32(30, 24, 20, 255), "!");
            }
        }

        // the node itself: select / drag
        ImGui::SetNextItemAllowOverlap();
        ImGui::SetCursorScreenPos(geo.min);
        ImGui::PushID(n.id);
        ImGui::InvisibleButton("##node", size);
        const bool itemHovered = ImGui::IsItemHovered();
        if (itemHovered) m_hoverNode = n.id;
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !m_hoverPin.Valid() && !m_linking) {
            if (io.KeyCtrl || io.KeyShift) { std::set<int> s = m_sel; if (!s.erase(n.id)) s.insert(n.id); SetSelection(s); }
            else if (!selected) SetSelection({ n.id });
            if (!readOnly) {
                m_dragNode = n.id;
                m_dragStart = io.MousePos;
                m_dragMoved = false;
                m_dragDetached = false;
                std::set<int> moving;
                for (const int s : m_sel) CollectMoving(g, s, g.Find(s)->desc->IsHat(), moving);
                m_dragOrigins.clear();
                for (const int id : moving) if (const GraphNode* m = g.Find(id)) m_dragOrigins.push_back({ id, ImVec2(m->x, m->y) });
            }
        }
        if (m_dragNode == n.id && ImGui::IsItemActive() && !m_linking) {
            const ImVec2 delta = io.MousePos - m_dragStart;
            if (!m_dragMoved && (std::abs(delta.x) + std::abs(delta.y)) > 4.0f) {
                m_dragMoved = true;
                RecordEdit(g, "move" + std::to_string(n.id));
                if (io.KeyAlt && !hat && d.flowIn) {   // Alt: take the block out of its stack
                    std::vector<GraphLink> in;
                    for (const GraphLink& l : g.links) if (l.to == n.id && l.toPin == kFlowInPin) in.push_back(l);
                    for (const GraphLink& l : in) g.RemoveLink(l);
                    if (!in.empty()) { m_dragDetached = true; out.codeChanged = true; }
                }
            }
            if (m_dragMoved)
                for (const auto& [id, origin] : m_dragOrigins)
                    if (GraphNode* m = g.Find(id)) { m->x = origin.x + delta.x / m_zoom; m->y = origin.y + delta.y / m_zoom; }
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            if (m_dragMoved && !hat && d.flowIn && !g.LinkIntoInput(n.id, kFlowInPin)) {   // show where it would snap
                // (drawn in TrySnap's preview below)
            }
        }
        if (m_dragNode == n.id && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (m_dragMoved) { out.layoutChanged = true; TrySnap(g, n.id, out); }
            m_dragNode = 0;
            m_dragMoved = false;
        }
        if (itemHovered && !m_linking && ImGui::IsMouseHoveringRect(geo.min, ImVec2(geo.max.x, geo.min.y + headerH)) && !d.doc.empty() && !m_dragMoved && !ImGui::IsAnyItemActive()) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
            ImGui::TextUnformatted(d.doc.c_str());
            if (prob != m_problem.end()) ImGui::TextColored(m_problemIsError[n.id] ? ImVec4(1, 0.5f, 0.45f, 1) : ImVec4(1, 0.85f, 0.4f, 1), "%s", prob->second.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        else if (itemHovered && prob != m_problem.end() && !m_dragMoved && ImGui::IsMouseHoveringRect(geo.min, ImVec2(geo.max.x, geo.min.y + headerH)))
            ImGui::SetTooltip("%s", prob->second.c_str());

        // rows
        auto rowTop = [&](int row) { return geo.min.y + (NodeMetrics::kHeader + NodeMetrics::kRow * static_cast<float>(row)) * z; };
        const float lfs = fs * 0.92f;
        float labelText = 0.0f;
        for (const PinDesc& pin : d.inputs) labelText = std::max(labelText, font->CalcTextSizeA(lfs, FLT_MAX, 0.0f, pin.Label().c_str()).x);
        const float labelW = std::clamp(labelText + 20.0f * z, size.x * 0.26f, size.x * 0.46f);

        if (!isValue) {   // parameters of a hat (data outputs)
            for (size_t i = 0; i < d.outputs.size() && detail; ++i) {
                const PinDesc& p = d.outputs[i];
                const std::string text = Ellipsize(font, lfs, p.name + (p.csType.empty() ? "" : "  " + p.csType), size.x - 36.0f * z);
                const ImVec2 ts = font->CalcTextSizeA(lfs, FLT_MAX, 0.0f, text.c_str());
                dl->AddText(font, lfs, ImVec2(geo.max.x - ts.x - 14.0f * z, rowTop(static_cast<int>(i)) + (NodeMetrics::kRow * z - ts.y) * 0.5f), IM_COL32(222, 224, 235, 255), text.c_str());
            }
        }
        for (size_t i = 0; i < d.inputs.size(); ++i) {
            const PinDesc& pin = d.inputs[i];
            const int row = RowOfInput(d, i);
            const float top = rowTop(row);
            const bool linked = g.LinkIntoInput(n.id, pin.name) != nullptr;
            if (detail) {
                const std::string label = Ellipsize(font, lfs, pin.Label(), labelW - 14.0f * z);
                const ImVec2 lt = font->CalcTextSizeA(lfs, FLT_MAX, 0.0f, label.c_str());
                dl->AddText(font, lfs, ImVec2(geo.min.x + 12.0f * z, top + (NodeMetrics::kRow * z - lt.y) * 0.5f), linked ? IM_COL32(236, 238, 246, 255) : IM_COL32(160, 164, 180, 255), label.c_str());
            }
            if (!linked && z >= 0.6f) {
                const ImVec2 wpos(geo.min.x + labelW, top + 3.0f * z);
                const float wwidth = geo.max.x - wpos.x - 10.0f * z;
                if (DrawInputWidget(g, n, pin, wpos, wwidth, readOnly)) out.codeChanged = true;
            }
            else if (!linked && z >= 0.35f && detail) {
                const std::string v = Ellipsize(font, lfs, ValueToText(g.GetValue(n, pin)), size.x - labelW - 14.0f * z);
                dl->AddText(font, lfs, ImVec2(geo.min.x + labelW, top + 4.0f * z), IM_COL32(140, 144, 160, 255), v.c_str());
            }
        }
        for (size_t i = 0; i < d.flowOuts.size() && d.flowOuts.size() > 1 && detail; ++i) {
            const float top = rowTop(RowOfFlowOut(d, i));
            const std::string label = Ellipsize(font, lfs, d.FlowLabel(i), size.x - 40.0f * z);
            const ImVec2 ts = font->CalcTextSizeA(lfs, FLT_MAX, 0.0f, label.c_str());
            dl->AddText(font, lfs, ImVec2(geo.max.x - ts.x - 18.0f * z, top + (NodeMetrics::kRow * z - ts.y) * 0.5f), IM_COL32(236, 238, 246, 255), label.c_str());
        }
        ImGui::PopID();

        // pins (drawn last so they sit on the edge): a ring while free, filled once wired
        const float r = 4.6f * std::max(0.75f, z);
        for (const PinRef& p : m_pins) {
            if (p.node != n.id) continue;
            const bool connected = [&] {
                for (const GraphLink& l : g.links) if ((p.output && l.from == n.id && l.fromPin == p.pin) || (!p.output && l.to == n.id && l.toPin == p.pin)) return true;
                return false;
                }();
            if (p.flow) {   // the flow arrow
                const ImVec2 a = p.pos;
                const float w = 5.0f * std::max(0.75f, z), h = 6.0f * std::max(0.75f, z);
                const ImVec2 t0(a.x - w, a.y - h), t1(a.x - w, a.y + h), t2(a.x + w, a.y);
                if (connected) dl->AddTriangleFilled(t0, t1, t2, IM_COL32(244, 245, 250, 255));
                else { dl->AddTriangleFilled(t0, t1, t2, bodyCol); dl->AddTriangle(t0, t1, t2, IM_COL32(196, 200, 214, 255), 1.5f); }
            }
            else {
                const ImU32 c = PinColor(p.type);
                const ImVec2 a = p.pos;
                if (p.type == PinType::Bool) {   // booleans are diamonds
                    const float q = r + 1.2f;
                    const ImVec2 v0(a.x - q, a.y), v1(a.x, a.y - q), v2(a.x + q, a.y), v3(a.x, a.y + q);
                    if (connected) dl->AddQuadFilled(v0, v1, v2, v3, c);
                    else { dl->AddQuadFilled(v0, v1, v2, v3, bodyCol); dl->AddQuad(v0, v1, v2, v3, c, 1.6f); }
                }
                else if (connected) dl->AddCircleFilled(a, r, c);
                else { dl->AddCircleFilled(a, r, bodyCol); dl->AddCircle(a, r, c, 0, 1.6f); }
            }
        }
    }

    bool ScriptGraphView::DrawInputWidget(ScriptGraph& g, GraphNode& n, const PinDesc& pin, const ImVec2& pos, float width, bool readOnly) {
        bool changed = false;
        const float z = m_zoom;
        ImGui::PushID(pin.name.c_str());
        ImGui::PushFont(ImGui::GetFont(), ImGui::GetFontSize() * z * 0.95f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f * z, 2.0f * z));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.0f * z);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(22, 23, 30, 255));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(40, 43, 56, 255));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(48, 52, 68, 255));
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(222, 225, 236, 255));
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(22, 23, 30, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(40, 43, 56, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(48, 52, 68, 255));
        ImGui::SetCursorScreenPos(pos);
        ImGui::SetNextItemWidth(std::max(20.0f, width));
        if (readOnly) ImGui::BeginDisabled();

        const std::string key = std::to_string(n.id) + "." + pin.name;
        json value = g.GetValue(n, pin);
        auto commit = [&](json v) { RecordEdit(g, key); g.SetValue(n.id, pin.name, std::move(v)); changed = true; };

        if (!pin.choices.empty()) {
            const std::string cur = value.is_string() ? value.get<std::string>() : pin.choices.front();
            if (ImGui::BeginCombo("##v", cur.c_str())) {
                for (const std::string& c : pin.choices) if (ImGui::Selectable(c.c_str(), c == cur)) commit(c);
                ImGui::EndCombo();
            }
        }
        else if (!pin.suggest.empty()) {   // a name picked from a list (or typed)
            std::string cur = value.is_string() ? value.get<std::string>() : ValueToText(value);
            if (cur.empty()) cur = "(pick)";
            if (ImGui::Button((cur + "##pick").c_str(), ImVec2(std::max(20.0f, width), 0.0f))) {
                m_pickNode = n.id; m_pickPin = pin.name; m_openPick = true;
                m_pickItems.clear();
                if (pin.suggest == "vars") m_pickItems = g.VariablesInReach(n.id);
                else { m_pickItems = m_actions; m_pickItems.push_back(""); for (const std::string& k : m_keys) m_pickItems.push_back(k); }
            }
        }
        else if (pin.rawText) {
            std::string text = value.is_string() ? value.get<std::string>() : IsExprValue(value) ? value["expr"].get<std::string>() : "";
            if (InputStd("##v", text, 0)) commit(text);
        }
        else switch (pin.type) {
        case PinType::Bool: { bool b = value.is_boolean() && value.get<bool>(); if (ImGui::Checkbox("##v", &b)) commit(b); break; }
        case PinType::Int: { int v = value.is_number() ? static_cast<int>(value.get<double>()) : 0; if (ImGui::DragInt("##v", &v, 0.2f)) commit(v); break; }
        case PinType::Float: { float v = value.is_number() ? value.get<float>() : 0.0f; if (ImGui::DragFloat("##v", &v, 0.02f, 0.0f, 0.0f, "%.3g")) commit(static_cast<double>(v)); break; }
        case PinType::String: { std::string s = value.is_string() ? value.get<std::string>() : ""; if (InputStd("##v", s, 0)) commit(s); break; }
        case PinType::Vector2: {
            float v[2] = { 0, 0 };
            if (value.is_array() && value.size() == 2) { v[0] = value[0].get<float>(); v[1] = value[1].get<float>(); }
            if (ImGui::DragFloat2("##v", v, 0.02f, 0.0f, 0.0f, "%.3g")) commit(json::array({ static_cast<double>(v[0]), static_cast<double>(v[1]) }));
            break;
        }
        default: {   // Any / Entity: C# text. Numbers, true / false, "text" and names all work.
            std::string text = ValueToText(value);
            const char* hint = pin.type == PinType::Entity ? "this object" : (n.type == "Var.Declare" ? "(none)" : "value or code");
            if (InputStd("##v", text, 0, hint)) commit(TextToValue(text));
            break;
        }
        }
        if (readOnly) ImGui::EndDisabled();
        ImGui::PopStyleColor(7);
        ImGui::PopStyleVar(3);
        ImGui::PopFont();
        ImGui::PopID();
        return changed;
    }

    // ============================================================================================================
    //  Editing operations
    // ============================================================================================================
    bool ScriptGraphView::ConnectSmart(ScriptGraph& g, const PinRef& a, const PinRef& b, std::string* why) {
        const PinRef& from = a.output ? a : b;
        const PinRef& to = a.output ? b : a;
        if (from.flow && to.flow) {
            std::string reason;
            if (!g.CanConnect(from.node, from.pin, to.node, to.pin, &reason)) { if (why) *why = reason; return false; }
            // a stack has one block after another: whatever was there is pushed down behind the new block
            std::vector<GraphLink> before;
            for (const GraphLink& l : g.links) if (l.from == from.node && l.fromPin == from.pin && l.toPin == kFlowInPin) before.push_back(l);
            std::vector<GraphLink> above;
            for (const GraphLink& l : g.links) if (l.to == to.node && l.toPin == kFlowInPin) above.push_back(l);
            for (const GraphLink& l : above) g.RemoveLink(l);
            for (const GraphLink& l : before) g.RemoveLink(l);
            g.Connect(from.node, from.pin, to.node, to.pin);
            const GraphNode* nn = g.Find(to.node);
            const bool canTake = nn && nn->desc && std::find(nn->desc->flowOuts.begin(), nn->desc->flowOuts.end(), kNext) != nn->desc->flowOuts.end() && !g.LinkFromFlowOut(to.node, kNext);
            for (const GraphLink& l : before)
                if (l.to != to.node && canTake) g.Connect(to.node, kNext, l.to, kFlowInPin);
            return true;
        }
        return g.Connect(from.node, from.pin, to.node, to.pin, why);
    }

    void ScriptGraphView::DeleteNodes(ScriptGraph& g, const std::set<int>& ids) {
        // the values that only the deleted blocks used go with them
        std::set<int> all = ids;
        std::vector<int> stack(ids.begin(), ids.end());
        while (!stack.empty()) {
            const int id = stack.back(); stack.pop_back();
            const GraphNode* n = g.Find(id);
            if (!n || !n->desc) continue;
            for (const PinDesc& pin : n->desc->inputs)
                if (const GraphLink* l = g.LinkIntoInput(id, pin.name)) {
                    const GraphNode* p = g.Find(l->from);
                    if (p && p->desc && p->desc->kind == NodeKind::Value && g.ConsumerCount(p->id) == 1 && all.insert(p->id).second) stack.push_back(p->id);
                }
        }
        for (const int id : ids) {
            const GraphNode* n = g.Find(id);
            if (!n || !n->desc) continue;
            // join the neighbours up again: A -> N -> B becomes A -> B
            if (!n->desc->IsHat() && n->desc->flowIn && n->desc->kind != NodeKind::Value) {
                std::vector<GraphLink> in;
                for (const GraphLink& l : g.links) if (l.to == id && l.toPin == kFlowInPin) in.push_back(l);
                const std::vector<int> next = g.FlowTargets(id, kNext);
                if (in.size() == 1 && next.size() == 1 && !ids.count(next[0])) {
                    const GraphLink first = in[0];
                    const int after = next[0];
                    g.RemoveNode(id);
                    g.Connect(first.from, first.fromPin, after, kFlowInPin);
                    continue;
                }
            }
            g.RemoveNode(id);
        }
        for (const int id : all) if (!ids.count(id)) g.RemoveNode(id);
        SetSelection({});
    }

    void ScriptGraphView::DuplicateSelection(ScriptGraph& g) {
        std::map<int, int> map;
        std::set<int> sel = m_sel;
        for (const int id : sel) {
            const GraphNode* n = g.Find(id);
            if (!n || !n->desc || n->desc->IsHat()) continue;
            const int copy = g.AddNode(n->type, n->x + 36.0f, n->y + 36.0f, n->config);
            if (!copy) continue;
            GraphNode* c = g.Find(copy);
            c->values = n->values; c->bare = n->bare;
            map[id] = copy;
        }
        const std::vector<GraphLink> links = g.links;
        for (const GraphLink& l : links) {
            const auto a = map.find(l.from), b = map.find(l.to);
            if (a != map.end() && b != map.end()) g.Connect(a->second, l.fromPin, b->second, l.toPin);
        }
        std::set<int> now;
        for (const auto& [from, to] : map) now.insert(to);
        if (!now.empty()) SetSelection(now);
    }

    void ScriptGraphView::TrySnap(ScriptGraph& g, int node, Result& out) {
        GraphNode* n = g.Find(node);
        if (!n || !n->desc || n->desc->IsHat() || n->desc->kind == NodeKind::Value) return;
        const NodeDesc& d = *n->desc;
        const float z = std::max(0.7f, m_zoom);
        const float snap = 110.0f * z;
        std::set<int> moving;
        for (const auto& [id, origin] : m_dragOrigins) moving.insert(id);
        auto shiftAll = [&](float dx, float dy) { for (const int id : moving) if (GraphNode* m = g.Find(id)) { m->x += dx; m->y += dy; } };
        const float headMid = NodeMetrics::kHeader * 0.5f;

        // after a block: my arrow (left) a little to the right of a free arrow of another block
        if (d.flowIn && !g.LinkIntoInput(node, kFlowInPin)) {
            const ImVec2 mine = ToScreen(n->x, n->y + headMid);
            const PinRef* best = nullptr;
            float bestD = snap;
            for (const PinRef& p : m_pins) {
                if (!p.flow || !p.output || moving.count(p.node) || g.HasLinkTouching(p.node, p.pin)) continue;
                const float dist = std::hypot(p.pos.x + NodeMetrics::kGapX * z - mine.x, p.pos.y - mine.y);
                if (dist < bestD && g.CanConnect(p.node, p.pin, node, kFlowInPin)) { bestD = dist; best = &p; }
            }
            if (best) {
                RecordEdit(g, "snap" + std::to_string(node));
                g.Connect(best->node, best->pin, node, kFlowInPin);
                const ImVec2 target = ToGraph(best->pos);
                shiftAll(target.x + NodeMetrics::kGapX - n->x, target.y - headMid - n->y);
                out.codeChanged = true;
                return;
            }
        }
        // before a block: my right arrow a little to the left of the start of a free line
        if (d.flowOuts.size() == 1 && d.flowOuts[0] == kNext && !g.LinkFromFlowOut(node, kNext)) {
            const Geo geo = GeoOf(*n);
            const ImVec2 mine(geo.max.x, geo.min.y + headMid * m_zoom);
            const PinRef* best = nullptr;
            float bestD = snap;
            for (const PinRef& p : m_pins) {
                if (!p.flow || p.output || moving.count(p.node) || g.LinkIntoInput(p.node, kFlowInPin)) continue;
                const GraphNode* m = g.Find(p.node);
                if (!m || !m->desc || m->desc->IsHat()) continue;
                const float dist = std::hypot(p.pos.x - NodeMetrics::kGapX * z - mine.x, p.pos.y - mine.y);
                if (dist < bestD && g.CanConnect(node, kNext, p.node, kFlowInPin)) { bestD = dist; best = &p; }
            }
            if (best) {
                RecordEdit(g, "snap" + std::to_string(node));
                g.Connect(node, kNext, best->node, kFlowInPin);
                const ImVec2 target = ToGraph(best->pos);
                shiftAll(target.x - NodeMetrics::kGapX - NodeMetrics::kWidth - n->x, target.y - headMid - n->y);
                out.codeChanged = true;
            }
        }
    }

    void ScriptGraphView::Normalize(ScriptGraph& g) {
        bool changed = false;
        for (GraphNode& n : g.nodes) {
            if (n.type != "Flow.Return") continue;
            const GraphNode* hat = g.Find(g.OwnerHat(n.id));
            const bool wants = hat && hat->type == "Func.Define" && hat->config.value("returns", std::string("void")) != "void";
            const bool has = n.config.value("hasValue", false);
            if (hat && wants != has) { n.config["hasValue"] = wants; changed = true; }
        }
        if (changed) g.RefreshAll();
    }

    std::string ScriptGraphView::UniqueFunctionName(const ScriptGraph& g, const std::string& base) const {
        std::set<std::string> used;
        for (const FuncSig& f : g.Functions()) used.insert(f.name);
        for (const GraphNode& n : g.nodes) if (n.desc && n.desc->IsHat()) used.insert(g.MethodName(n.id));
        if (!used.count(base)) return base;
        for (int i = 2;; ++i) if (!used.count(base + std::to_string(i))) return base + std::to_string(i);
    }

    std::string ScriptGraphView::UniqueVariableName(const ScriptGraph& g, const std::string& base) const {
        std::set<std::string> used;
        for (const Variable& v : g.variables) used.insert(v.name);
        if (!used.count(base)) return base;
        for (int i = 2;; ++i) if (!used.count(base + std::to_string(i))) return base + std::to_string(i);
    }

    void ScriptGraphView::RenameFunction(ScriptGraph& g, int hat, const std::string& newName) {
        GraphNode* h = g.Find(hat);
        if (!h) return;
        const std::string old = h->config.value("name", std::string());
        h->config["name"] = newName;
        for (GraphNode& n : g.nodes)
            if ((n.type == "Call.Do" || n.type == "Call.Value") && n.config.value("target", std::string()) == old) n.config["target"] = newName;
        g.RefreshAll();
    }

    // ============================================================================================================
    //  Toolbar, palette, picker
    // ============================================================================================================
    void ScriptGraphView::DrawToolbar(ScriptGraph& g, Result& out, bool readOnly) {
        if (!CanUndo() || readOnly) ImGui::BeginDisabled();
        if (ImGui::Button("Undo")) Undo(g, out);
        if (!CanUndo() || readOnly) ImGui::EndDisabled();
        ImGui::SameLine();
        if (!CanRedo() || readOnly) ImGui::BeginDisabled();
        if (ImGui::Button("Redo")) Redo(g, out);
        if (!CanRedo() || readOnly) ImGui::EndDisabled();
        ImGui::SameLine();
        if (readOnly) ImGui::BeginDisabled();
        if (ImGui::Button("+ Node")) { m_paletteFrom = PinRef{}; m_paletteAt = ImGui::GetCursorScreenPos() + ImVec2(0, ImGui::GetFrameHeight()); m_openPalette = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add a node (or right-click empty space).");
        ImGui::SameLine();
        if (ImGui::Button("Arrange")) { RecordEdit(g, "arrange"); g.AutoLayout(); m_fitPending = true; out.layoutChanged = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Give every method its own framed block, with its blocks in a straight line.");
        if (readOnly) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Fit")) FitView(g);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show everything (F).");
        ImGui::SameLine();
        ImGui::TextDisabled("%.0f%%", m_zoom * 100.0f);
        ImGui::SameLine();
        if (ImGui::Button(m_showSide ? "Hide panel" : "Panel")) m_showSide = !m_showSide;
        ImGui::SameLine();
        if (!m_status.empty() && ImGui::GetTime() < m_statusUntil) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.4f, 1.0f), "%s", m_status.c_str());
        else ImGui::TextDisabled("Drag a block next to a free arrow to join it. Alt+drag takes it out. Right-click: add.");
    }

    void ScriptGraphView::BuildPalette(const ScriptGraph& g) {
        m_palette.clear();
        auto push = [&](std::string label, std::string category, std::string doc, std::string type, json config = json::object()) {
            PaletteItem it;
            it.label = std::move(label); it.category = std::move(category); it.doc = std::move(doc); it.type = std::move(type); it.config = std::move(config);
            it.search = Lower(it.label + " " + it.category);
            it.labelLower = Lower(it.label); it.categoryLower = Lower(it.category); it.docLower = Lower(it.doc);
            it.key = it.type + it.config.dump();
            m_palette.push_back(std::move(it));
            };
        std::set<std::string> haveEvents;
        for (const GraphNode& n : g.nodes) if (n.desc && n.desc->IsHat()) haveEvents.insert(n.type);
        for (const NodeDesc* d : AllNodeDescPtrs()) {
            if (d->type == "Func.Define" || d->type == "Call.Do" || d->type == "Call.Value") continue;
            if (d->type.rfind("Event.", 0) == 0) { if (!haveEvents.count(d->type)) push(d->title, "Events", d->doc, d->type); continue; }
            push(d->title, d->category, d->doc, d->type);
        }
        push("New function", "Functions", "Your own method with inputs and an output. Call it from any event or function.", "Func.Define");
        for (const FuncSig& f : g.Functions()) {
            std::string sig = f.returns + " " + f.name + "(";
            for (size_t i = 0; i < f.params.size(); ++i) sig += (i ? ", " : "") + f.params[i].type + " " + f.params[i].name;
            sig += ")";
            push("Call " + f.name, "Functions", sig, f.returns == "void" ? "Call.Do" : "Call.Value", json{ { "target", f.name } });
        }
    }

    namespace {
        // Can a wire dragged from `from` end in a node of this type?
        bool PaletteFits(const ScriptGraph& g, const std::string& type, const json& config, const ScriptGraphView::Result*, bool fromOutput, bool fromFlow, PinType fromType) {
            GraphNode probe;
            probe.type = type;
            probe.config = config;
            ScriptGraph tmp;
            (void)g;
            const int id = tmp.AddNode(type, 0, 0, config);
            const GraphNode* n = tmp.Find(id);
            if (!n || !n->desc) return false;
            const NodeDesc& d = *n->desc;
            if (fromOutput) {   // need an input on the new node
                if (fromFlow) return d.flowIn;
                for (const PinDesc& p : d.inputs) if (PinAccepts(fromType, p) && p.choices.empty() && !(p.rawText && !p.acceptsAny)) return true;
                return false;
            }
            if (fromFlow) return !d.flowOuts.empty();
            for (const PinDesc& p : d.outputs) if (PinTypesCompatible(p.type, fromType)) return true;
            return false;
        }
    }

    int ScriptGraphView::AddFromPalette(ScriptGraph& g, int index, const ImVec2& at) {
        if (index < 0 || index >= static_cast<int>(m_palette.size())) return 0;
        const PaletteItem& it = m_palette[static_cast<size_t>(index)];
        json config = it.config;
        if (it.type == "Func.Define") config = MakeFuncConfig(UniqueFunctionName(g, "MyFunction"), "void", {});
        const ImVec2 p = ToGraph(at);
        const int id = g.AddNode(it.type, p.x, p.y, config);
        if (!id) return 0;
        SetSelection({ id });
        // plug it into the wire that was dropped here
        if (m_paletteFrom.Valid()) {
            const GraphNode* n = g.Find(id);
            const NodeDesc& d = *n->desc;
            const PinRef from = m_paletteFrom;
            if (from.output) {
                PinRef to; to.node = id; to.output = false;
                if (from.flow) { if (d.flowIn) { to.pin = kFlowInPin; to.flow = true; } }
                else for (const PinDesc& pin : d.inputs) if (PinAccepts(from.type, pin) && pin.choices.empty() && !(pin.rawText && !pin.acceptsAny)) { to.pin = pin.name; to.type = pin.type; break; }
                if (!to.pin.empty()) { std::string why; ConnectSmart(g, from, to, &why); }
            }
            else {
                PinRef source; source.node = id; source.output = true;
                if (from.flow) { if (!d.flowOuts.empty()) { source.pin = d.flowOuts.back() == kNext ? kNext : d.flowOuts[0]; source.flow = true; } }
                else if (!d.outputs.empty()) { source.pin = d.outputs[0].name; source.type = d.outputs[0].type; }
                if (!source.pin.empty()) { std::string why; ConnectSmart(g, source, from, &why); }
            }
        }
        return id;
    }

    // ---- search: ranked, forgiving ("adv" finds AddVelocity), with the matched letters marked ----
    namespace {
        bool WordStart(const std::string& label, size_t i) {
            if (i == 0) return true;
            const char prev = label[i - 1], cur = label[i];
            return prev == ' ' || prev == '_' || (std::islower(static_cast<unsigned char>(prev)) && std::isupper(static_cast<unsigned char>(cur)));
        }

        // -1: does not match. Higher is better.
        int ScoreToken(const std::string& tok, const std::string& lower, const std::string& label, std::vector<int>* marks) {
            if (tok.empty()) return 0;
            if (lower == tok) { if (marks) for (size_t i = 0; i < tok.size(); ++i) marks->push_back(static_cast<int>(i)); return 1000; }
            const size_t at = lower.find(tok);
            if (at != std::string::npos) {
                size_t best = at;
                for (size_t k = lower.find(tok); k != std::string::npos; k = lower.find(tok, k + 1)) if (WordStart(label, k)) { best = k; break; }
                if (marks) for (size_t i = 0; i < tok.size(); ++i) marks->push_back(static_cast<int>(best + i));
                return best == 0 ? 800 - static_cast<int>(label.size() - tok.size()) : (WordStart(label, best) ? 600 : 400) - static_cast<int>(best);
            }
            // letters in order ("adv" in addvelocity), best when they start words
            size_t li = 0;
            int score = 100, run = 0;
            std::vector<int> found;
            for (const char c : tok) {
                bool hit = false;
                for (; li < lower.size(); ++li) if (lower[li] == c) { hit = true; break; }
                if (!hit) return -1;
                if (!found.empty() && found.back() + 1 == static_cast<int>(li)) { ++run; score += 8 * run; }
                else run = 0;
                if (WordStart(label, li)) score += 25;
                found.push_back(static_cast<int>(li));
                ++li;
            }
            if (marks) for (const int f : found) marks->push_back(f);
            return score;
        }
    }

    void ScriptGraphView::RunPaletteSearch(const ScriptGraph& g) {
        (void)g;
        m_palHits.clear();
        std::string q = Lower(m_search);
        std::vector<std::string> tokens;
        {
            size_t at = 0;
            while (at < q.size()) {
                while (at < q.size() && q[at] == ' ') ++at;
                size_t e = at;
                while (e < q.size() && q[e] != ' ') ++e;
                if (e > at) tokens.push_back(q.substr(at, e - at));
                at = e;
            }
        }
        auto fits = [&](const PaletteItem& it) {
            return !m_paletteFrom.Valid() || PaletteFits(g, it.type, it.config, nullptr, m_paletteFrom.output, m_paletteFrom.flow, m_paletteFrom.type);
            };
        if (tokens.empty()) {   // nothing typed: what you used last, then everything by group
            for (const std::string& key : m_recent)
                for (size_t i = 0; i < m_palette.size(); ++i)
                    if (m_palette[i].key == key && fits(m_palette[i])) { PaletteHit h; h.item = static_cast<int>(i); h.score = 100000; m_palHits.push_back(h); }
            const size_t recent = m_palHits.size();
            const auto& cats = NodeCategories();
            for (const std::string& c : cats)
                for (size_t i = 0; i < m_palette.size(); ++i)
                    if (m_palette[i].category == c && fits(m_palette[i])) { PaletteHit h; h.item = static_cast<int>(i); m_palHits.push_back(h); }
            for (size_t i = 0; i < m_palette.size(); ++i) {   // categories that are not in the list
                if (std::find(cats.begin(), cats.end(), m_palette[i].category) != cats.end() || !fits(m_palette[i])) continue;
                PaletteHit h; h.item = static_cast<int>(i); m_palHits.push_back(h);
            }
            m_palRecentCount = static_cast<int>(recent);
            return;
        }
        m_palRecentCount = 0;
        for (size_t i = 0; i < m_palette.size(); ++i) {
            const PaletteItem& it = m_palette[i];
            if (!fits(it)) continue;
            PaletteHit h;
            h.item = static_cast<int>(i);
            int total = 0;
            bool ok = true;
            for (const std::string& t : tokens) {
                std::vector<int> marks;
                int sc = ScoreToken(t, it.labelLower, it.label, &marks);
                if (sc >= 0) { h.marks.insert(h.marks.end(), marks.begin(), marks.end()); total += sc; continue; }
                sc = ScoreToken(t, it.categoryLower, it.category, nullptr);
                if (sc >= 0) { total += sc / 4; continue; }
                if (t.size() >= 3 && it.docLower.find(t) != std::string::npos) { total += 20; continue; }
                ok = false;
                break;
            }
            if (!ok) continue;
            for (size_t r = 0; r < m_recent.size(); ++r) if (m_recent[r] == it.key) total += 60 - static_cast<int>(r) * 5;
            h.score = total;
            m_palHits.push_back(std::move(h));
        }
        std::stable_sort(m_palHits.begin(), m_palHits.end(), [&](const PaletteHit& a, const PaletteHit& b) {
            if (a.score != b.score) return a.score > b.score;
            return m_palette[static_cast<size_t>(a.item)].label.size() < m_palette[static_cast<size_t>(b.item)].label.size();
            });
    }

    int ScriptGraphView::SearchCallback(ImGuiInputTextCallbackData* data) {
        ScriptGraphView* self = static_cast<ScriptGraphView*>(data->UserData);
        if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
            const int last = static_cast<int>(self->m_palHits.size()) - 1;
            if (data->EventKey == ImGuiKey_UpArrow) self->m_palSel = std::max(0, self->m_palSel - 1);
            else if (data->EventKey == ImGuiKey_DownArrow) self->m_palSel = std::min(std::max(0, last), self->m_palSel + 1);
            self->m_palScroll = true;
        }
        else if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {   // Tab: finish the word
            if (!self->m_ghost.empty()) {
                data->DeleteChars(0, data->BufTextLen);
                data->InsertChars(0, self->m_ghost.c_str());
            }
        }
        return 0;
    }

    void ScriptGraphView::DrawPalette(ScriptGraph& g, Result& out) {
        if (m_openPalette) {
            BuildPalette(g);
            m_search[0] = 0;
            m_palQuery = "\x01";   // forces a first search
            m_palSel = 0;
            ImGui::OpenPopup("##sg_palette");
            m_openPalette = false;
            m_palettePopupAt = m_paletteAt;
        }
        const float fh = ImGui::GetFontSize();
        ImGui::SetNextWindowPos(m_palettePopupAt, ImGuiCond_Appearing);
        ImGui::SetNextWindowSize(ImVec2(fh * 27.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 12));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(28, 30, 38, 252));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 28));
        const bool open = ImGui::BeginPopup("##sg_palette");
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        if (!open) return;

        // ---- search box with a ghost completion ----
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, 9));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 9.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(18, 19, 25, 255));
        ImGui::SetNextItemWidth(-1.0f);
        const bool entered = ImGui::InputTextWithHint("##search", m_paletteFrom.Valid() ? "Search nodes that fit the wire..." : "Search nodes: try  adv  or  pressed", m_search, sizeof(m_search),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackHistory, &ScriptGraphView::SearchCallback, this);
        const ImVec2 boxMin = ImGui::GetItemRectMin();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        if (m_palQuery != m_search) { m_palQuery = m_search; RunPaletteSearch(g); m_palSel = 0; m_palScroll = true; }
        m_ghost.clear();
        const std::string typed = Lower(m_search);
        if (!typed.empty() && !m_palHits.empty()) {
            const PaletteItem& top = m_palette[static_cast<size_t>(m_palHits[static_cast<size_t>(std::min<int>(m_palSel, static_cast<int>(m_palHits.size()) - 1))].item)];
            if (top.labelLower.size() > typed.size() && top.labelLower.compare(0, typed.size(), typed) == 0) {
                m_ghost = top.label;
                const std::string rest = top.label.substr(typed.size());
                const float x = boxMin.x + 12.0f + ImGui::CalcTextSize(m_search).x;
                ImGui::GetWindowDrawList()->AddText(ImVec2(x, boxMin.y + 9.0f), IM_COL32(150, 155, 175, 150), rest.c_str());
                const char* hint = "Tab";
                const ImVec2 hs = ImGui::CalcTextSize(hint);
                const ImVec2 bmax = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRect(ImVec2(bmax.x - hs.x - 22.0f, boxMin.y + 7.0f), ImVec2(bmax.x - 10.0f, bmax.y - 7.0f), IM_COL32(255, 255, 255, 50), 5.0f);
                ImGui::GetWindowDrawList()->AddText(ImVec2(bmax.x - hs.x - 16.0f, boxMin.y + 9.0f), IM_COL32(180, 185, 205, 200), hint);
            }
        }
        ImGui::Dummy(ImVec2(0, 2));

        // ---- results ----
        int chosen = -1;
        const float rowH = fh * 1.75f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
        const float listH = m_palQuery.empty() ? fh * 17.0f : std::min(fh * 17.0f, std::max(rowH * 1.4f, static_cast<float>(m_palHits.size()) * (rowH + ImGui::GetStyle().ItemSpacing.y) + 6.0f));
        ImGui::BeginChild("##sg_palette_list", ImVec2(0, listH), ImGuiChildFlags_None);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        std::string lastCategory = "\x01";
        int shown = 0;
        for (size_t r = 0; r < m_palHits.size() && shown < 200; ++r, ++shown) {
            const PaletteHit& hit = m_palHits[r];
            const PaletteItem& it = m_palette[static_cast<size_t>(hit.item)];
            if (m_palQuery.empty()) {   // group headings while nothing is typed
                const std::string group = static_cast<int>(r) < m_palRecentCount ? "Recent" : it.category;
                if (group != lastCategory) {
                    lastCategory = group;
                    ImGui::Dummy(ImVec2(0, 4));
                    ImGui::PushStyleColor(ImGuiCol_Text, static_cast<int>(r) < m_palRecentCount ? IM_COL32(170, 175, 195, 255) : WithAlpha(CategoryColor(group), 255));
                    ImGui::TextUnformatted(group.c_str());
                    ImGui::PopStyleColor();
                }
            }
            ImGui::PushID(static_cast<int>(r));
            const bool selected = static_cast<int>(r) == m_palSel;
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x;
            if (ImGui::Selectable("##row", selected, 0, ImVec2(0, rowH))) chosen = static_cast<int>(r);
            if (ImGui::IsItemHovered() && (ImGui::GetIO().MouseDelta.x != 0.0f || ImGui::GetIO().MouseDelta.y != 0.0f)) m_palSel = static_cast<int>(r);
            if (selected && m_palScroll) { ImGui::SetScrollHereY(0.5f); m_palScroll = false; }
            ImFont* font = ImGui::GetFont();
            const float ty = p0.y + (rowH - fh) * 0.5f;
            const ImU32 cat = CategoryColor(it.category);
            dl->AddRectFilled(ImVec2(p0.x + 6.0f, p0.y + rowH * 0.5f - 4.0f), ImVec2(p0.x + 14.0f, p0.y + rowH * 0.5f + 4.0f), cat, 2.5f);
            // the category on the right, the name gets the rest
            const float catW = font->CalcTextSizeA(fh * 0.82f, FLT_MAX, 0.0f, it.category.c_str()).x;
            dl->AddText(font, fh * 0.82f, ImVec2(p0.x + w - catW - 10.0f, p0.y + (rowH - fh * 0.82f) * 0.5f), WithAlpha(cat, 200), it.category.c_str());
            const std::string label = Ellipsize(font, fh, it.label, w - catW - 52.0f);
            float x = p0.x + 24.0f;
            size_t pos = 0;
            while (pos < label.size()) {   // draw in runs so the letters you typed stand out
                const bool mark = std::find(hit.marks.begin(), hit.marks.end(), static_cast<int>(pos)) != hit.marks.end();
                size_t end = pos + 1;
                while (end < label.size() && (std::find(hit.marks.begin(), hit.marks.end(), static_cast<int>(end)) != hit.marks.end()) == mark) ++end;
                const std::string run = label.substr(pos, end - pos);
                dl->AddText(font, fh, ImVec2(x, ty), mark ? IM_COL32(255, 214, 120, 255) : IM_COL32(226, 229, 240, 255), run.c_str());
                x += font->CalcTextSizeA(fh, FLT_MAX, 0.0f, run.c_str()).x;
                pos = end;
            }
            ImGui::PopID();
        }
        if (m_palHits.empty()) { ImGui::Dummy(ImVec2(0, 10)); ImGui::TextDisabled("Nothing matches \"%s\".", m_search); }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        // ---- what the selected node does ----
        if (!m_palHits.empty()) {
            const PaletteItem& it = m_palette[static_cast<size_t>(m_palHits[static_cast<size_t>(std::min<int>(m_palSel, static_cast<int>(m_palHits.size()) - 1))].item)];
            ImGui::Separator();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + fh * 26.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(170, 175, 195, 255));
            ImGui::TextUnformatted(it.doc.empty() ? "No description." : it.doc.c_str());
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
        }
        ImGui::TextDisabled("Up/Down  Enter: add  Tab: complete");

        if (entered && !m_palHits.empty()) chosen = std::min<int>(m_palSel, static_cast<int>(m_palHits.size()) - 1);
        if (chosen >= 0 && chosen < static_cast<int>(m_palHits.size())) {
            const int index = m_palHits[static_cast<size_t>(chosen)].item;
            const std::string key = m_palette[static_cast<size_t>(index)].key;
            RecordEdit(g, "add");
            if (AddFromPalette(g, index, m_palettePopupAt)) out.codeChanged = true;
            m_recent.erase(std::remove(m_recent.begin(), m_recent.end(), key), m_recent.end());
            m_recent.insert(m_recent.begin(), key);
            if (m_recent.size() > 8) m_recent.pop_back();
            m_paletteFrom = PinRef{};
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void ScriptGraphView::DrawPicker(ScriptGraph& g, Result& out) {
        if (m_openPick) { ImGui::OpenPopup("##sg_pick"); m_openPick = false; }
        if (!ImGui::BeginPopup("##sg_pick")) return;
        static std::string custom;
        auto apply = [&](const std::string& v) {
            if (g.Find(m_pickNode)) { RecordEdit(g, "pick"); g.SetValue(m_pickNode, m_pickPin, v); out.codeChanged = true; }
            ImGui::CloseCurrentPopup();
            };
        if (ImGui::IsWindowAppearing()) custom.clear();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0f);
        if (InputStd("##custom", custom, ImGuiInputTextFlags_EnterReturnsTrue, "type a name")) { if (!custom.empty()) apply(custom); }
        ImGui::BeginChild("##sg_pick_list", ImVec2(ImGui::GetFontSize() * 12.0f, ImGui::GetFontSize() * 14.0f));
        bool firstAction = true, firstKey = true;
        if (m_pickItems.empty()) ImGui::TextDisabled("Nothing to pick: type a name above.");
        for (const std::string& v : m_pickItems) {
            if (v.empty()) { ImGui::Separator(); ImGui::TextDisabled("Keys and mouse"); firstKey = false; continue; }
            if (firstAction && !m_actions.empty() && v == m_actions.front()) { ImGui::TextDisabled("Input actions"); firstAction = false; }
            (void)firstKey;
            if (ImGui::Selectable(v.c_str())) apply(v);
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }

    // ============================================================================================================
    //  Side panel: node, variables, functions, problems
    // ============================================================================================================
    void ScriptGraphView::DrawSidePanel(ScriptGraph& g, const std::vector<Diagnostic>& diags, Result& out, bool readOnly) {
        if (readOnly) ImGui::BeginDisabled();
        int errors = 0, warnings = 0;
        for (const Diagnostic& d : diags) (d.severity == Diagnostic::Severity::Error ? errors : warnings)++;
        const std::string problems = "Problems" + (errors + warnings ? " (" + std::to_string(errors + warnings) + ")" : std::string()) + "###tabProblems";
        if (ImGui::BeginTabBar("##sg_tabs")) {
            if (ImGui::BeginTabItem("Node###tabNode")) {
                DrawNodeInspector(g, out);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Variables###tabVars")) {
                DrawVariables(g, out);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Functions###tabFuncs")) {
                DrawFunctions(g, out);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(problems.c_str())) {
                if (diags.empty()) ImGui::TextDisabled("No problems.");
                for (size_t i = 0; i < diags.size(); ++i) {
                    const Diagnostic& d = diags[i];
                    const bool err = d.severity == Diagnostic::Severity::Error;
                    ImGui::PushStyleColor(ImGuiCol_Text, err ? ImVec4(1, 0.5f, 0.45f, 1) : ImVec4(1, 0.85f, 0.4f, 1));
                    ImGui::PushTextWrapPos();
                    const bool clicked = ImGui::Selectable((std::string(err ? "Error: " : "Warning: ") + d.message + "##d" + std::to_string(i)).c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::PopStyleColor();
                    if (clicked && d.node) Select(d.node, true, &g);
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        if (readOnly) ImGui::EndDisabled();
    }

    void ScriptGraphView::DrawNodeInspector(ScriptGraph& g, Result& out) {
        if (m_sel.size() != 1) {
            if (m_sel.empty()) ImGui::TextWrapped("Click a block to see what it does and change its shape here.");
            else ImGui::TextWrapped("%zu blocks selected. Delete removes them, Ctrl+D copies them.", m_sel.size());
            return;
        }
        GraphNode* n = g.Find(*m_sel.begin());
        if (!n || !n->desc) return;
        const NodeDesc& d = *n->desc;
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(CategoryColor(d.category)));
        ImGui::TextUnformatted(d.title.c_str());
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::TextDisabled("%s", d.category.c_str());
        if (!d.doc.empty()) { ImGui::PushTextWrapPos(); ImGui::TextUnformatted(d.doc.c_str()); ImGui::PopTextWrapPos(); }
        if (const auto p = m_problem.find(n->id); p != m_problem.end()) {
            ImGui::PushTextWrapPos();
            ImGui::TextColored(m_problemIsError[n->id] ? ImVec4(1, 0.5f, 0.45f, 1) : ImVec4(1, 0.85f, 0.4f, 1), "%s", p->second.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::Separator();
        const std::string key = "inspect" + std::to_string(n->id);

        if (n->type == "Func.Define") {
            std::string name = n->config.value("name", std::string());
            ImGui::TextUnformatted("Name");
            ImGui::SetNextItemWidth(-1.0f);
            if (InputStd("##fname", name)) { RecordEdit(g, key + "name"); RenameFunction(g, n->id, name); out.codeChanged = true; }

            std::string returns = n->config.value("returns", std::string("void"));
            ImGui::TextUnformatted("Gives back");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 3.0f);
            if (InputStd("##fret", returns)) { RecordEdit(g, key + "ret"); n->config["returns"] = returns.empty() ? "void" : returns; g.RefreshAll(); out.codeChanged = true; }
            ImGui::SameLine();
            if (ImGui::Button("v##retpick")) ImGui::OpenPopup("##rettypes");
            if (ImGui::BeginPopup("##rettypes")) {
                if (ImGui::Selectable("void (nothing)")) { RecordEdit(g, key + "ret"); n->config["returns"] = "void"; g.RefreshAll(); out.codeChanged = true; }
                for (const char* t : kTypeChoices) if (ImGui::Selectable(t)) { RecordEdit(g, key + "ret"); n->config["returns"] = t; g.RefreshAll(); out.codeChanged = true; }
                ImGui::EndPopup();
            }

            ImGui::Spacing();
            ImGui::TextUnformatted("Inputs (parameters)");
            json& params = n->config["params"];
            if (!params.is_array()) params = json::array();
            int removeAt = -1;
            for (size_t i = 0; i < params.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                json& p = params[i];
                std::string pn = p.value("name", std::string()), pt = p.value("type", std::string("float")), pd = p.value("default", std::string());
                const float w = ImGui::GetContentRegionAvail().x;
                ImGui::SetNextItemWidth(w * 0.34f);
                bool ch = InputStd("##pn", pn, 0, "name");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(w * 0.28f);
                ch |= InputStd("##pt", pt, 0, "type");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(w * 0.22f);
                ch |= InputStd("##pd", pd, 0, "= default");
                ImGui::SameLine();
                if (ImGui::SmallButton("x")) removeAt = static_cast<int>(i);
                if (ch) { RecordEdit(g, key + "param" + std::to_string(i)); p["name"] = pn; p["type"] = pt; if (pd.empty()) p.erase("default"); else p["default"] = pd; g.RefreshAll(); out.codeChanged = true; }
                ImGui::PopID();
            }
            if (removeAt >= 0) { RecordEdit(g, key + "rmparam"); params.erase(static_cast<size_t>(removeAt)); g.RefreshAll(); out.codeChanged = true; }
            if (ImGui::Button("+ Add input")) {
                RecordEdit(g, key + "addparam");
                std::set<std::string> used;
                for (const json& p : params) used.insert(p.value("name", std::string()));
                std::string nm = "value";
                for (int i = 2; used.count(nm); ++i) nm = "value" + std::to_string(i);
                params.push_back(json{ { "name", nm },{ "type", "float" } });
                g.RefreshAll();
                out.codeChanged = true;
            }
            ImGui::Spacing();
            ImGui::TextDisabled("Inside the function use Get (or drag from the input's dot) to read an input.");
        }
        else if (n->type == "Flow.Switch") {
            json& cases = n->config["cases"];
            if (!cases.is_array()) cases = json::array();
            ImGui::TextUnformatted("Cases (labels separated by commas)");
            int removeAt = -1;
            for (size_t i = 0; i < cases.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                std::string text;
                for (const json& l : cases[i]) text += (text.empty() ? "" : ", ") + l.get<std::string>();
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 2.0f);
                if (InputStd("##case", text, 0, "1, 2  or  default")) {
                    RecordEdit(g, key + "case" + std::to_string(i));
                    json labels = json::array();
                    size_t at = 0;
                    while (at <= text.size()) {
                        const size_t c = text.find(',', at);
                        const std::string part = Cs::Trim(text.substr(at, c == std::string::npos ? std::string::npos : c - at));
                        if (!part.empty()) labels.push_back(part);
                        if (c == std::string::npos) break;
                        at = c + 1;
                    }
                    if (labels.empty()) labels.push_back("0");
                    cases[i] = labels;
                    g.Refresh(n->id);
                    out.codeChanged = true;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("x")) removeAt = static_cast<int>(i);
                ImGui::PopID();
            }
            if (removeAt >= 0) { RecordEdit(g, key + "rmcase"); cases.erase(static_cast<size_t>(removeAt)); g.RefreshAll(); out.codeChanged = true; }
            if (ImGui::Button("+ Case")) { RecordEdit(g, key + "addcase"); cases.push_back(json::array({ std::to_string(cases.size() + 1) })); g.Refresh(n->id); out.codeChanged = true; }
            ImGui::SameLine();
            bool hasDefault = false;
            for (const json& c : cases) for (const json& l : c) if (l == "default") hasDefault = true;
            if (hasDefault) ImGui::BeginDisabled();
            if (ImGui::Button("+ Default")) { RecordEdit(g, key + "adddefault"); cases.push_back(json::array({ "default" })); g.Refresh(n->id); out.codeChanged = true; }
            if (hasDefault) ImGui::EndDisabled();
            ImGui::Spacing();
            ImGui::TextDisabled("End each case with a Break (or Return) block.");
        }
        else if (!FindNodeDesc(n->type)->variadic.empty()) {
            const NodeDesc& base = *FindNodeDesc(n->type);
            int count = std::max(base.variadicMin, n->config.value("count", base.variadicMin));
            ImGui::Text("Number of %s", base.variadic.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("-") && count > base.variadicMin) { RecordEdit(g, key + "count"); n->config["count"] = count - 1; g.RefreshAll(); out.codeChanged = true; }
            ImGui::SameLine(); ImGui::Text("%d", count); ImGui::SameLine();
            if (ImGui::SmallButton("+")) { RecordEdit(g, key + "count"); n->config["count"] = count + 1; g.RefreshAll(); out.codeChanged = true; }
        }

        ImGui::Spacing();
        if (ImGui::Button("Delete")) { RecordEdit(g, key + "delete"); DeleteNodes(g, { n->id }); out.codeChanged = true; }
    }

    void ScriptGraphView::DrawVariables(ScriptGraph& g, Result& out) {
        ImGui::TextWrapped("Variables of the script (fields). They keep their value between frames; public ones show in the inspector.");
        int removeAt = -1;
        static const char* kMods[] = { "private", "public", "public const", "private const", "public static", "private static", "public readonly", "private readonly" };
        for (size_t i = 0; i < g.variables.size(); ++i) {
            Variable& v = g.variables[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::Separator();
            bool ch = false;
            const float w = ImGui::GetContentRegionAvail().x;
            ImGui::SetNextItemWidth(w * 0.52f);
            std::string nm = v.name, ty = v.type, ini = v.init, mods = v.mods;
            ch |= InputStd("##name", nm, 0, "name");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(w * 0.36f);
            ch |= InputStd("##type", ty, 0, "type");
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) removeAt = static_cast<int>(i);
            ImGui::SetNextItemWidth(w * 0.52f);
            ch |= InputStd("##init", ini, 0, "= start value");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(w * 0.36f);
            if (ImGui::BeginCombo("##mods", mods.c_str())) {
                for (const char* m : kMods) if (ImGui::Selectable(m, mods == m)) { mods = m; ch = true; }
                ImGui::EndCombo();
            }
            if (ch) { RecordEdit(g, "var" + std::to_string(i)); v.name = nm; v.type = ty; v.init = ini; v.mods = mods; out.codeChanged = true; }
            ImGui::PopID();
        }
        if (removeAt >= 0) { RecordEdit(g, "rmvar"); g.variables.erase(g.variables.begin() + removeAt); out.codeChanged = true; }
        ImGui::Separator();
        if (ImGui::Button("+ Add variable")) {
            RecordEdit(g, "addvar");
            Variable v; v.name = UniqueVariableName(g, "value"); v.type = "float"; v.init = "0f"; v.mods = "private";
            g.variables.push_back(std::move(v));
            out.codeChanged = true;
        }
        if (g.variables.empty()) ImGui::TextDisabled("None yet. Use Declare for a variable that only lives inside one method.");
        else ImGui::TextDisabled("A name changed here is not renamed where Get / Set use it.");
    }

    void ScriptGraphView::DrawFunctions(ScriptGraph& g, Result& out) {
        ImGui::TextWrapped("Your methods. Each is a block with a round top on the canvas; call it with Call blocks.");
        ImGui::Spacing();
        for (const int hat : g.Hats()) {
            const GraphNode* n = g.Find(hat);
            ImGui::PushID(hat);
            const std::string sig = g.Signature(hat);
            if (ImGui::Selectable(sig.c_str(), m_sel.count(hat) != 0)) Select(hat, true, &g);
            ImGui::PopID();
            (void)n;
        }
        for (const FuncSig& f : g.externalFuncs) ImGui::TextDisabled("%s %s(...)   (code only)", f.returns.c_str(), f.name.c_str());
        ImGui::Spacing();
        if (ImGui::Button("+ New function")) {
            RecordEdit(g, "newfunc");
            const ImVec2 c = ToGraph(m_origin + m_size * 0.5f);
            const int id = g.AddNode("Func.Define", c.x, c.y, MakeFuncConfig(UniqueFunctionName(g, "MyFunction"), "void", {}));
            Select(id, true, &g);
            out.codeChanged = true;
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Shapes you can make: no input / no output, inputs only, output only, inputs and an output.");
    }

} // namespace Sage