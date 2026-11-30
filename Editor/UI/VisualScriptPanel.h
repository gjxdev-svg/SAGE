#pragma once

// Put this file in Editor/UI/VisualScriptPanel.h
//
// The "Visual Scripting" panel: a node graph on top, the C# it generates underneath (read-only, the lines of the selected
// node are highlighted). Graphs are saved as <Scripts>/Blueprints/<Name>.blueprint; the C# goes to Blueprints/<Name>.g.cs,
// which the normal Build compiles. Use the "Script Editor" panel for hand-written C#.

#include "Scene/VisualScript/ScriptGraph.h"

#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace Sage {

class VisualScriptPanel {
public:
    std::function<void()>                              onBuild;       // the Build button
    std::function<bool()>                              isBuilding;
    std::function<void(const std::filesystem::path&)>  onGenerated;   // a .g.cs was (re)written
    std::function<void(const std::filesystem::path&)>  onOpenCode;    // "Open C#": show the generated file in the Script Editor
    std::function<bool(const std::string&)>            onAttach;      // "Attach": add a Script component with this class to the selected object

    explicit VisualScriptPanel(std::filesystem::path scriptsDir);
    ~VisualScriptPanel();

    VisualScriptPanel(const VisualScriptPanel&) = delete;
    VisualScriptPanel& operator=(const VisualScriptPanel&) = delete;

    void Draw();   // the window's contents

private:
    struct Entry { std::string label; std::filesystem::path path; };

    void Rescan();
    void Open(const std::filesystem::path& path);
    bool Save();
    bool Create(const std::string& name, bool example, std::string& error);
    std::filesystem::path BlueprintsDir() const { return m_dir / "Blueprints"; }
    static std::filesystem::path GeneratedPath(const std::filesystem::path& blueprint);
    void LoadSuggestions();

    void GraphChanged();
    void PushUndo(nlohmann::json before);
    void Restore(const nlohmann::json& snapshot);
    void Undo();
    void Redo();
    int  AddNodeAt(const std::string& type, float x, float y);
    void DeleteSelected();

    void DrawHeader();
    void DrawNodeMenu(const char* popupId, const std::string& onlyCategory, float x, float y);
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
    bool                  m_autoOpened = false;

    ScriptGraph           m_graph;
    GeneratedCode         m_code;
    std::vector<std::string> m_codeLines;
    std::vector<nlohmann::json> m_undo, m_redo;
    nlohmann::json        m_editSnapshot;

    float                 m_panX = 24.0f, m_panY = 24.0f;
    float                 m_viewW = 640.0f, m_viewH = 300.0f;
    float                 m_split = 0.62f;
    std::set<int>         m_selected;
    std::vector<int>      m_order;
    bool                  m_selectionChanged = false;
    bool                  m_dragMoved = false;
    int                   m_addOffset = 0;

    struct LinkDrag { bool active = false; int node = 0; std::string pin; bool fromOutput = true; } m_link;

    float                 m_menuX = 0.0f, m_menuY = 0.0f;
    char                  m_menuFilter[64] = {};
    bool                  m_focusFilter = false;
    std::string           m_paletteCategory;

    std::vector<std::string> m_keys, m_actions;

    bool                  m_openNew = false;
    char                  m_newName[64] = {};
    int                   m_newKind = 1;
    std::string           m_newError;
};

} // namespace Sage
