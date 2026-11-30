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
        void RegisterPanel(const std::string& name, std::function<void()> draw, bool openByDefault = false);

        // A panel that is on the roadmap but not built yet. It shows up in the Window menu; opening it creates an inbox entry.
        void DeclarePlannedPanel(const std::string& name, const std::string& description);

        // Opens a panel by name. An unknown name becomes a placeholder + inbox entry, `source` says where the request came from.
        void OpenPanel(const std::string& name, const std::string& source);

        // Call once per frame from Layer::OnUI.
        void Draw();

        // The area the game should be rendered into: the dockspace minus every docked panel. Updated by Draw().
        const ViewportRect& GameViewport() const { return m_gameViewport; }

        // For panels that are waiting for a key press (Ctrl+Z must not undo then).
        void BlockShortcuts(bool block) { m_blockShortcuts = block; }

        SuggestionsInbox& Inbox() { return m_inbox; }
        CommandStack& Commands() { return m_commands; }

    private:
        struct Panel {
            std::string           name;
            std::function<void()> draw;
            std::string           description;   // only for planned panels
            bool                  open = false;
            bool                  planned = false;
        };

        Panel* Find(const std::string& name);
        void   DrawMenuBar();
        void   DrawIdeaPopup();
        void   DrawPanels();
        void   HandleShortcuts();

        std::vector<Panel> m_panels;
        SuggestionsInbox   m_inbox;
        CommandStack       m_commands;
        ViewportRect       m_gameViewport;

        bool m_openIdeaPopup = false;
        bool m_blockShortcuts = false;
        char m_ideaTitle[128] = {};
        char m_ideaText[512] = {};
    };

} // namespace Sage