#pragma once

#include "Application.h"
#include "Layer.h"

#include "imgui.h"

// Frame time overlay (top-left). F3 toggles it.
class StatsOverlayLayer : public Layer {
public:
    StatsOverlayLayer() : Layer("StatsOverlay") {}

    void OnUpdate(float dt) override {
        m_frameMs[m_offset] = dt * 1000.0f;
        m_offset = (m_offset + 1) % kHistory;

        if (GetApp().GetInput().IsKeyPressed(SDL_SCANCODE_F3)) m_visible = !m_visible;
    }

    void OnUI() override {
        if (!m_visible || !ImGui::GetCurrentContext()) return;

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 10.0f, viewport->WorkPos.y + 10.0f));
        ImGui::SetNextWindowBgAlpha(0.65f);

        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                       ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##FrameStats", nullptr, flags)) {
            RHI::Device& device = GetApp().GetDevice();
            const FrameTime& t = GetApp().GetTime();

            ImGui::Text("%s | %s", RHI::BackendName(device.GetBackend()), device.GetDeviceName());
            ImGui::Text("%.1f FPS   %.2f ms", t.fps, t.delta * 1000.0);
            ImGui::PlotLines("##frametime", m_frameMs, kHistory, m_offset, nullptr, 0.0f, 33.3f, ImVec2(260.0f, 56.0f));
            ImGui::TextDisabled("F3 hides this panel");
        }
        ImGui::End();
    }

private:
    static constexpr int kHistory = 120;
    float m_frameMs[kHistory] = {};
    int   m_offset = 0;
    bool  m_visible = false;   // F3 shows it (it used to start on top of the Hierarchy / Scripting panels)
};