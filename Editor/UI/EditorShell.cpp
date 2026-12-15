// Put this file in Editor/UI/EditorShell.cpp
#include "UI/EditorShell.h"

#include "Core/Log.h"

#include "imgui.h"
#include "imgui_internal.h"   // DockBuilder*: the free area in the middle of the dockspace, the default layout

#include <fstream>

namespace Sage {

    namespace {

        // Bump this whenever the default layout below changes: the next start rebuilds the layout once, replacing whatever
        // an older imgui.ini remembered. (After that the user's own changes are kept as usual.)
        constexpr int kLayoutVersion = 2;

        std::string LayoutMarkerPath() {
            const char* ini = ImGui::GetIO().IniFilename;
            return std::string(ini ? ini : "imgui.ini") + ".layout";
        }

    } // namespace

    bool EditorShell::LayoutIsCurrent() const {
        // The marker only says something while the imgui.ini it describes still exists. Without this check, deleting
        // imgui.ini (the usual way to reset a layout) left the marker behind: no default layout was built and every
        // panel ended up floating on top of each other.
        {
            const char* ini = ImGui::GetIO().IniFilename;
            std::error_code ec;
            const std::filesystem::path iniPath = ini ? ini : "imgui.ini";
            if (!std::filesystem::exists(iniPath, ec) || ec || std::filesystem::file_size(iniPath, ec) == 0 || ec) return false;
        }
        std::ifstream in(LayoutMarkerPath());
        int version = 0;
        return (in >> version) && version == kLayoutVersion;
    }

    void EditorShell::MarkLayoutCurrent() const {
        std::ofstream out(LayoutMarkerPath(), std::ios::trunc);
        if (out) out << kLayoutVersion << "\n";
    }

    // Layout: Hierarchy on the left, Inspector on the right, Scene / Game / scripting tabs in the middle,
    // Project / Console / profiler tabs along the bottom.
    void EditorShell::BuildDefaultLayout(unsigned int dockspaceId) {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();

        ImGui::DockBuilderRemoveNode(dockspaceId);
        ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);

