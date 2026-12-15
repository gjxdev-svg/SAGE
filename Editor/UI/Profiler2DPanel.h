#pragma once

#include "Physics2D/Physics2D.h"
#include "Renderer2D/Renderer2D.h"

#include "imgui.h"

#include <cfloat>
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <vector>

// Live 2D profiler: renderer batching + culling numbers, physics cost, and rolling graphs (4 seconds at 60 fps).
// Record() once per frame after rendering, Draw() while building the UI. Tracy gets the same numbers as plots.
class Profiler2DPanel {
public:
    void Record(float frameMs, const Renderer2DStats& renderer, const Sage::PhysicsStats& physics) {
        m_frameMs[m_offset] = frameMs;
        m_drawCalls[m_offset] = static_cast<float>(renderer.drawCalls);
        m_quads[m_offset] = static_cast<float>(renderer.quads);
        m_stepMs[m_offset] = physics.stepMs;
        m_submitMs[m_offset] = renderer.submitMs;
        m_offset = (m_offset + 1) % kHistory;
        m_renderer = renderer;
        m_physics = physics;
    }

    void Draw(bool* open = nullptr) {
        ImGui::SetNextWindowPos(ImVec2(400, 20), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(380, 560), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("2D Profiler", open)) { ImGui::End(); return; }
        DrawContents();
        ImGui::End();
    }

    // Just the widgets (call between ImGui::Begin / End, e.g. from a docked editor panel).
    void DrawContents() {
        const Renderer2DStats& r = m_renderer;
        const Sage::PhysicsStats& p = m_physics;
        const float fh = ImGui::GetFontSize();
        const float frame = m_frameMs[Last()];
        const float fps = frame > 0.0f ? 1000.0f / frame : 0.0f;
        const ImU32 frameCol = frame <= 16.9f ? kGood : frame <= 33.5f ? kWarn : kBad;

        // ---- four big numbers ------------------------------------------------------------------------------------
        {
            char v0[32], s0[32], v1[32], s1[40], v2[32], s2[40], v3[32], s3[40];
            std::snprintf(v0, sizeof(v0), "%.1f ms", frame);              std::snprintf(s0, sizeof(s0), "%.0f frames per second", fps);
            std::snprintf(v1, sizeof(v1), "%u", r.drawCalls);              std::snprintf(s1, sizeof(s1), "%.0f quads per call", r.drawCalls ? float(r.quads) / float(r.drawCalls) : 0.0f);
            std::snprintf(v2, sizeof(v2), "%u", r.quads);                  std::snprintf(s2, sizeof(s2), "%u sprites hidden", r.spritesCulled);
            std::snprintf(v3, sizeof(v3), "%.2f ms", p.stepMs);            std::snprintf(s3, sizeof(s3), "%d bodies", p.bodies);
            const float avail = ImGui::GetContentRegionAvail().x, gap = 8.0f;
            const int cols = avail >= fh * 34.0f ? 4 : 2;
            const float w = (avail - gap * (cols - 1)) / cols, h = fh * 4.5f;
            struct Card { const char* title; const char* value; const char* sub; ImU32 color; };
            const Card cards[4] = { { "Frame time", v0, s0, frameCol }, { "Draw calls", v1, s1, kBlue }, { "Quads drawn", v2, s2, kBlue }, { "Physics step", v3, s3, kPurple } };
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 origin = ImGui::GetCursorScreenPos();
            for (int i = 0; i < 4; ++i) {
                const ImVec2 a(origin.x + (i % cols) * (w + gap), origin.y + (i / cols) * (h + gap)), b(a.x + w, a.y + h);
                dl->AddRectFilled(a, b, IM_COL32(30, 32, 40, 255), 6.0f);
                dl->AddRectFilled(a, ImVec2(a.x + 3.0f, b.y), cards[i].color, 6.0f, ImDrawFlags_RoundCornersLeft);
                dl->AddText(ImVec2(a.x + 12, a.y + 6), IM_COL32(135, 141, 156, 255), cards[i].title);
                dl->AddText(ImGui::GetFont(), fh * 1.45f, ImVec2(a.x + 12, a.y + 6 + fh * 1.1f), IM_COL32(236, 238, 244, 255), cards[i].value);
                dl->AddText(ImVec2(a.x + 12, b.y - fh - 5), IM_COL32(110, 116, 132, 255), cards[i].sub);
            }
            ImGui::Dummy(ImVec2(avail, (h + gap) * ((4 + cols - 1) / cols)));
        }

        PushSectionColors();
        if (ImGui::CollapsingHeader("Frame", ImGuiTreeNodeFlags_DefaultOpen)) {
            Graph("##frame", "frame time", m_frameMs, kHistory, m_offset, 40.0f, frameCol, fh * 5.0f, "ms", 16.67f, 33.33f);
            ImGui::TextDisabled("Green is 60 FPS or better. The last four seconds.");
            ImGui::Spacing();
        }

        if (ImGui::CollapsingHeader("Renderer", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Spacing();
            Row("Vertices", "%u", r.vertices);
            Row("Texture swaps", "%u", r.textureSwitches);
            Row("Tiles drawn", "%u of %u", r.tilesDrawn, r.tilesInMaps);
            Row("Text glyphs", "%u", r.glyphs);
            Row("CPU submit time", "%.3f ms", r.submitMs);
            const float usage = r.vertexCapacity ? static_cast<float>(r.vertices) / static_cast<float>(r.vertexCapacity) : 0.0f;
            char overlay[48]; std::snprintf(overlay, sizeof(overlay), "vertex buffer  %.0f%% full", usage * 100.0f);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, usage > 0.85f ? ImGui::ColorConvertU32ToFloat4(kBad) : usage > 0.6f ? ImGui::ColorConvertU32ToFloat4(kWarn) : ImGui::ColorConvertU32ToFloat4(kBlue));
            ImGui::ProgressBar(usage, ImVec2(-1, fh * 1.2f), overlay);
            ImGui::PopStyleColor();
            if (r.droppedQuads) ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "%u quads were DROPPED (the buffer is full)", r.droppedQuads);
            ImGui::Spacing();
            Graph("##draws", "draw calls", m_drawCalls, kHistory, m_offset, 0.0f, kBlue, fh * 3.2f, "");
            Graph("##quads", "quads", m_quads, kHistory, m_offset, 0.0f, kBlue, fh * 3.2f, "");
            Graph("##submit", "submit time", m_submitMs, kHistory, m_offset, 0.0f, kBlue, fh * 3.2f, "ms");
            ImGui::Spacing();
        }

