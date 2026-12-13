#pragma once

// Put this file in Editor/UI/ExportPanel.h
//
// File > Build Game: pick a platform, press Build. The scripts are compiled for the game (Release, or Debug for a
// development build), the scene is saved, and GameExporter packs the player and the game into the output folder.

#include "Export/GameExporter.h"
#include "UI/ActiveProject.h"
#include "UI/EditorProject.h"
#include "UI/ScriptBuild.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <vector>

#include "Core/Log.h"

namespace Sage {

class ExportPanel {
public:
    // 'beforeExport' saves the scene and the editors, so what is packed is what is on screen.
    ExportPanel(EditorProject& project, SDL_Window* window, std::function<void()> beforeExport)
        : m_project(project), m_window(window), m_beforeExport(std::move(beforeExport)) {
        RefreshPlatforms();
        ResetOutput();
        // the platform this editor runs on is the sensible first choice
#ifdef SAGE_PLAYER_PLATFORM
        for (size_t i = 0; i < m_platforms.size(); ++i) if (m_platforms[i].id == SAGE_PLAYER_PLATFORM) m_selected = int(i);
#endif
    }

    void ProjectChanged() { ResetOutput(); m_state = State::Idle; m_lines.clear(); }

    bool Busy() const { return m_state == State::Compiling || m_state == State::Packing; }

    void Draw() {
        Poll();
        std::string picked;
        if (m_folderPick.Take(picked)) std::snprintf(m_output, sizeof(m_output), "%s", picked.c_str());
        if (m_kitPick.Take(picked)) InstallKit(PathFromUtf8(picked));

        ImGui::SetWindowSize(ImVec2(560, 400), ImGuiCond_FirstUseEver);
        ImGui::TextDisabled("Packs your game with the engine's player. The editor is not included.");
        ImGui::Spacing();

        ImGui::BeginDisabled(Busy());
        const char* current = m_platforms[m_selected].label.c_str();
        if (ImGui::BeginCombo("Platform", current)) {
            for (int i = 0; i < int(m_platforms.size()); ++i) {
                const ExportPlatform& p = m_platforms[i];
                std::string label = p.label + (p.available ? "" : "   (add its player kit)");
                if (ImGui::Selectable(label.c_str(), i == m_selected, p.available ? 0 : ImGuiSelectableFlags_Disabled)) m_selected = i;
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("A platform can be built once its player kit is here. This machine's kit is made by the build;\nfor another system (Windows from a Mac) use \"Add player kit...\" with the unzipped PlayerKit-windows-x64 download.");
        ImGui::SameLine();
        if (ImGui::Button("Add player kit...")) m_kitPick.Show(m_window, std::filesystem::path());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Pick the unzipped PlayerKit-<platform> folder (from the Players GitHub Action) to build for that system.\nExample: PlayerKit-windows-x64 lets you build a Windows game from this machine.");

        ImGui::Checkbox("Development build", &m_development);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Adds a debug overlay to the game: F9 stats and log, F10 colliders, F11 pause, F12 step.\nScript errors open the log. Leave it off for the version you give to players.");

        ImGui::TextUnformatted("Output folder");
        ImGui::SetNextItemWidth(-92.0f);
        ImGui::InputText("##out", m_output, sizeof(m_output));
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) m_folderPick.Show(m_window, PathFromUtf8(m_output));

        if (!m_kitMessage.empty()) {
            if (m_kitFailed) ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.38f, 1), "%s", m_kitMessage.c_str());
            else             ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.5f, 1), "%s", m_kitMessage.c_str());
        }

        ImGui::TextDisabled("Start scene: %s", m_project.startScene.c_str());
        ImGui::TextDisabled("Name: %s", GameExporter::SafeName(GameExporter::DisplayName(m_project)).c_str());
        ImGui::EndDisabled();

        ImGui::Spacing();
        const bool can = !Busy() && m_platforms[m_selected].available && m_output[0] != 0;
        ImGui::BeginDisabled(!can);
        if (ImGui::Button(m_development ? "Build development game" : "Build game", ImVec2(180, 0))) Start();
        ImGui::EndDisabled();

        if (m_state == State::Compiling) { ImGui::SameLine(); ImGui::TextDisabled("Compiling scripts ..."); }
        if (m_state == State::Packing)   { ImGui::SameLine(); ImGui::TextDisabled("Packing ..."); }
        if (m_state == State::Done) {
            ImGui::SameLine();
            if (ImGui::Button("Show in folder")) {
                const std::string url = "file://" + PathToUtf8(m_result.output.parent_path());
                SDL_OpenURL(url.c_str());
            }
        }

        ImGui::Separator();
        if (m_state == State::Done) {
            ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.5f, 1), "Built %s", PathToUtf8(m_result.output.filename()).c_str());
            ImGui::TextDisabled("%llu files, %.1f MB", static_cast<unsigned long long>(m_result.files), double(m_result.bytes) / (1024.0 * 1024.0));
        }
        else if (m_state == State::Failed) {
            ImGui::PushTextWrapPos();
            ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.38f, 1), "%s", m_error.c_str());
            ImGui::PopTextWrapPos();
        }
        for (const std::string& l : m_lines) ImGui::BulletText("%s", l.c_str());
    }

