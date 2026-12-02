#pragma once

// Put this file in Editor/UI/VisualScriptPanel.h
//
// The "Visual Scripting" panel: a list of nodes on the left, the graph in the middle and the C# it generates underneath
// (read-only, the lines of the selected node are highlighted). Graphs are saved as <Scripts>/Blueprints/<Name>.blueprint;
// the C# goes to Blueprints/<Name>.g.cs, which the normal Build compiles. Use the "Script Editor" panel for hand-written
// C#.
//   Zoom: Ctrl + wheel (Cmd + wheel on a Mac) or pinch on a trackpad.  Pan: drag empty space, wheel or two fingers.
// The "Runs on" row says which objects run the blueprint: a blueprint that is on no object does nothing.

#include "Scene/VisualScript/ScriptGraph.h"
#include "Scene/VisualScript/ScriptSource.h"

#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

struct ImFont;

namespace Sage {

    // Trackpad pinch since it was last used, collected from SDL events.
    struct PinchGesture {
        float factor = 1.0f;      // multiply the zoom by this
        float previous = 1.0f;    // Linux reports the scale since the gesture began
    };

    class VisualScriptPanel {
    public:
        struct RunTarget { std::string name; bool spawned = false; };   // spawned: the game creates it while playing
        struct Result { bool ok = true; std::string message; };

        std::function<void()>                              onBuild;       // the Build button
        std::function<bool()>                              isBuilding;
        std::function<void(const std::filesystem::path&)>  onGenerated;   // the script's .cs was changed by the graph (not just its layout)
        std::function<void(const std::filesystem::path&)>  onOpenCode;    // "Code": show the script in the Script Editor

        // Which objects run a script class, and changing that.
        std::function<std::vector<RunTarget>(const std::string& className)>     runsOn;
        std::function<Result(const std::string& className)>                     onAddToGame;
        std::function<Result(const std::string& className)>                     onAttach;        // to the selected object
        std::function<Result(const std::string& className, const RunTarget&)>   onDetach;
        std::function<std::string()>                                            selectionName;   // "" = nothing selected
        std::function<bool()>                                                   isPlaying;

        explicit VisualScriptPanel(std::filesystem::path scriptsDir);
        ~VisualScriptPanel();

        VisualScriptPanel(const VisualScriptPanel&) = delete;
        VisualScriptPanel& operator=(const VisualScriptPanel&) = delete;

        void Draw();          // the window's contents
        void SaveIfDirty();   // saves the open blueprint and its C# (before a build)

    private:
        struct Entry { std::string label; std::filesystem::path path; };

        void Rescan();
        void Open(const std::filesystem::path& path);
        bool Save();
        void LoadFromText(bool resetView);   // m_source -> m_graph
        std::filesystem::path LayoutPath() const;   // <scripts>/Layout/<Name>.layout.json
        void RefreshCode();                  // the C# shown underneath, and which lines belong to which node
        void PollDisk();                     // the code editor (or Visual Studio) changed the file
        bool Create(const std::string& name, bool example, std::string& error);
        std::filesystem::path BlueprintsDir() const { return m_dir / "Blueprints"; }   // old three-file scripts only
        void LoadSuggestions();
        void SetStatus(std::string text, bool error);

        void GraphChanged();
        void PushUndo(nlohmann::json before);
        void Restore(const nlohmann::json& snapshot);
        void Undo();
        void Redo();
        int  AddNodeAt(const std::string& type, float x, float y);
        void DeleteSelected();

        void ZoomAround(float zoom, float viewX, float viewY);   // keeps the point under (viewX, viewY) in place
        void FitView(float smallestZoom);

        void DrawToolbar();
        void DrawRunsOn();
        void DrawPalette(float height);
        void DrawNodeMenu(const char* popupId, float x, float y);
        void DrawCanvas(float height);
        void DrawCode(float height);
        void DrawCaption();
        void DrawPopups();

        std::filesystem::path m_dir;

        std::vector<Entry>    m_entries;
        double                m_lastScan = -10.0;
        std::filesystem::path m_path;           // the open blueprint (empty = none)
        bool                  m_dirty = false;
        std::string           m_loadError;
        std::vector<std::string> m_loadWarnings;
        std::string           m_status;
        bool                  m_statusError = false;
        double                m_statusTime = 0.0;
        bool                  m_autoOpened = false;

        std::set<std::string> m_loggedWarnings;         // read warnings already shown in the Console (once each)
        std::string           m_layout;                 // Layout/<Name>.layout.json: where the nodes sit (not part of the .cs)
        std::string           m_source;                 // the .cs as it is on disk (what Save() rewrites the event methods of)
        std::filesystem::file_time_type m_mtime{};
        double                m_saveAt = 0.0;
        double                m_lastPoll = 0.0;
        std::set<std::string> m_migrateFailed;          // old scripts that could not be merged (reported once)
        bool                  m_saveBlocked = false;    // the graph has problems: it is not written until they are fixed
        std::map<std::string, std::pair<std::filesystem::file_time_type, bool>> m_scriptCache;   // path -> (mtime, derives from Script)

        ScriptGraph           m_graph;
        GeneratedCode         m_code;
        std::vector<std::string> m_codeLines;
        std::vector<nlohmann::json> m_undo, m_redo;
        nlohmann::json        m_editSnapshot;

        // view
        ImFont* m_font = nullptr;          // the graph's own font, sharp at every zoom
        float                 m_zoom = 1.0f;
        float                 m_panX = 24.0f, m_panY = 24.0f;   // screen position of graph point (0, 0) inside the view
        float                 m_viewW = 640.0f, m_viewH = 300.0f;
        float                 m_fitZoom = 0.0f;          // > 0: show the whole graph on the next frame, zooming out no further
        PinchGesture          m_pinch;
        float                 m_split = 0.7f;
        bool                  m_showCode = true;
        bool                  m_showPalette = true;
        char                  m_paletteFilter[64] = {};

        std::set<int>         m_selected;
        std::vector<int>      m_order;
        bool                  m_selectionChanged = false;
        bool                  m_dragMoved = false;
        int                   m_addOffset = 0;

        std::string           m_toast;                  // "Float cannot plug into a Bool pin." shown on the canvas for a moment
        double                m_toastUntil = 0.0;
        struct LinkDrag { bool active = false; int node = 0; std::string pin; bool fromOutput = true; } m_link;

        float                 m_menuX = 0.0f, m_menuY = 0.0f;
        char                  m_menuFilter[64] = {};
        bool                  m_focusFilter = false;
        int                   m_menuNode = 0;            // the node of the open right-click menu or pick list
        std::string           m_menuPin;

        std::vector<std::string> m_keys, m_actions;

        bool                  m_openNew = false;
        char                  m_newName[64] = {};
        int                   m_newKind = 1;
        std::string           m_newError;
    };

} // namespace Sage