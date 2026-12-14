#pragma once

// Window > Player Settings. One page per area; every change is written to project.sage.
// A small tag after each name says when it takes effect: "now" (the editor uses it right away), "launch" (next time the
// editor or the game starts) or "game" (used by the game window when it is exported).

#include "UI/EditorProject.h"
#include "UI/PlayerSettings.h"
#include "Core/NativeDialog.h"

#include "imgui.h"

#include <SDL3/SDL.h>

#include <cfloat>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>

namespace Sage {

    class PlayerSettingsPanel {
    public:
        PlayerSettingsPanel(EditorProject& project, std::function<void()> onChanged)
            : m_project(project), m_onChanged(std::move(onChanged)) {}

        void Draw() {
            PlayerSettings& s = m_project.player;
            bool changed = false;

            if (ImGui::IsWindowAppearing() && !ImGui::IsWindowDocked()) {   // opens at a usable size, in the middle of the main window
                const ImVec2 size(ImGui::GetFontSize() * 58.0f, ImGui::GetFontSize() * 32.0f);
                const ImGuiViewport* vp = ImGui::GetMainViewport();
                ImGui::SetWindowSize(size);
                ImGui::SetWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - size.x) * 0.5f, vp->Pos.y + (vp->Size.y - size.y) * 0.4f));
            }

            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##psfilter", "Search settings", m_filter, sizeof(m_filter));
            m_needle = Lower(m_filter);
            ImGui::TextDisabled("Applies:");
            ImGui::SameLine(); ImGui::TextColored(ImVec4(0.45f, 0.78f, 0.52f, 1.0f), "now");
            ImGui::SameLine(); ImGui::TextDisabled("in the editor,");
            ImGui::SameLine(); ImGui::TextColored(ImVec4(0.90f, 0.72f, 0.38f, 1.0f), "launch");
            ImGui::SameLine(); ImGui::TextDisabled("next start,");
            ImGui::SameLine(); ImGui::TextColored(ImVec4(0.55f, 0.55f, 0.58f, 1.0f), "game");
            ImGui::SameLine(); ImGui::TextDisabled("in the exported game");
            ImGui::Separator();

            static const char* kPages[] = { "General", "Window", "Graphics", "Physics", "Audio", "Scripting", "Editor" };
            const float listWidth = ImGui::GetFontSize() * 9.0f;
            ImGui::BeginChild("##pspages", ImVec2(listWidth, 0), ImGuiChildFlags_Borders);
            for (int i = 0; i < 7; ++i)
                if (ImGui::Selectable(kPages[i], m_page == i && m_needle.empty())) { m_page = i; m_filter[0] = 0; m_needle.clear(); }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("##pscontent", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize() * 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, ImGui::GetFontSize() * 0.25f));

            // With a search term every page is shown, filtered; otherwise just the selected page.
            for (int page = 0; page < 7; ++page) {
                if (m_needle.empty() && page != m_page) continue;
                m_rows = 0;
                if (!m_needle.empty()) ImGui::PushID(page);
                ImGui::PushID(page);
                changed |= Page(page, s);
                ImGui::PopID();
                if (!m_needle.empty()) ImGui::PopID();
                if (m_needle.empty()) ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
                if (m_needle.empty() && ImGui::Button("Reset this page")) { ResetPage(page, s); changed = true; }
            }
            ImGui::PopStyleVar(2);
            ImGui::EndChild();

            if (changed) m_dirty = true;
            if (m_dirty && !ImGui::IsAnyItemActive()) {   // save when the edit is finished, not on every keystroke
                s.Clamp();
                m_project.Save();
                m_dirty = false;
                if (m_onChanged) m_onChanged();
            }
        }

    private:
        static std::string Lower(std::string v) {
            for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return v;
        }
        bool Match(const char* label) const { return m_needle.empty() || Lower(label).find(m_needle) != std::string::npos; }

        // The name sits on the left, the control in a column to its right.
        void Row(const char* label) {
            const float x0 = ImGui::GetCursorPosX();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
            ImGui::SameLine(x0 + ImGui::GetFontSize() * 21.0f);
        }
        static std::string Id(const char* label) { return std::string("##") + label; }

        void Tag(const char* when) {
            ImGui::SameLine();
            ImVec4 color = ImVec4(0.55f, 0.55f, 0.58f, 1.0f);                                  // game: saved for the exported game
            if (std::strcmp(when, "now") == 0)         color = ImVec4(0.45f, 0.78f, 0.52f, 1.0f);
            else if (std::strcmp(when, "launch") == 0) color = ImVec4(0.90f, 0.72f, 0.38f, 1.0f);
            ImGui::TextColored(color, "%s", when);
        }
        void Heading(const char* text) {
            if (!m_needle.empty()) return;
            if (m_rows++ > 0) ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.6f));
            ImGui::TextColored(ImVec4(0.62f, 0.72f, 0.95f, 1.0f), "%s", text);
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.15f));
        }

        bool Text(const char* label, std::string& v, const char* hint, const char* when) {
            if (!Match(label)) return false;
            char buf[128];
            std::snprintf(buf, sizeof(buf), "%s", v.c_str());
            Row(label);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
            const bool c = ImGui::InputTextWithHint(Id(label).c_str(), hint, buf, sizeof(buf));
            if (c) v = buf;
            Tag(when);
            return c;
        }
        bool Check(const char* label, bool& v, const char* when) {
            if (!Match(label)) return false;
            Row(label);
            const bool c = ImGui::Checkbox(Id(label).c_str(), &v);
            Tag(when);
            return c;
        }
        bool Int(const char* label, int& v, int lo, int hi, const char* when, const char* suffix = nullptr) {
            if (!Match(label)) return false;
            Row(label);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
            const bool c = ImGui::DragInt(Id(label).c_str(), &v, 1.0f, lo, hi, suffix ? (std::string("%d ") + suffix).c_str() : "%d");
            Tag(when);
            return c;
        }
        bool Float(const char* label, float& v, float lo, float hi, float speed, const char* fmt, const char* when) {
            if (!Match(label)) return false;
            Row(label);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
            const bool c = ImGui::DragFloat(Id(label).c_str(), &v, speed, lo, hi, fmt);
            Tag(when);
            return c;
        }
        bool Slider(const char* label, float& v, const char* when) {
            if (!Match(label)) return false;
            Row(label);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
            const bool c = ImGui::SliderFloat(Id(label).c_str(), &v, 0.0f, 1.0f, "%.2f");
            Tag(when);
            return c;
        }
        bool Choice(const char* label, int& v, const char* const* items, int count, const char* when) {
            if (!Match(label)) return false;
            Row(label);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.0f);
            const bool c = ImGui::Combo(Id(label).c_str(), &v, items, count);
            Tag(when);
            return c;
        }

        bool Page(int page, PlayerSettings& s) {
            bool c = false;
            switch (page) {
            case 0:
                Heading("General");
                c |= Text("Company", s.companyName, "Your studio", "game");
                c |= Text("Product name", s.productName, m_project.name.c_str(), "launch");
                c |= Text("Version", s.version, "0.1.0", "game");
                c |= Text("Description", s.description, "One line about the game", "game");
                c |= Text("Bundle identifier", s.bundleId, "com.company.product", "game");

                Heading("Icon");
                c |= IconRow(s);

                Heading("Startup");
                c |= Check("Show a splash screen", s.showSplash, "game");
                if (s.showSplash) {
                    c |= Float("Splash duration", s.splashSeconds, 1.0f, 10.0f, 0.1f, "%.1f s", "game");
                    c |= Check("Show an icon on the splash", s.splashShowIcon, "game");
                    if (s.splashShowIcon) c |= SplashIconRow(s);
                    c |= Text("Splash title", s.splashTitle, s.productName.empty() ? m_project.name.c_str() : s.productName.c_str(), "game");
                    c |= Text("Splash subtitle", s.splashSubtitle, "Leave empty for no second line", "game");
                    Row("");
                    ImGui::TextDisabled("Splash text uses plain ASCII letters, digits and punctuation.");
                }
                static const char* titles[] = { "Product name only", "Name | SAGE | Platform | Graphics API", "Name | SAGE | Platform - Graphics API" };
                c |= Choice("Window title", s.titleFormat, titles, 3, "game");
                if (Match("Window title")) {
                    Row("");
                    const char* api = std::strcmp(PlayerSettings::PlatformName(), "macOS") == 0 ? "Metal" : "Vulkan";
                    ImGui::TextDisabled("%s", s.WindowTitle(m_project.name, PlayerSettings::PlatformName(), api).c_str());
                }
                break;
            case 1: {
                Heading("Game window");
                static const char* modes[] = { "Windowed", "Borderless fullscreen", "Fullscreen" };
                c |= Choice("Window mode", s.windowMode, modes, 3, "game");
                c |= Int("Width", s.width, 160, 16384, "game", "px");
                c |= Int("Height", s.height, 120, 16384, "game", "px");
                c |= Check("Resizable window", s.resizable, "game");
                c |= Check("Start maximized", s.startMaximized, "game");
                c |= Check("Always on top", s.alwaysOnTop, "game");
                Heading("Behavior");
                c |= Check("Run in background", s.runInBackground, "game");
                c |= Check("Show cursor", s.showCursor, "game");
                c |= Check("Confine cursor to the window", s.confineCursor, "game");
                break;
            }
            case 2: {
                Heading("Frame rate");
                c |= Check("VSync", s.vsync, "launch");
                c |= Int("Target frame rate (0 = uncapped)", s.targetFPS, 0, 1000, "now", "FPS");
                c |= Int("Idle frame rate (0 = off)", s.idleFPS, 0, 240, "now", "FPS");
                Heading("Image");
                if (Match("Background color")) {
                    Row("Background color");
                    c |= ImGui::ColorEdit3("##Background color", s.background, ImGuiColorEditFlags_NoInputs);
                    Tag("now");
                }
                static const char* filters[] = { "Point (crisp pixels)", "Linear (smooth)" };
                c |= Choice("Texture filter", s.textureFilter, filters, 2, "game");
                c |= Float("Render scale", s.renderScale, 0.25f, 4.0f, 0.01f, "%.2fx", "game");
                static const char* aa[] = { "Off", "2x", "4x", "8x" };
                int idx = s.msaa == 2 ? 1 : s.msaa == 4 ? 2 : s.msaa == 8 ? 3 : 0;
                if (Choice("Anti-aliasing", idx, aa, 4, "game")) { s.msaa = idx == 1 ? 2 : idx == 2 ? 4 : idx == 3 ? 8 : 0; c = true; }
                c |= Check("Show frame rate in the game", s.showStatsInGame, "game");
                break;
            }
            case 3:
                Heading("World");
                c |= Float("Gravity Y", s.gravityY, -200.0f, 200.0f, 0.1f, "%.2f m/s2", "now");
                c |= Check("Allow bodies to sleep", s.allowSleeping, "game");
                Heading("Stepping");
                c |= Int("Fixed updates per second", s.fixedHz, 10, 480, "launch", "Hz");
                c |= Int("Solver sub-steps", s.subSteps, 1, 16, "now");
                c |= Float("Longest frame to catch up", s.maxFrameTime, 0.05f, 1.0f, 0.01f, "%.2f s", "game");
                break;
            case 4:
                Heading("Volume");
                c |= Slider("Master volume", s.masterVolume, "now");
                c |= Slider("Music volume", s.musicVolume, "now");
                c |= Slider("Effects volume", s.effectsVolume, "now");
                Heading("Behavior");
                c |= Check("Mute when in background", s.muteInBackground, "now");
                break;
            case 5:
                Heading("Scripts");
                c |= Check("Rebuild when a script changes", s.autoRebuild, "now");
                c |= Check("Pause the game on a script error", s.pauseOnScriptError, "game");
                c |= Check("Warn when a script file is missing", s.warnOnMissingScript, "now");
                break;
            case 6:
                Heading("Play mode");
                c |= Check("Tint the editor orange while playing", s.tintOnPlay, "now");
                c |= Check("Save everything when Play starts", s.saveOnPlay, "now");
                Heading("Saving");
                c |= Check("Save automatically", s.autoSave, "now");
                c |= Int("Save every", s.autoSaveSeconds, 1, 600, "now", "s");
                break;
            }
            return c;
        }

        void ResetPage(int page, PlayerSettings& s) {
            const PlayerSettings d;
            switch (page) {
            case 0: s.companyName = d.companyName; s.productName = d.productName; s.version = d.version; s.description = d.description; s.bundleId = d.bundleId;
                s.iconPath = d.iconPath; s.showSplash = d.showSplash; s.splashSeconds = d.splashSeconds; s.splashShowIcon = d.splashShowIcon; s.splashIconPath = d.splashIconPath; s.splashTitle = d.splashTitle; s.splashSubtitle = d.splashSubtitle; s.titleFormat = d.titleFormat; break;
            case 1: s.windowMode = d.windowMode; s.width = d.width; s.height = d.height; s.resizable = d.resizable; s.startMaximized = d.startMaximized;
                    s.alwaysOnTop = d.alwaysOnTop; s.runInBackground = d.runInBackground; s.showCursor = d.showCursor; s.confineCursor = d.confineCursor; break;
            case 2: s.vsync = d.vsync; s.targetFPS = d.targetFPS; s.idleFPS = d.idleFPS; std::memcpy(s.background, d.background, sizeof(s.background));
                    s.textureFilter = d.textureFilter; s.renderScale = d.renderScale; s.msaa = d.msaa; s.showStatsInGame = d.showStatsInGame; break;
            case 3: s.gravityY = d.gravityY; s.fixedHz = d.fixedHz; s.subSteps = d.subSteps; s.allowSleeping = d.allowSleeping; s.maxFrameTime = d.maxFrameTime; break;
            case 4: s.masterVolume = d.masterVolume; s.musicVolume = d.musicVolume; s.effectsVolume = d.effectsVolume; s.muteInBackground = d.muteInBackground; break;
            case 5: s.autoRebuild = d.autoRebuild; s.pauseOnScriptError = d.pauseOnScriptError; s.warnOnMissingScript = d.warnOnMissingScript; break;
            case 6: s.tintOnPlay = d.tintOnPlay; s.saveOnPlay = d.saveOnPlay; s.autoSave = d.autoSave; s.autoSaveSeconds = d.autoSaveSeconds; break;
            }
        }

        // An icon file: typed as a path (relative to the project folder) or picked with the system file dialog. A picked file
        // from outside the project is copied into the project's Assets/Icons, so the project (and the exported game) carries it.
        bool IconField(const char* label, std::string& path, NativeDialog::Picker& pick, const char* hint, const char* noneText, bool gameIcon) {
            bool c = false;
            std::string picked;
            if (pick.Take(picked)) {
                std::error_code ec;
                const std::filesystem::path abs = PathFromUtf8(picked);
                std::filesystem::path rel = std::filesystem::relative(abs, m_project.root, ec);
                const bool inside = !ec && !rel.empty() && *rel.begin() != "..";
                if (!inside) {
                    const std::filesystem::path dir = m_project.root / "Assets" / "Icons";
                    std::filesystem::create_directories(dir, ec);
                    std::filesystem::path dest = dir / abs.filename();
                    for (int n = 2; std::filesystem::exists(dest, ec) && !std::filesystem::equivalent(dest, abs, ec) && n < 100; ++n)
                        dest = dir / (abs.stem().string() + "_" + std::to_string(n) + abs.extension().string());
                    std::filesystem::copy_file(abs, dest, std::filesystem::copy_options::overwrite_existing, ec);
                    rel = ec ? std::filesystem::path() : std::filesystem::relative(dest, m_project.root, ec);
                }
                std::string text = rel.empty() ? picked : PathToUtf8(rel);
                std::replace(text.begin(), text.end(), '\\', '/');
                path = text;
                c = true;
            }
            if (Match(label)) {
                Row(label);
                char buf[512];
                std::snprintf(buf, sizeof(buf), "%s", path.c_str());
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
                const std::string id = std::string("##") + label;
                if (ImGui::InputTextWithHint(id.c_str(), hint, buf, sizeof(buf))) { path = buf; c = true; }
                ImGui::SameLine();
                if (ImGui::Button((std::string("Browse...") + id).c_str())) {
                    static const SDL_DialogFileFilter filters[] = { { "PNG image", "png" } };
                    SDL_Window* window = static_cast<SDL_Window*>(ImGui::GetMainViewport()->PlatformHandle);
                    pick.ShowFile(window, PathToUtf8(m_project.root), filters, 1);
                }
                if (!path.empty()) { ImGui::SameLine(); if (ImGui::Button((std::string("Clear") + id).c_str())) { path.clear(); c = true; } }
                Tag("game");

                Row("");
                std::error_code ec;
                std::filesystem::path chosen = path.empty() ? m_project.root / "icon.png" : PathFromUtf8(path);
                if (chosen.is_relative()) chosen = m_project.root / chosen;
                const bool found = std::filesystem::is_regular_file(chosen, ec) && (gameIcon || !path.empty());
                if (found) ImGui::TextColored(ImVec4(0.45f, 0.78f, 0.52f, 1.0f), "Using %s", PathToUtf8(chosen.filename()).c_str());
                else if (!path.empty()) ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1.0f), "File not found: %s", noneText);
                else ImGui::TextDisabled("None set: %s", noneText);
            }
            return c;
        }

        bool IconRow(PlayerSettings& s) {
            bool c = IconField("Game icon", s.iconPath, m_pick, "icon.png in the project folder", "the SAGE icon is used", true);
            if (Match("Game icon")) {
                Row("");
                ImGui::TextDisabled("The taskbar, window, Explorer/Finder and shortcuts. Square PNG, 1024 px is best.");
            }
            return c;
        }

        bool SplashIconRow(PlayerSettings& s) {
            bool c = IconField("Splash icon", s.splashIconPath, m_splashPick, "empty: the game icon", "the game icon is used", false);
            if (Match("Splash icon")) {
                Row("");
                ImGui::TextDisabled("Only the splash screen. Both icons are copied into the game when it is built.");
            }
            return c;
        }

        EditorProject&        m_project;
        std::function<void()> m_onChanged;
        NativeDialog::Picker  m_pick, m_splashPick;
        char                  m_filter[64] = {};
        std::string           m_needle;
        int                   m_page = 0;
        int                   m_rows = 0;
        bool                  m_dirty = false;
    };

} // namespace Sage
