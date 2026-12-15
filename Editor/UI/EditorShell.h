#pragma once

// Put this file in Editor/UI/EditorShell.h
//
// The frame of the editor: a dockspace over the whole window, a main menu bar (Window / Edit), a registry of panels,
// and the suggestions inbox. Opening a panel that does not exist yet shows a placeholder tab and records an inbox entry.
// GameViewport() is the free area in the middle of the dockspace: the game must be drawn inside it.

#include "UI/CommandStack.h"
#include "UI/SuggestionsInbox.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Sage {

    // A rectangle in framebuffer pixels, origin at the top-left corner of the window.
    struct ViewportRect {
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        bool  valid = false;   // false until the dockspace has been laid out (first frame)
    };

    class EditorShell {
    public:
        explicit EditorShell(std::filesystem::path suggestionsFile);

        EditorShell(const EditorShell&) = delete;
        EditorShell& operator=(const EditorShell&) = delete;

        // A finished panel. `draw` is called between ImGui::Begin / End every frame while the panel is open.
        // If the panel was declared as planned before, this replaces the placeholder.
        // windowFlags are ImGuiWindowFlags; noPadding removes the window padding (viewports that show an image edge to edge).
        // A panel that another menu opens (File > Build Game): it stays out of the Window menu. OpenPanel still finds it.
        void HideFromWindowMenu(const std::string& name) { if (Panel* p = Find(name)) p->inWindowMenu = false; }

        void RegisterPanel(const std::string& name, std::function<void()> draw, bool openByDefault = false,
            int windowFlags = 0, bool noPadding = false);

        // A panel that is on the roadmap but not built yet. It shows up in the Window menu; opening it creates an inbox entry.
        void DeclarePlannedPanel(const std::string& name, const std::string& description);

        // Opens a panel by name. An unknown name becomes a placeholder + inbox entry, `source` says where the request came from.
        void OpenPanel(const std::string& name, const std::string& source);

        // Drawn in the middle of the main menu bar every frame (the play / pause / step buttons).
        void SetEditMenu(std::function<void()> draw) { m_editMenu = std::move(draw); }   // extra items at the end of the Edit menu
        void SetFileMenu(std::function<void()> draw) { m_fileMenu = std::move(draw); }   // items of the File menu
        void SetMenuBarWidget(std::function<void()> draw) { m_menuWidget = std::move(draw); }

        // Drawn inside the status bar along the bottom edge of the window every frame (build status, console counts).
        // Without a widget there is no status bar.
        void SetStatusBarWidget(std::function<void()> draw) { m_statusWidget = std::move(draw); }

        // Rebuilds the default dock layout on the next frame (also available as Window > Reset Layout).
        void ResetLayout() { m_applyLayout = true; }

        // Panels that capture keys (the input binding editor) block the Ctrl+Z / Ctrl+Y shortcuts while they listen.
        void BlockShortcuts(bool block) { m_blockShortcuts = block; }

        // Call once per frame from Layer::OnUI.
        void Draw();

        // The area the game should be rendered into: the dockspace minus every docked panel. Updated by Draw().
        const ViewportRect& GameViewport() const { return m_gameViewport; }

        SuggestionsInbox& Inbox() { return m_inbox; }
        CommandStack& Commands() { return m_commands; }

    private:
        struct Panel {
            std::string           name;
            std::function<void()> draw;
            std::string           description;   // only for planned panels
            bool                  open = false;
            bool                  planned = false;
            int                   flags = 0;
            bool                  noPadding = false;
            bool                  inWindowMenu = true;   // false: reached from another menu (Build Game is under File)
        };

        Panel* Find(const std::string& name);
        void   DrawMenuBar();
        void   DrawStatusBar();
        void   DrawIdeaPopup();
        void   DrawPanels();
        void   HandleShortcuts();
        void   BuildDefaultLayout(unsigned int dockspaceId);
        bool   LayoutIsCurrent() const;       // false when imgui.ini was written by an older default layout (or is missing)
        void   MarkLayoutCurrent() const;

        std::function<void()> m_menuWidget;
        std::function<void()> m_fileMenu;
        std::function<void()> m_editMenu;
        std::function<void()> m_statusWidget;
        bool m_layoutChecked = false;
        bool m_applyLayout = false;
        bool m_blockShortcuts = false;

        std::vector<Panel> m_panels;
        SuggestionsInbox   m_inbox;
        CommandStack       m_commands;
        ViewportRect       m_gameViewport;

        bool m_openIdeaPopup = false;
        char m_ideaTitle[128] = {};
        char m_ideaText[512] = {};
    };

} // namespace Sage