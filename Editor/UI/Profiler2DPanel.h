#pragma once

#include "Physics2D/Physics2D.h"
#include "Renderer2D/Renderer2D.h"

#include "imgui.h"

#include <cfloat>
#include <cstdint>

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

        if (ImGui::CollapsingHeader("Frame", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Text("%.2f ms  (%.0f FPS)", m_frameMs[Last()], m_frameMs[Last()] > 0.0f ? 1000.0f / m_frameMs[Last()] : 0.0f);
            ImGui::PlotLines("##frame", m_frameMs, kHistory, m_offset, "frame ms", 0.0f, 33.3f, ImVec2(0, 50));
        }

        if (ImGui::CollapsingHeader("Renderer", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Text("Draw calls     %u", r.drawCalls);
            ImGui::Text("Quads          %u   (%u vertices)", r.quads, r.vertices);
            ImGui::Text("Batching       %.0f quads per draw call", r.drawCalls ? static_cast<float>(r.quads) / static_cast<float>(r.drawCalls) : 0.0f);
            ImGui::Text("Texture swaps  %u", r.textureSwitches);
            ImGui::Text("Sprites culled %u", r.spritesCulled);
            ImGui::Text("Tiles drawn    %u of %u", r.tilesDrawn, r.tilesInMaps);
            ImGui::Text("Glyphs         %u", r.glyphs);
            ImGui::Text("CPU submit     %.3f ms", r.submitMs);
            const float usage = r.vertexCapacity ? static_cast<float>(r.vertices) / static_cast<float>(r.vertexCapacity) : 0.0f;
            ImGui::ProgressBar(usage, ImVec2(-1, 0), "vertex buffer");
            if (r.droppedQuads) ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "%u quads DROPPED (buffer full)", r.droppedQuads);
            ImGui::PlotLines("##draws", m_drawCalls, kHistory, m_offset, "draw calls", 0.0f, FLT_MAX, ImVec2(0, 45));
            ImGui::PlotLines("##quads", m_quads, kHistory, m_offset, "quads", 0.0f, FLT_MAX, ImVec2(0, 45));
            ImGui::PlotLines("##submit", m_submitMs, kHistory, m_offset, "submit ms", 0.0f, FLT_MAX, ImVec2(0, 45));
        }

        if (ImGui::CollapsingHeader("Physics (Box2D)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Text("Step           %.3f ms", p.stepMs);
            ImGui::Text("Bodies         %d", p.bodies);
            ImGui::Text("Shapes         %d", p.shapes);
            ImGui::Text("Contacts       %d", p.contacts);
            ImGui::Text("Islands        %d", p.islands);
            ImGui::PlotLines("##step", m_stepMs, kHistory, m_offset, "step ms", 0.0f, FLT_MAX, ImVec2(0, 45));
        }

        ImGui::TextDisabled("Tracy shows the same data as plots, plus every CPU zone.");
    }

private:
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