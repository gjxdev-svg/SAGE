#pragma once

// Put this file in Editor/UI/ScriptEditorPanel.h  (replaces the existing one)
//
// A small code editor for the game's C# scripts (Scripts/GameScripts/**/*.cs): file list, tabs, save, build.
// Plain text editing (no syntax colors yet). Edits are written to disk; "Build" compiles them and the running game
// hot reloads the new DLL.
//
// Fix: clicking a file in the list called Open() -> Refresh() while the list was still being drawn, which cleared the
// vector the loop was iterating ("can't increment invalidated vector iterator" in Debug builds). Open is now done after the loop.

#include "UI/ImGuiStd.h"

#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace Sage {

    class ScriptEditorPanel {
    public:
        std::function<void()> onBuild;          // the Build button
        std::function<bool()> isBuilding;       // disables the button while true

        explicit ScriptEditorPanel(std::filesystem::path scriptsDir) : m_dir(std::move(scriptsDir)) { Refresh(); }

        // Opens a file in a tab (or selects its tab).
        void Open(const std::filesystem::path& file) {
            for (size_t i = 0; i < m_docs.size(); ++i) {
                std::error_code ec;
                if (std::filesystem::equivalent(m_docs[i].path, file, ec)) { m_docs[i].focus = true; return; }
            }
            Doc doc;
            doc.path = file;
            doc.name = file.filename().string();
            if (!Load(doc)) { m_status = "Cannot open " + file.string(); return; }
            doc.focus = true;
            m_docs.push_back(std::move(doc));
            Refresh();
        }

        // The file changed on disk (for example the Visual Scripting panel regenerated it).
        void Reload(const std::filesystem::path& file) {
            for (Doc& d : m_docs) {
                std::error_code ec;
                if (std::filesystem::equivalent(d.path, file, ec) && !d.dirty) Load(d);
            }
            Refresh();
        }

        void Draw() {
            PollExternalChanges();

            const float u = ImGui::GetFrameHeight();
            std::filesystem::path toOpen;   // opened after the loop: Open() rebuilds m_files

            ImGui::BeginChild("##scriptfiles", ImVec2(u * 13.0f, 0.0f), ImGuiChildFlags_Borders);
            if (ImGui::Button("Refresh")) Refresh();
            ImGui::SameLine();
            ImGui::TextDisabled("%zu files", m_files.size());
            ImGui::Separator();
            if (m_files.empty()) ImGui::TextWrapped("No .cs files in %s", m_dir.string().c_str());
            for (const std::filesystem::path& file : m_files) {
                std::error_code ec;
                const std::string label = std::filesystem::relative(file, m_dir, ec).generic_string();
                bool dirty = false;
                for (const Doc& d : m_docs) {
                    std::error_code ec2;
                    if (std::filesystem::equivalent(d.path, file, ec2)) dirty = d.dirty;
                }
                const std::string shown = dirty ? label + " *" : label;
                if (ImGui::Selectable(shown.c_str(), false)) toOpen = file;
            }
            ImGui::EndChild();
            if (!toOpen.empty()) Open(toOpen);

            ImGui::SameLine();
            ImGui::BeginGroup();

            const bool building = isBuilding && isBuilding();
            if (!onBuild || building) ImGui::BeginDisabled();
            if (ImGui::Button(building ? "Building..." : "Build scripts")) onBuild();
            if (!onBuild || building) ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled("%s", m_status.empty() ? "Ctrl+S saves. Build, and the running game hot reloads the scripts." : m_status.c_str());

            if (m_docs.empty()) {
                ImGui::Spacing();
                ImGui::TextDisabled("Click a file on the left to open it.");
            }
            else if (ImGui::BeginTabBar("##scriptdocs", ImGuiTabBarFlags_FittingPolicyScroll)) {
                int closeIndex = -1;
                for (size_t i = 0; i < m_docs.size(); ++i) {
                    Doc& d = m_docs[i];
                    ImGuiTabItemFlags flags = d.dirty ? ImGuiTabItemFlags_UnsavedDocument : ImGuiTabItemFlags_None;
                    if (d.focus) { flags |= ImGuiTabItemFlags_SetSelected; d.focus = false; }
                    bool keepOpen = true;
                    if (ImGui::BeginTabItem((d.name + "##" + std::to_string(i)).c_str(), &keepOpen, flags)) {
                        DrawDoc(d);
                        ImGui::EndTabItem();
                    }
                    if (!keepOpen) {
                        if (d.dirty) m_status = d.name + " has unsaved changes: save it (Ctrl+S) or Revert first";
                        else closeIndex = static_cast<int>(i);
                    }
                }
                ImGui::EndTabBar();
                if (closeIndex >= 0) m_docs.erase(m_docs.begin() + closeIndex);
            }
            ImGui::EndGroup();
        }

    private:
        struct Doc {
            std::filesystem::path path;
            std::string           name;
            std::string           text;
            bool                  dirty = false;
            bool                  crlf = false;
            bool                  focus = false;
            std::filesystem::file_time_type mtime{};
        };

        static bool Load(Doc& d) {
            std::ifstream in(d.path, std::ios::binary);
            if (!in) return false;
            std::stringstream ss;
            ss << in.rdbuf();
            d.text = ss.str();
            d.crlf = d.text.find("\r\n") != std::string::npos;
            if (d.crlf) {
                std::string lf;
                lf.reserve(d.text.size());
                for (size_t i = 0; i < d.text.size(); ++i)
                    if (!(d.text[i] == '\r' && i + 1 < d.text.size() && d.text[i + 1] == '\n')) lf += d.text[i];
                d.text = std::move(lf);
            }
            d.dirty = false;
            std::error_code ec;
            d.mtime = std::filesystem::last_write_time(d.path, ec);
            return true;
        }

        bool Save(Doc& d) {
            std::string out;
            if (d.crlf) {
                out.reserve(d.text.size() + d.text.size() / 20);
                for (char c : d.text) { if (c == '\n') out += '\r'; out += c; }
            }
            else {
                out = d.text;
            }
            std::ofstream file(d.path, std::ios::binary | std::ios::trunc);
            if (!file) { m_status = "Cannot write " + d.path.string(); return false; }
            file << out;
            file.close();
            d.dirty = false;
            std::error_code ec;
            d.mtime = std::filesystem::last_write_time(d.path, ec);
            m_status = "Saved " + d.name + ". Press Build scripts to compile.";
            return true;
        }

        void DrawDoc(Doc& d) {
            const ImGuiIO& io = ImGui::GetIO();
            if (ImGui::Button("Save")) Save(d);
            ImGui::SameLine();
            if (!d.dirty) ImGui::BeginDisabled();
            if (ImGui::Button("Revert")) Load(d);
            if (!d.dirty) ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled("%s", d.path.string().c_str());

            const ImVec2 size = ImGui::GetContentRegionAvail();
            if (InputTextMultilineStd("##code", &d.text, size, ImGuiInputTextFlags_AllowTabInput)) d.dirty = true;

            if (ImGui::IsItemFocused() && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) Save(d);
        }

        // A file changed by something else (Visual Studio, git, the visual scripting panel): reload it unless it has edits.
        void PollExternalChanges() {
            const double now = ImGui::GetTime();
            if (now - m_lastPoll < 1.0) return;
            m_lastPoll = now;
            for (Doc& d : m_docs) {
                std::error_code ec;
                const auto t = std::filesystem::last_write_time(d.path, ec);
                if (ec || t == d.mtime) continue;
                if (!d.dirty) Load(d);
                else m_status = d.name + " changed on disk, but you have unsaved edits";
            }
        }

        void Refresh() {
            m_files.clear();
            std::error_code ec;
            if (!std::filesystem::exists(m_dir, ec)) return;
            for (std::filesystem::recursive_directory_iterator it(m_dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
                !ec && it != end; it.increment(ec)) {
                const std::filesystem::path& p = it->path();
                std::error_code ec2;
                if (it->is_directory(ec2)) {
                    const std::string name = p.filename().string();
                    if (name == "bin" || name == "obj") it.disable_recursion_pending();
                    continue;
                }
                if (p.extension() == ".cs") m_files.push_back(p);
            }
            std::sort(m_files.begin(), m_files.end());
        }

        std::filesystem::path              m_dir;
        std::vector<std::filesystem::path> m_files;
        std::vector<Doc>                   m_docs;
        std::string                        m_status;
        double                             m_lastPoll = 0.0;
    };

} // namespace Sage