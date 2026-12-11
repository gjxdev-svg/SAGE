#pragma once

// Development builds only (SAGE_PLAYER_DEV): a small debug overlay on top of the running game.
//   F9   show / hide the overlay        F10  draw colliders
//   F11  pause / resume                 F12  run one frame while paused
// It shows frame statistics and the log, so script errors are visible without the editor. A release player does not
// contain any of this: it is compiled out, and Dear ImGui is not linked.

#include "Core/Log.h"
#include "Physics2D/Physics2D.h"
#include "Renderer2D/Renderer2D.h"
#include "Scripting/ScriptEngine.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <deque>
#include <mutex>
#include <string>

namespace Sage {

class DevOverlay {
public:
    DevOverlay() {
        Log::SetEntrySink([this](const LogEntry& entry) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_log.push_back(entry);
            if (m_log.size() > 400) m_log.pop_front();
            if (entry.level == LogLevel::Error) ++m_errors;
            if (entry.level == LogLevel::Error) m_showLog = true;   // a failure is worth a look right away
        });
    }
    ~DevOverlay() { Log::SetEntrySink(nullptr); }

    void Attach() {}

    bool DrawColliders() const { return m_colliders; }

    // Returns true when the key was used by the overlay.
    bool OnEvent(const SDL_Event& e, bool& paused, bool& step, ScriptGameContext&) {
        if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat) return false;
        switch (e.key.key) {
            case SDLK_F9:  m_visible = !m_visible; return true;
            case SDLK_F10: m_colliders = !m_colliders; return true;
            case SDLK_F11: paused = !paused; return true;
            case SDLK_F12: if (paused) step = true; return true;
            default: return false;
        }
    }

    void Update(float dt, const Renderer2D& renderer, const PhysicsStats& physics) {
        m_frameMs = m_frameMs * 0.9f + dt * 1000.0f * 0.1f;
        m_renderStats = renderer.GetStats();
        m_physics = physics;
    }

    void Draw(bool paused, const ScriptGameContext&) {
        if (!m_visible) return;
        ImGui::GetIO().IniFilename = nullptr;   // never write a layout file into the game folder
        ImGui::SetNextWindowPos(ImVec2(8, 8), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.8f);
        if (!ImGui::Begin("Development build", &m_visible, ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::End(); return; }
        ImGui::Text("%.1f ms  (%.0f fps)%s", m_frameMs, m_frameMs > 0.0f ? 1000.0f / m_frameMs : 0.0f, paused ? "   PAUSED" : "");
        ImGui::Text("physics: %d bodies, %d contacts, %.2f ms", m_physics.bodies, m_physics.contacts, m_physics.stepMs);
        ImGui::TextDisabled("F9 overlay   F10 colliders   F11 pause   F12 step");
        ImGui::Checkbox("Draw colliders", &m_colliders);
        ImGui::SameLine();
        ImGui::Checkbox("Log", &m_showLog);
        if (m_showLog) {
            std::lock_guard<std::mutex> lock(m_mutex);
            ImGui::BeginChild("##log", ImVec2(560, 200), true);
            for (const LogEntry& entry : m_log) {
                const ImVec4 color = entry.level == LogLevel::Error ? ImVec4(1.0f, 0.4f, 0.35f, 1) : entry.level == LogLevel::Warn ? ImVec4(1.0f, 0.8f, 0.3f, 1) : ImVec4(0.8f, 0.8f, 0.8f, 1);
                ImGui::TextColored(color, "%s", entry.text.c_str());
                if (!entry.detail.empty() && entry.level == LogLevel::Error) ImGui::TextDisabled("%s", entry.detail.c_str());
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) ImGui::SetScrollHereY(1.0f);
            ImGui::EndChild();
        }
        ImGui::End();
    }

private:
    std::mutex            m_mutex;
    std::deque<LogEntry>  m_log;
    int                   m_errors = 0;
    bool                  m_visible = true;
    bool                  m_showLog = false;
    bool                  m_colliders = false;
    float                 m_frameMs = 16.0f;
    Renderer2DStats       m_renderStats;
    PhysicsStats          m_physics;
};

}  // namespace Sage