private:
    enum class State { Idle, Compiling, Packing, Done, Failed };

    void RefreshPlatforms() {
        std::vector<std::filesystem::path> roots;
        if (const char* base = SDL_GetBasePath()) roots.push_back(std::filesystem::path(base) / "PlayerKit");
#ifdef SAGE_PLAYER_KIT_DIR
        roots.push_back(SAGE_PLAYER_KIT_DIR);
#endif
        roots.push_back(UserKitRoot());   // kits added with "Add player kit..." (Windows from a Mac, ...)
        m_platforms = GameExporter::Platforms(roots);
        m_selected = 0;
        for (size_t i = 0; i < m_platforms.size(); ++i) if (m_platforms[i].available) { m_selected = int(i); break; }
    }

    // Per-user folder that survives editor updates; kits added by hand live here.
    static std::filesystem::path UserKitRoot() {
        std::filesystem::path root;
        if (char* pref = SDL_GetPrefPath("Rogueflame", "SAGE")) { root = PathFromUtf8(pref) / "PlayerKit"; SDL_free(pref); }
        return root;
    }

    void InstallKit(const std::filesystem::path& source) {
        const std::filesystem::path root = UserKitRoot();
        if (root.empty()) { m_kitFailed = true; m_kitMessage = "No per-user folder to keep the kit in."; return; }
        std::string error;
        const std::string platform = GameExporter::InstallKit(source, root, error);
        if (platform.empty()) {
            m_kitFailed = true; m_kitMessage = error;
            SAGE_LOG_ERROR("Build Game: %s", error.c_str());
            return;
        }
        RefreshPlatforms();
        for (size_t i = 0; i < m_platforms.size(); ++i) if (m_platforms[i].id == platform) m_selected = int(i);
        m_kitFailed = false;
        m_kitMessage = "Added the player kit for " + m_platforms[m_selected].label + ".";
        SAGE_LOG_INFO("Build Game: installed player kit %s", platform.c_str());
    }

    void ResetOutput() {
        const std::string def = PathToUtf8(m_project.root / "Builds");
        std::snprintf(m_output, sizeof(m_output), "%s", def.c_str());
    }

    void Fail(const std::string& message) {
        m_state = State::Failed;
        m_error = message;
        SAGE_LOG_ERROR("Build Game: %s", message.c_str());
    }

    void Start() {
        m_lines.clear();
        m_error.clear();
        if (m_beforeExport) m_beforeExport();

        m_options = ExportOptions{};
        m_options.project = m_project;
        m_options.platform = m_platforms[m_selected].id;
        m_options.development = m_development;
        m_options.outputDir = PathFromUtf8(m_output);
        m_options.kitDir = m_platforms[m_selected].kitDir;
        m_options.controlsFile = m_project.ScriptsDir() / "controls.input";
        m_options.attachmentsFile = m_project.root / "scene_scripts.json";

        if (!m_project.HasScripts()) { StartPacking(); return; }

        // scripts go to their own folder so the editor's hot-reload copy is left alone
        const std::string config = m_development ? "Debug" : "Release";
        m_stage = m_project.root / "Library" / "Export" / config;
        std::string error;
        if (!m_build.Start(ProjectHost::DotnetRoot(), m_project.ScriptsProject(), m_stage, config, &error)) { Fail("Cannot compile the scripts: " + error); return; }
        m_options.gameAssembly = m_stage / "GameScripts.dll";
        m_state = State::Compiling;
        SAGE_LOG_INFO("Build Game: compiling scripts (%s) ...", config.c_str());
    }

    void StartPacking() {
        m_state = State::Packing;
        ExportOptions options = m_options;
        m_job = std::async(std::launch::async, [options] { return GameExporter::Export(options); });
    }

    void Poll() {
        if (m_state == State::Compiling) {
            ScriptBuild::Result r;
            if (!m_build.TakeResult(r)) return;
            if (!r.ok) {
                size_t shown = 0;
                std::string errors;
                size_t at = 0;
                while (at < r.output.size() && shown < 6) {   // the first few compiler errors, the Console has the rest
                    size_t end = r.output.find('\n', at);
                    if (end == std::string::npos) end = r.output.size();
                    const std::string line = r.output.substr(at, end - at);
                    if (line.find(": error ") != std::string::npos) { errors += "\n" + line; ++shown; }
                    at = end + 1;
                }
                Fail("The scripts do not compile (exit code " + std::to_string(r.exitCode) + ")." + errors);
                return;
            }
            StartPacking();
        }
        else if (m_state == State::Packing && m_job.valid() &&
                 m_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            m_result = m_job.get();
            if (!m_result.ok) { Fail(m_result.error); return; }
            m_lines = m_result.log;
            m_state = State::Done;
            SAGE_LOG_INFO("Build Game: %s (%llu files)", PathToUtf8(m_result.output).c_str(), static_cast<unsigned long long>(m_result.files));
        }
    }

    EditorProject&           m_project;
    SDL_Window*              m_window;
    std::function<void()>    m_beforeExport;
    std::vector<ExportPlatform> m_platforms;
    int                      m_selected = 0;
    bool                     m_development = false;
    char                     m_output[1024] = {};
    ProjectHost::FolderPick  m_folderPick;
    ProjectHost::FolderPick  m_kitPick;
    std::string              m_kitMessage;
    bool                     m_kitFailed = false;
    ScriptBuild              m_build;
    ExportOptions            m_options;
    std::filesystem::path    m_stage;
    std::future<ExportResult> m_job;
    ExportResult             m_result;
    State                    m_state = State::Idle;
    std::string              m_error;
    std::vector<std::string> m_lines;
};

} // namespace Sage