        ImGuiID center = dockspaceId, left = 0, right = 0, bottom = 0;
        left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.17f, nullptr, &center);
        right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.24f, nullptr, &center);
        bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.30f, nullptr, &center);

        ImGui::DockBuilderDockWindow("Hierarchy", left);
        ImGui::DockBuilderDockWindow("Inspector", right);

        ImGui::DockBuilderDockWindow("Scene", center);
        ImGui::DockBuilderDockWindow("Game", center);
        ImGui::DockBuilderDockWindow("Scripting", center);

        ImGui::DockBuilderDockWindow("Project", bottom);
        ImGui::DockBuilderDockWindow("Console", bottom);
        ImGui::DockBuilderDockWindow("2D Profiler", bottom);
        ImGui::DockBuilderDockWindow("Platformer", bottom);
        ImGui::DockBuilderDockWindow("Suggestions Inbox", bottom);

        ImGui::DockBuilderFinish(dockspaceId);
    }

    EditorShell::EditorShell(std::filesystem::path suggestionsFile) : m_inbox(std::move(suggestionsFile)) {
        Panel inbox;
        inbox.name = "Suggestions Inbox";
        inbox.draw = [this] { m_inbox.DrawContents(); };
        m_panels.push_back(std::move(inbox));
    }

    EditorShell::Panel* EditorShell::Find(const std::string& name) {
        for (Panel& p : m_panels)
            if (p.name == name) return &p;
        return nullptr;
    }

    // ---- registry --------------------------------------------------------------------------------------------------
    void EditorShell::RegisterPanel(const std::string& name, std::function<void()> draw, bool openByDefault,
        int windowFlags, bool noPadding) {
        if (Panel* p = Find(name)) {   // replaces a planned placeholder
            p->draw = std::move(draw);
            p->planned = false;
            p->description.clear();
            p->flags = windowFlags;
            p->noPadding = noPadding;
            return;
        }
        Panel p;
        p.name = name;
        p.draw = std::move(draw);
        p.open = openByDefault;
        p.flags = windowFlags;
        p.noPadding = noPadding;
        m_panels.push_back(std::move(p));
    }

    void EditorShell::DeclarePlannedPanel(const std::string& name, const std::string& description) {
        if (Find(name)) return;
        Panel p;
        p.name = name;
        p.description = description;
        p.planned = true;
        m_panels.push_back(std::move(p));
    }

    void EditorShell::OpenPanel(const std::string& name, const std::string& source) {
        Panel* p = Find(name);
        if (!p) {   // asked for something that is not even on the roadmap
            Panel np;
            np.name = name;
            np.planned = true;
            m_panels.push_back(std::move(np));
            p = &m_panels.back();
        }
        p->open = true;
        if (p->planned) {
            const bool added = m_inbox.AddIfMissing("Missing tool: " + name,
                p->description.empty() ? "Requested but not built yet." : p->description,
                source);
            if (added) SAGE_LOG_INFO("Editor: '%s' does not exist yet; logged in the suggestions inbox", name.c_str());
        }
    }

    // ---- frame -----------------------------------------------------------------------------------------------------
    void EditorShell::Draw() {
        if (!ImGui::GetCurrentContext()) return;

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

        DrawMenuBar();   // first, so the dockspace below starts under it
        DrawStatusBar(); // before the dockspace too: the dockspace ends above it
        const ImGuiID dockspace = ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

        // First frame: imgui.ini has been loaded by now. Build the default layout when it is from an older layout
        // version (or missing), or when the user asked for a reset.
        if (!m_layoutChecked) {
            m_layoutChecked = true;
            if (!LayoutIsCurrent()) m_applyLayout = true;
        }
        if (m_applyLayout) {
            m_applyLayout = false;
            BuildDefaultLayout(dockspace);
            MarkLayoutCurrent();
        }

        // The central node is the part of the window that no panel covers. The game belongs there.
        m_gameViewport = ViewportRect{};
        if (const ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(dockspace)) {
            if (central->Size.x > 1.0f && central->Size.y > 1.0f) {
                const ImVec2 scale = io.DisplayFramebufferScale;   // points -> framebuffer pixels (2 on Retina)
                m_gameViewport.x = central->Pos.x * scale.x;
                m_gameViewport.y = central->Pos.y * scale.y;
                m_gameViewport.w = central->Size.x * scale.x;
                m_gameViewport.h = central->Size.y * scale.y;
                m_gameViewport.valid = true;
            }
        }

        HandleShortcuts();
        DrawIdeaPopup();
        DrawPanels();
    }

    void EditorShell::HandleShortcuts() {
        ImGuiIO& io = ImGui::GetIO();
        if (m_blockShortcuts || io.WantTextInput || !io.KeyCtrl) return;   // on macOS ImGui reports Cmd as Ctrl

        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (io.KeyShift) m_commands.Redo();
            else             m_commands.Undo();
        }
        else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            m_commands.Redo();
        }
    }

    void EditorShell::DrawStatusBar() {
        if (!m_statusWidget) return;
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float height = ImGui::GetFrameHeight() + 2.0f;
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 3.0f));
        if (ImGui::BeginViewportSideBar("##statusbar", viewport, ImGuiDir_Down, height, flags)) m_statusWidget();
        ImGui::End();
        ImGui::PopStyleVar();
    }

    void EditorShell::DrawMenuBar() {
        std::string openName;   // opened after the loop: OpenPanel may add panels

        if (ImGui::BeginMainMenuBar()) {
            if (m_fileMenu && ImGui::BeginMenu("File")) {
                m_fileMenu();
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Edit")) {
                const std::string undo = m_commands.CanUndo() ? std::string("Undo ") + m_commands.UndoName() : std::string("Undo");
                const std::string redo = m_commands.CanRedo() ? std::string("Redo ") + m_commands.RedoName() : std::string("Redo");
                if (ImGui::MenuItem(undo.c_str(), "Ctrl+Z", false, m_commands.CanUndo())) m_commands.Undo();
                if (ImGui::MenuItem(redo.c_str(), "Ctrl+Shift+Z", false, m_commands.CanRedo())) m_commands.Redo();
                if (m_editMenu) { ImGui::Separator(); m_editMenu(); }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Window")) {
                for (Panel& p : m_panels) {
                    if (!p.inWindowMenu) continue;
                    const std::string label = p.planned ? p.name + "  (not built yet)" : p.name;
                    if (ImGui::MenuItem(label.c_str(), nullptr, p.open)) {
                        if (p.open && !p.planned) p.open = false;
                        else openName = p.name;
                    }
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Reset Layout")) m_applyLayout = true;
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Tools")) {
                if (ImGui::MenuItem("Log an idea...")) m_openIdeaPopup = true;
                ImGui::EndMenu();
            }

            const int fresh = m_inbox.Count(SuggestionStatus::New);
            const std::string inboxLabel = "Inbox (" + std::to_string(fresh) + " new)";
            if (ImGui::MenuItem(inboxLabel.c_str())) openName = "Suggestions Inbox";

            if (m_menuWidget) m_menuWidget();   // play / pause / step

            ImGui::EndMainMenuBar();
        }

        if (!openName.empty()) OpenPanel(openName, "Window menu");
    }

    void EditorShell::DrawIdeaPopup() {
        if (m_openIdeaPopup) {
            ImGui::OpenPopup("Log an idea");
            m_openIdeaPopup = false;
        }
        if (ImGui::BeginPopupModal("Log an idea", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::InputText("Title", m_ideaTitle, sizeof(m_ideaTitle));
            ImGui::InputTextMultiline("Description", m_ideaText, sizeof(m_ideaText), ImVec2(360.0f, 90.0f));

            const bool canSave = m_ideaTitle[0] != '\0';
            if (!canSave) ImGui::BeginDisabled();
            if (ImGui::Button("Save")) {
                m_inbox.Add(m_ideaTitle, m_ideaText, "Log an idea");
                m_ideaTitle[0] = '\0';
                m_ideaText[0] = '\0';
                ImGui::CloseCurrentPopup();
            }
            if (!canSave) ImGui::EndDisabled();

            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    void EditorShell::DrawPanels() {
        bool openInbox = false;

        for (size_t i = 0; i < m_panels.size(); ++i) {
            if (!m_panels[i].open) continue;

            const std::string name = m_panels[i].name;
            const bool planned = m_panels[i].planned;
            bool open = true;

            const bool noPadding = m_panels[i].noPadding;
            if (noPadding) ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            const bool visible = ImGui::Begin(name.c_str(), &open, static_cast<ImGuiWindowFlags>(m_panels[i].flags));
            if (noPadding) ImGui::PopStyleVar();

            if (visible) {
                if (planned) {
                    ImGui::TextWrapped("The \"%s\" tool does not exist yet.", name.c_str());
                    if (!m_panels[i].description.empty()) ImGui::TextDisabled("%s", m_panels[i].description.c_str());
                    ImGui::Separator();
                    ImGui::TextWrapped("This request was saved in the Suggestions Inbox.");
                    if (ImGui::Button("Open inbox")) openInbox = true;
                }
                else if (m_panels[i].draw) {
                    m_panels[i].draw();
                }
            }
            ImGui::End();

            if (i < m_panels.size() && m_panels[i].name == name) m_panels[i].open = open;
        }

        if (openInbox) OpenPanel("Suggestions Inbox", "Placeholder tab");
    }

} // namespace Sage