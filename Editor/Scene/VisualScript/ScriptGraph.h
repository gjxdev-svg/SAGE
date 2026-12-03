#pragma once

// Put this file in Editor/Scene/VisualScript/ScriptGraph.h
//
// The data behind the visual ("blueprint") side of the Scripting panel. No ImGui and no window here, so SageCore (and the
// unit tests) can use it.
//
//   - a node library: every node is a description (pins + the C# it turns into). The nodes call the functions that
//     SageScriptCore already exposes with [Blueprint("Category")] (Pressed, AddVelocity, Rumble ...).
//   - ScriptGraph: nodes, links, JSON load / save (Scripts/GameScripts/Blueprints/<Name>.blueprint)
//   - GenerateCSharp(): graph -> the blueprint HALF of a script, "public sealed partial class <Name> : Script"
//     (Blueprints/<Name>.g.cs). Its methods are called Blueprint_Start, Blueprint_Update ...: the hand-written half
//     (<Name>.cs) keeps Start, Update ... and the runtime calls the blueprint one first, then yours. Also which generated lines belong to
//     which node, so the panel can highlight the code of the selected node.

#include <nlohmann/json.hpp>

#include <list>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

    enum class PinType { Flow, Bool, Float, Int, String };

    // Event: starts a chain (Update ...). Flow: branches (If). Action: runs a statement. Value: pure, returns data.
    enum class NodeKind { Event, Flow, Action, Value };

    struct PinDesc {
        std::string    name;
        PinType        type = PinType::Float;
        nlohmann::json defaultValue;      // data inputs only
        std::string    suggest;           // string pins: "inputs" (keys / mouse buttons / actions) or "actions"
        bool           acceptsAny = false; // Print and friends: any value (number, true/false, text) plugs in and is shown
        bool           rawText = false;    // a string pin whose text is written into the code as it is, without quotes (a type name, a variable name)
    };

    struct NodeDesc {
        std::string type;                 // stable id stored in files, e.g. "Physics.AddVelocity"
        std::string title;                // shown on the node
        std::string category;             // palette chip: Events, Logic, Input, Movement, Physics ...
        NodeKind    kind = NodeKind::Action;
        std::string subtitle;             // events: "Every frame"
        std::string doc;                  // one sentence under the graph when the node is selected
        bool        flowIn = false;
        std::vector<std::string> flowOuts;   // "then", or "True" / "False"
        std::vector<PinDesc>     inputs;     // data inputs
        std::vector<PinDesc>     outputs;    // data outputs (value nodes: exactly one)
        std::string emit;                 // event: the method name. Others: C# with {pin} placeholders ({pin:f} forces a float literal)
        // Value nodes only. A pure node gives the same answer every time it is asked within one event run. An impure one (random,
        // Find ...) does not, so the generator computes it ONCE per event run into a local that every consumer shares.
        bool        pure = true;
    };

    const NodeDesc* FindNodeDesc(const std::string& type);   // the built-in library, then the open script's own functions
    const std::vector<NodeDesc>& AllNodeDescs();                          // the built-in library only

    // The methods you wrote in the open script ("My Functions"). ScriptSource finds them in the .cs and registers them when it
    // reads or writes it, so they can be placed as nodes. They are not part of AllNodeDescs(); use AllNodeDescPtrs() to see both.
    // Setting an identical list again changes nothing (pointers stay valid).
    void                         SetUserNodeDescs(std::vector<NodeDesc> descs);
    const std::list<NodeDesc>& UserNodeDescs();
    std::vector<const NodeDesc*> AllNodeDescPtrs();                       // library + the script's own functions
    const std::vector<std::string>& NodeCategories();   // in palette order

    const char* PinTypeName(PinType type);

    // {"expr": "..."}: a value that is C# text, not a literal
    bool IsExprValue(const nlohmann::json& v);
    nlohmann::json MakeExprValue(const std::string& text);

    // Can a value of type 'from' be plugged into a pin of type 'to'? (Int fits a Float pin, nothing else converts.) A pin that
    // acceptsAny (Print) takes every data type.
    bool PinTypesCompatible(PinType from, PinType to);
    bool PinAccepts(PinType from, const PinDesc& pin);

    // Plain-English help for a pin, for its hover tooltip. Examples:
    //   input  Float: "Float input. Accepts a Float or an Int value."
    //   output Bool:  "Bool output. Plugs into a Bool input."
    //   flow  out:    "Flow output. Plugs into the white arrow (flow input) of the node that should run next."
    std::string PinHelpText(PinType type, bool isOutput);

    // The flow input pin of every node that has one.
    constexpr const char* kFlowInPin = "in";

    struct GraphNode {
        int         id = 0;
        std::string type;
        float       x = 0.0f, y = 0.0f;                        // position on the canvas
        // Typed values of unconnected data inputs (missing = the pin's default). A value can also be {"expr": "C# text"}: an
        // expression that was written in the code and has no node. It is emitted exactly as written.
        std::map<std::string, nlohmann::json> values;

        // What keeps the code you wrote byte for byte when the graph writes it back (set when a script is read from its .cs):
        std::string lead;       // comment lines written right above the statement (event nodes: unused)
        std::string trail;      // a comment after the statement on the same line (event nodes: comments at the end of the method)
        std::string raw;        // the statement exactly as written (actions only)
        std::string rawHash;    // HashText() of what the generator would write for it then; the raw text is used while they match
        bool        bare = false;       // an If / For / While whose body was written without { } as one statement: it is written the same way again
    };

    // A short stable hash of a text (16 hex digits). Used to notice that code changed.
    std::string HashText(const std::string& text);

    struct GraphLink {
        int         from = 0;      // node that owns the output (flow out or data out)
        std::string fromPin;
        int         to = 0;        // node that owns the input (flow in or data in)
        std::string toPin;

        bool operator==(const GraphLink& o) const {
            return from == o.from && to == o.to && fromPin == o.fromPin && toPin == o.toPin;
        }
    };

    struct Diagnostic {
        enum class Severity { Warning, Error };
        Severity    severity = Severity::Warning;
        int         node = 0;          // 0 = the whole graph
        std::string message;
    };

    struct GeneratedCode {
        std::string text;
        std::unordered_map<int, std::vector<int>> nodeLines;   // node id -> 0-based line numbers in 'text'
        std::vector<Diagnostic> diagnostics;
        bool HasErrors() const;

        // The inside of each event method ("Start", "Update" ...), indented for a method at the left edge (8 spaces). A method
        // that has an event node but nothing connected is here with no lines. ScriptSource writes these into the script's .cs.
        struct Body {
            std::vector<std::string>                   lines;
            std::unordered_map<int, std::vector<int>>  nodeLines;   // node id -> 0-based line numbers in 'lines'
        };
        std::map<std::string, Body> bodies;
    };

    class ScriptGraph {
    public:
        std::string            name = "NewScript";    // also the C# class name (made a valid identifier on generation)
        std::vector<GraphNode> nodes;
        std::vector<GraphLink> links;

        // ---- editing ------------------------------------------------------------------------------------------------
        int  AddNode(const std::string& type, float x, float y);    // 0 if the type does not exist
        void RemoveNode(int id);                                    // and every link that touches it
        GraphNode* Find(int id);
        const GraphNode* Find(int id) const;

        // 'why' (optional) gets the reason when this returns false.
        bool CanConnect(int from, const std::string& fromPin, int to, const std::string& toPin, std::string* why = nullptr) const;
        // A data input takes one link (connecting again replaces it). A flow output may link to several nodes: they run top to
        // bottom on the canvas. One value output may feed any number of inputs.
        bool Connect(int from, const std::string& fromPin, int to, const std::string& toPin, std::string* why = nullptr);
        void RemoveLink(const GraphLink& link);

        const GraphLink* LinkIntoInput(int node, const std::string& pin) const;
        const GraphLink* LinkFromFlowOut(int node, const std::string& pin) const;   // the first one, if any
        // Every node a flow output leads to, in run order: top to bottom on the canvas (then left to right, then by id).
        std::vector<int> FlowTargets(int node, const std::string& pin) const;
        bool             HasLinkTouching(int node, const std::string& pin) const;

        nlohmann::json GetValue(const GraphNode& node, const PinDesc& pin) const;    // the typed value, or the default
        void           SetValue(int node, const std::string& pin, nlohmann::json value);

        // ---- files --------------------------------------------------------------------------------------------------
        nlohmann::json ToJson() const;
        // Dropped links / unknown nodes are reported in 'warnings'. false only if the document is not a blueprint at all.
        static bool FromJson(const nlohmann::json& doc, ScriptGraph& out, std::string* error = nullptr,
            std::vector<std::string>* warnings = nullptr);

        // ---- C# -----------------------------------------------------------------------------------------------------
        GeneratedCode GenerateCSharp() const;
        static std::string ClassNameFor(const std::string& name);   // a valid C# identifier

        // ---- starters -----------------------------------------------------------------------------------------------
        static ScriptGraph MakeEmpty(const std::string& name);       // just an Update event (Job B3 adds Start)
        static ScriptGraph MakeJumpExample(const std::string& name); // Update -> If (key pressed) -> AddVelocity -> Rumble

    private:
        bool ReachesByData(int fromNode, int target) const;
        bool ReachesByFlow(int fromNode, int target) const;

        int m_nextId = 1;
    };

} // namespace Sage