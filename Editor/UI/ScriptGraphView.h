#pragma once

// Put this file in Editor/UI/ScriptGraphView.h  (ScriptGraphView.cpp next to it; the .cpp goes into the MyEngine target like the other UI/*.cpp)
//
// The node canvas of the Scripting panel. It shows and edits one ScriptGraph (see Scene/VisualScript/ScriptGraph.h) and
// knows nothing about files: the panel turns what changed into C#.
//
//   Looks:  every method (Start, Update, a function ...) is its own framed block, like a comment box in a material graph.
//           Inside it the blocks run in a straight line from left to right, joined by the white flow arrows; drag one next
//           to another's free arrow and it snaps in. If / For / While / Switch hang their bodies in a lane below them and
//           continue to the right with "Next"; values are small nodes to the lower left of the block that uses them.
//   Mouse:  drag a block by its header (a frame by its title bar: the whole method moves).  Drag from a dot to another dot to connect, drop on empty space for a search.
//           Drag empty space to pan, wheel / two fingers to scroll, Ctrl + wheel (Cmd on a Mac) or pinch to zoom.
//           Right-click empty space: add a node.  Right-click a dot: remove its wires.  Shift + drag: select several.
//   Keys:   Delete removes the selection (the block's neighbours are joined up again), Ctrl+D duplicates, Ctrl+Z / Ctrl+Y undo / redo.

#include "Scene/VisualScript/ScriptGraph.h"