        if (ImGui::CollapsingHeader("Physics (Box2D)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Spacing();
            Row("Bodies", "%d", p.bodies);
            Row("Shapes", "%d", p.shapes);
            Row("Contacts", "%d", p.contacts);
            Row("Islands", "%d", p.islands);
            ImGui::Spacing();
            Graph("##step", "physics step", m_stepMs, kHistory, m_offset, 0.0f, kPurple, fh * 3.2f, "ms");
            ImGui::Spacing();
        }
        PopSectionColors();

        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Tracy shows the same numbers as plots, plus every CPU zone.");
        ImGui::PopTextWrapPos();
    }

private:
    static constexpr ImU32 kGood = IM_COL32(86, 190, 120, 255), kWarn = IM_COL32(236, 187, 72, 255), kBad = IM_COL32(232, 92, 82, 255),
                           kBlue = IM_COL32(86, 150, 232, 255), kPurple = IM_COL32(158, 112, 222, 255);

    static void PushSectionColors() {
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.150f, 0.158f, 0.196f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.200f, 0.215f, 0.270f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.230f, 0.250f, 0.310f, 1.0f));
    }
    static void PopSectionColors() { ImGui::PopStyleColor(3); }

    // a name on the left, its number on the right
    static void Row(const char* label, const char* fmt, ...) {
        char buf[64];
        va_list args; va_start(args, fmt); std::vsnprintf(buf, sizeof(buf), fmt, args); va_end(args);
        const float x0 = ImGui::GetCursorPosX(), avail = ImGui::GetContentRegionAvail().x;
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine(x0 + avail - ImGui::CalcTextSize(buf).x);
        ImGui::TextUnformatted(buf);
    }

    // A filled line graph. `fixedMax` 0 = scale to the data. `guideA/B` draw faint horizontal lines with their value.
    static void Graph(const char* id, const char* title, const float* data, int count, int offset, float fixedMax, ImU32 color,
                      float height, const char* unit, float guideA = 0.0f, float guideB = 0.0f) {
        const float fh = ImGui::GetFontSize();
        const ImVec2 size(ImGui::GetContentRegionAvail().x, height);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton(id, size);
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), IM_COL32(24, 25, 31, 255), 5.0f);

        float maxV = fixedMax;
        if (maxV <= 0.0f) { for (int i = 0; i < count; ++i) maxV = std::max(maxV, data[i]); maxV = std::max(maxV * 1.2f, 0.001f); }
        const float top = p.y + fh * 1.3f, bottom = p.y + size.y - 4.0f;
        auto Y = [&](float v) { return bottom - std::min(v / maxV, 1.0f) * (bottom - top); };
        auto X = [&](int i) { return p.x + 4.0f + (size.x - 8.0f) * static_cast<float>(i) / static_cast<float>(count - 1); };

        for (float g : { guideA, guideB }) {
            if (g <= 0.0f || g >= maxV) continue;
            for (float x = p.x + 4.0f; x < p.x + size.x - 4.0f; x += 8.0f) dl->AddLine(ImVec2(x, Y(g)), ImVec2(x + 4.0f, Y(g)), IM_COL32(255, 255, 255, 38));
            char t[24]; std::snprintf(t, sizeof(t), "%.0f", g);
            dl->AddText(ImVec2(p.x + size.x - 6.0f - ImGui::CalcTextSize(t).x, Y(g) - fh), IM_COL32(255, 255, 255, 70), t);
        }

        const ImU32 fill = (color & 0x00FFFFFF) | (46u << 24);
        std::vector<ImVec2> line(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) line[static_cast<size_t>(i)] = ImVec2(X(i), Y(data[(offset + i) % count]));
        for (int i = 0; i + 1 < count; ++i) {
            const ImVec2 q[4] = { line[static_cast<size_t>(i)], line[static_cast<size_t>(i) + 1], ImVec2(line[static_cast<size_t>(i) + 1].x, bottom), ImVec2(line[static_cast<size_t>(i)].x, bottom) };
            dl->AddConvexPolyFilled(q, 4, fill);
        }
        dl->AddPolyline(line.data(), count, color, ImDrawFlags_None, 1.6f);

        const float latest = data[(offset + count - 1) % count];
        char cur[40]; std::snprintf(cur, sizeof(cur), latest >= 100.0f ? "%.0f %s" : "%.2f %s", latest, unit);
        dl->AddText(ImVec2(p.x + 8.0f, p.y + 4.0f), IM_COL32(135, 141, 156, 255), title);
        dl->AddText(ImVec2(p.x + size.x - 8.0f - ImGui::CalcTextSize(cur).x, p.y + 4.0f), IM_COL32(226, 229, 238, 255), cur);

        if (hovered) {   // a cursor line and the value under it
            const float t = std::clamp((ImGui::GetIO().MousePos.x - p.x - 4.0f) / (size.x - 8.0f), 0.0f, 1.0f);
            const int i = static_cast<int>(t * static_cast<float>(count - 1) + 0.5f);
            dl->AddLine(ImVec2(X(i), top), ImVec2(X(i), bottom), IM_COL32(255, 255, 255, 90));
            dl->AddCircleFilled(line[static_cast<size_t>(i)], 3.0f, color);
            ImGui::SetTooltip("%.2f %s  (%.1f s ago)", data[(offset + i) % count], unit, static_cast<float>(count - 1 - i) / 60.0f);
        }
    }

    static constexpr int kHistory = 240;
    int Last() const { return (m_offset + kHistory - 1) % kHistory; }

    float m_frameMs[kHistory] = {};
    float m_drawCalls[kHistory] = {};
    float m_quads[kHistory] = {};
    float m_stepMs[kHistory] = {};
    float m_submitMs[kHistory] = {};
    int m_offset = 0;
    Renderer2DStats m_renderer;
    Sage::PhysicsStats m_physics;
};