#include "imgui.h"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

    class ScriptGraphView {
    public:
        ScriptGraphView();
        ~ScriptGraphView();
        ScriptGraphView(const ScriptGraphView&) = delete;
        ScriptGraphView& operator=(const ScriptGraphView&) = delete;

        struct Result {
            bool codeChanged = false;     // the graph means something else now: the C# has to be written again
            bool layoutChanged = false;   // only positions moved
        };

        // Names offered for input pins (Pressed("...")): actions of controls.input and keys.
        void SetSuggestions(std::vector<std::string> actions, std::vector<std::string> keys) { m_actions = std::move(actions); m_keys = std::move(keys); }

        // A different graph was loaded (another script): selection and undo start over.
        void Reset(const ScriptGraph& g, bool fit);
        // The graph was replaced by a re-read of the code: selection stays where it can.
        void Rebased(const ScriptGraph& g);

        // `diagnostics`: problems to mark on the nodes. `readOnly`: nothing can be edited.
        Result Draw(ScriptGraph& g, const ImVec2& size, const std::vector<Diagnostic>& diagnostics, bool readOnly);

        const std::set<int>& Selection() const { return m_sel; }
        void Select(int id, bool center, const ScriptGraph* g = nullptr);
        void FitView(const ScriptGraph& g);
        bool CanUndo() const { return !m_undo.empty(); }
        bool CanRedo() const { return !m_redo.empty(); }

        // The graph asked for something the panel does: jump to a function's code etc.
        std::function<void(int node)> onSelectionChanged;

    private:
        struct PinRef {
            int         node = 0;
            std::string pin;
            bool        output = false;
            bool        flow = false;
            PinType     type = PinType::Any;
            ImVec2      pos;
            bool Valid() const { return node != 0; }
        };

        struct Geo { ImVec2 min, max; };

        // ---- drawing ----
        void DrawGrid(ImDrawList* dl, const ImVec2& p0, const ImVec2& size) const;
        void DrawNode(ImDrawList* dl, ScriptGraph& g, GraphNode& n, const Geo& geo, Result& out, bool readOnly);
        void CollectMoving(const ScriptGraph& g, int root, bool wholeStack, std::set<int>& out) const;
        bool DrawInputWidget(ScriptGraph& g, GraphNode& n, const PinDesc& pin, const ImVec2& pos, float width, bool readOnly);
        void DrawLinks(ImDrawList* dl, const ScriptGraph& g) const;
        void DrawFrames(ImDrawList* dl, ScriptGraph& g, Result& out, bool readOnly);
        void DrawSidePanel(ScriptGraph& g, const std::vector<Diagnostic>& diags, Result& out, bool readOnly);
        void DrawPalette(ScriptGraph& g, Result& out);
        void DrawPicker(ScriptGraph& g, Result& out);
        void DrawNodeInspector(ScriptGraph& g, Result& out);
        void DrawVariables(ScriptGraph& g, Result& out);
        void DrawFunctions(ScriptGraph& g, Result& out);
        bool DrawCanvas(ScriptGraph& g, Result& out, bool readOnly);
        void DrawToolbar(ScriptGraph& g, Result& out, bool readOnly);

        // ---- geometry ----
        ImVec2 ToScreen(float x, float y) const { return ImVec2(m_origin.x + m_pan.x + x * m_zoom, m_origin.y + m_pan.y + y * m_zoom); }
        ImVec2 ToGraph(const ImVec2& s) const { return ImVec2((s.x - m_origin.x - m_pan.x) / m_zoom, (s.y - m_origin.y - m_pan.y) / m_zoom); }
        Geo    GeoOf(const GraphNode& n) const;
        void   CollectPins(const ScriptGraph& g);
        PinRef FindPin(int node, const std::string& pin, bool output) const;
        int    RowOfInput(const NodeDesc& d, size_t inputIndex) const;
        int    RowOfFlowOut(const NodeDesc& d, size_t index) const;

        // ---- editing ----
        void   RecordEdit(const ScriptGraph& g, const std::string& key);
        void   Undo(ScriptGraph& g, Result& out);
        void   Redo(ScriptGraph& g, Result& out);
        bool   ConnectSmart(ScriptGraph& g, const PinRef& a, const PinRef& b, std::string* why);
        void   DeleteNodes(ScriptGraph& g, const std::set<int>& ids);
        void   DuplicateSelection(ScriptGraph& g);
        int    AddFromPalette(ScriptGraph& g, int paletteIndex, const ImVec2& at);
        void   TrySnap(ScriptGraph& g, int node, Result& out);
        void   SetSelection(std::set<int> sel);
        void   RenameFunction(ScriptGraph& g, int hat, const std::string& newName);
        std::string UniqueFunctionName(const ScriptGraph& g, const std::string& base) const;
        std::string UniqueVariableName(const ScriptGraph& g, const std::string& base) const;
        void   Normalize(ScriptGraph& g);
        void   Status(const std::string& text) { m_status = text; m_statusUntil = ImGui::GetTime() + 4.0; }

        struct PaletteItem {
            std::string label, category, doc, type, search;
            std::string labelLower, categoryLower, docLower, key;
            nlohmann::json config = nlohmann::json::object();
        };
        struct PaletteHit { int item = 0; int score = 0; std::vector<int> marks; };   // marks: indexes of the label's letters that matched
        void RunPaletteSearch(const ScriptGraph& g);
        static int SearchCallback(ImGuiInputTextCallbackData* data);
        void BuildPalette(const ScriptGraph& g);

        // ---- state ----
        ImVec2 m_origin{ 0, 0 };     // top-left of the canvas on screen
        ImVec2 m_size{ 0, 0 };
        ImVec2 m_pan{ 40, 40 };
        float  m_zoom = 1.0f;
        bool   m_fitPending = false;
        std::set<int> m_sel;
        int    m_hoverNode = 0;
        std::vector<PinRef> m_pins;
        std::unordered_map<int, Geo> m_geo;
        std::unordered_map<std::string, size_t> m_pinIndex;   // "node|pin|out" -> index in m_pins
        bool   m_panning = false;
        float  m_panTravel = 0.0f;
        bool   m_dragDetached = false;
        // frames (one per method)
        size_t m_ownKey = 0;
        std::map<int, std::vector<int>> m_owned;
        int    m_frameDrag = 0;
        ImVec2 m_frameStart{ 0, 0 };
        bool   m_frameMoved = false;
        std::vector<std::pair<int, ImVec2>> m_frameOrigins;
        PinRef m_hoverPin;
        PinRef m_linkFrom;           // dragging a wire
        bool   m_linking = false;
        std::string m_linkWhy;
        // dragging nodes
        int    m_dragNode = 0;
        ImVec2 m_dragStart{ 0, 0 };
        std::vector<std::pair<int, ImVec2>> m_dragOrigins;
        bool   m_dragMoved = false;
        // marquee
        bool   m_marquee = false;
        ImVec2 m_marqueeStart{ 0, 0 };
        // palette
        bool   m_openPalette = false;
        ImVec2 m_paletteAt{ 0, 0 };
        ImVec2 m_palettePopupAt{ 0, 0 };
        PinRef m_paletteFrom;        // the wire that was dropped on empty space
        std::vector<PaletteItem> m_palette;
        int    m_paletteVersion = -1;
        char   m_search[64] = {};
        std::string m_palQuery;
        std::vector<PaletteHit> m_palHits;
        int    m_palSel = 0;
        int    m_palRecentCount = 0;
        bool   m_palScroll = false;
        std::string m_ghost;
        std::vector<std::string> m_recent;   // keys of the nodes added last
        // undo
        std::vector<nlohmann::json> m_undo, m_redo;
        std::string m_lastKey;
        double m_lastKeyTime = 0.0;
        // side panel
        bool   m_showSide = true;
        float  m_sideWidth = 290.0f;
        int    m_sideTab = 0;
        // suggestions
        std::vector<std::string> m_actions, m_keys;
        int    m_pickNode = 0;
        std::string m_pickPin;
        bool   m_openPick = false;
        std::vector<std::string> m_pickItems;
        // errors by node
        std::map<int, std::string> m_problem;
        std::map<int, bool>        m_problemIsError;
        std::string m_status;
        double m_statusUntil = 0.0;
        int    m_graphNodeCount = 0;
        std::vector<int> m_openFuncParams;
    };

} // namespace Sage
