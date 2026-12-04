#pragma once

// Put this file in Editor/Scene/VisualScript/ScriptGraph.h  (replaces the old one)
//
// The data behind the Scripting panel's node view. No ImGui and no window here, so SageCore and the unit tests use it.
//
// ONE script = ONE C# file. The graph is a view of that file:
//   * every method of the class is a "hat" node with its body hanging below it:
//        Event.Start / Update / FixedUpdate / Draw / End / Hit(other)      the methods the engine calls
//        Func.Define                                                       your own methods, every shape of them:
//                                                                            void F()   void F(int a)   int F()   int F(int a, float b)
//   * statements are nodes with a white flow arrow (left: in, right: next), so a method reads as one straight line from
//     left to right. C# blocks (If, For, ForEach, While, DoWhile, Switch) have extra flow pins for their bodies (they
//     hang in a lane below) and a "Next" pin for what comes after them. Return / Break / Continue / Throw end a chain.
//   * every method is its own framed block on the canvas, like a comment box in a material graph.
//   * values are round nodes with a data pin on the right. Their inputs are either typed in or wired from another value.
//     Operators (+ - * / %, == != < > <= >=, && ||, !, - , ?:), Vector2, variables (Get) and calls that return something
//     are all values. A call that returns something and is used as a statement goes through "Evaluate".
//   * variables: the class's fields live in ScriptGraph::variables (outline on the left of the panel); locals are
//     "Declare" nodes; "Set" assigns (= += -= *= /= %= ++ --); "Get" reads any of them by name.
//   * the engine API (the [Blueprint("Category")] functions of SageScriptCore) becomes nodes automatically, see ApiNodes.h.
//   * anything the nodes cannot say stays as "Code" (a statement) or "Expression" (a value): C# text kept exactly.
//
// GenerateMethod() writes a hat's body as C#. ScriptSource.h reads a .cs file into a graph and writes it back.

#include <nlohmann/json.hpp>

#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

    enum class PinType { Flow, Bool, Int, Float, String, Vector2, Entity, Any };

    // Event / Func.Define: a hat (starts a method). Flow: a statement with bodies (If, For ...). Action: a plain statement.
    // Value: an expression with one output.
    enum class NodeKind { Event, Flow, Action, Value };

    struct PinDesc {
        std::string    name;                // identifier used in files; also the label unless `label` is set
        std::string    label;
        PinType        type = PinType::Float;
        std::string    csType;              // the exact C# type of a parameter / variable ("" = derived from `type`)
        nlohmann::json defaultValue;
        std::vector<std::string> choices;   // a drop-down: the value is one of these (operators)
        std::string    suggest;             // string pins: "inputs" (keys / actions), "actions", "vars" (variables in reach)
        bool           acceptsAny = false;  // plugs take every data type
        bool           rawText = false;     // a text pin written into the code as it is (a name, a type)
        bool           optional = false;    // the C# function has a default for it: left out when it still has it
        const std::string& Label() const { return label.empty() ? name : label; }
    };

    struct NodeDesc {
        std::string type;                   // stable id stored in files: "Flow.If", "Entity.Teleport" ...
        std::string title;
        std::string category;               // palette group
        NodeKind    kind = NodeKind::Action;
        std::string subtitle;
        std::string doc;
        bool        flowIn = false;
        std::vector<std::string> flowOuts;      // pin names: "then", "True", "False", "Body", "case0" ...
        std::vector<std::string> flowOutLabels; // what they show (empty = the name); parallel to flowOuts
        std::vector<PinDesc>     inputs;
        std::vector<PinDesc>     outputs;       // values: exactly one; Event / Func.Define: the parameters
        std::string emit;                   // language nodes: C# with {pin} placeholders ({pin:f} forces a float literal)
        std::string call;                   // API nodes: the C# function name
        bool        hasTarget = false;      // API: a method of an object; inputs[0] is "target"
        bool        pure = true;            // values: asking twice gives the same answer (otherwise computed once per run)
        bool        engine = false;         // came from the engine API
        std::string variadic;               // "values": the pins values0, values1 ... take any number of arguments
        int         variadicMin = 1;

        bool IsHat() const { return kind == NodeKind::Event; }
        const std::string& FlowLabel(size_t i) const { return flowOutLabels.size() > i && !flowOutLabels[i].empty() ? flowOutLabels[i] : flowOuts[i]; }
    };

    // The built-in language nodes plus whatever the engine API added (see ApiNodes.h).
    const NodeDesc*              FindNodeDesc(const std::string& type);
    const std::vector<const NodeDesc*>& AllNodeDescPtrs();
    const std::vector<std::string>&     NodeCategories();
    // Replaces the nodes made from the engine API (an empty list removes them).
    void                         SetApiNodes(std::vector<NodeDesc> descs);
    // Which node a call `Name(...)` / `target.Name(...)` is: nullptr when it is not an engine function.
    const NodeDesc*              FindCallDesc(const std::string& name, bool withTarget);

    const char* PinTypeName(PinType type);
    PinType     PinTypeOfCs(const std::string& csType);           // "float" -> Float, "Foo" -> Any
    std::string CsTypeOf(PinType type);                           // Float -> "float"
    bool        IsExprValue(const nlohmann::json& v);             // {"expr": "..."}: C# text instead of a literal
    nlohmann::json MakeExprValue(const std::string& text);
    bool        PinTypesCompatible(PinType from, PinType to);
    bool        PinAccepts(PinType from, const PinDesc& pin);
    std::string PinHelpText(PinType type, bool isOutput);
    std::string HashText(const std::string& text);                // 16 hex digits
    std::string ClassNameFor(const std::string& name);            // a valid C# identifier

    constexpr const char* kFlowInPin = "in";
    constexpr const char* kNext = "then";

    // ---- the graph ------------------------------------------------------------------------------------------------
    struct GraphNode {
        int         id = 0;
        std::string type;
        float       x = 0.0f, y = 0.0f;
        std::map<std::string, nlohmann::json> values;   // typed values of unconnected inputs (missing = the pin's default)
        nlohmann::json config = nlohmann::json::object();   // what makes a node's shape: Func.Define {name, returns, params}, Switch cases ...

        // What keeps code you wrote exactly as written when the graph writes it back:
        std::string lead;       // comment lines right above the statement
        std::string trail;      // a comment after the statement on the same line
        std::string raw;        // the statement as written (statements only)
        std::string rawHash;    // HashText() of what the generator writes for the node: the raw text is used while it matches
        bool        bare = false;   // an if / loop whose body was written without { }

        std::shared_ptr<const NodeDesc> desc;           // resolved from type + config (see ScriptGraph::Refresh)
    };

    struct GraphLink {
        int         from = 0;
        std::string fromPin;
        int         to = 0;
        std::string toPin;
        bool operator==(const GraphLink& o) const { return from == o.from && to == o.to && fromPin == o.fromPin && toPin == o.toPin; }
    };

    struct Diagnostic {
        enum class Severity { Warning, Error };
        Severity    severity = Severity::Warning;
        int         node = 0;               // 0 = the whole graph
        std::string message;
    };

    // A class field. `raw` is the member exactly as written when it was read; it is written back untouched while the
    // other parts still describe the same thing.
    struct Variable {
        std::string name;
        std::string type = "float";
        std::string init;                   // C# text, "" = none
        std::string mods = "private";       // "public", "private", "public const", "static readonly" ...
        std::string doc;                    // leading comment lines
        std::string raw, rawHash;
    };

    struct FuncSig {                        // a method the graph can call
        std::string name, returns = "void", mods;
        struct Param { std::string name, type, defaultValue; };
        std::vector<Param> params;
        bool inGraph = true;                // false: it is in the file but the graph cannot show it
    };

    struct GeneratedMethod {
        std::vector<std::string> lines;     // the body, indented for a method at the left edge (8 spaces)
        std::unordered_map<int, std::vector<int>> nodeLines;   // node id -> 0-based line indexes in `lines`
        std::vector<Diagnostic> diagnostics;
        bool HasErrors() const;
    };

    class ScriptGraph {
    public:
        std::string            name = "NewScript";
        std::vector<GraphNode> nodes;
        std::vector<GraphLink> links;
        std::vector<Variable>  variables;
        std::vector<FuncSig>   externalFuncs;   // methods of the class the graph cannot show (still callable)
        // What the file contained when it was read: a method or field in these lists that is gone from the graph is
        // deleted from the file when it is written (anything else in the file is left alone).
        std::vector<std::string> knownMethods, knownVariables;

        // ---- editing ----
        int  AddNode(const std::string& type, float x, float y, const nlohmann::json& config = nlohmann::json::object());   // 0 if the type does not exist
        void RemoveNode(int id);
        GraphNode*       Find(int id);
        const GraphNode* Find(int id) const;
        // Rebuilds node.desc after its type or config changed (and the call nodes of a changed function).
        void Refresh(int id);
        void RefreshAll();

        bool CanConnect(int from, const std::string& fromPin, int to, const std::string& toPin, std::string* why = nullptr) const;
        bool Connect(int from, const std::string& fromPin, int to, const std::string& toPin, std::string* why = nullptr);
        void RemoveLink(const GraphLink& link);

        const GraphLink* LinkIntoInput(int node, const std::string& pin) const;
        const GraphLink* LinkFromFlowOut(int node, const std::string& pin) const;
        std::vector<int> FlowTargets(int node, const std::string& pin) const;   // in run order (top to bottom on the canvas)
        bool             HasLinkTouching(int node, const std::string& pin) const;
        int              ConsumerCount(int valueNode) const;

        nlohmann::json GetValue(const GraphNode& node, const PinDesc& pin) const;
        void           SetValue(int node, const std::string& pin, nlohmann::json value);

        // ---- functions and names ----
        std::vector<FuncSig>     Functions() const;                 // Func.Define nodes + externalFuncs
        std::vector<std::string> VariablesInReach(int node) const;  // fields, parameters and locals a node can name
        int                      OwnerHat(int node) const;          // the hat a node belongs to (0 = none)
        std::vector<int>         Hats() const;                      // in canvas order (top to bottom)

        // ---- files ----
        nlohmann::json ToJson() const;
        static bool FromJson(const nlohmann::json& doc, ScriptGraph& out, std::string* error = nullptr, std::vector<std::string>* warnings = nullptr);

        // ---- C# ----
        GeneratedMethod GenerateBody(int hat) const;                // the body of one hat, indented for a method at the left edge
        // The whole method: leading comment, signature and body, for a class whose members sit at `indent`.
        std::string     GenerateMethod(int hat, const std::string& indent, GeneratedMethod* body = nullptr) const;
        // The C# of one statement node alone (a compound one with everything inside it, but not what follows it), indented
        // from 0 and joined with \n. This is what a node's rawHash is the hash of.
        std::string     NodeText(int node) const;
        std::string     Signature(int hat) const;                   // "void Heal(int amount)"
        std::string     MethodName(int hat) const;
        static std::string VariableDecl(const Variable& v, const std::string& indent);

        // ---- layout ----
        void AutoLayout();                                          // arranges every hat, its chain and its values
        // Arranges only these hats: one block (frame) per method, stacked top to bottom starting at startY, each one
        // a straight line from left to right.
        void AutoLayoutHats(const std::vector<int>& hats, float startY);
        // The nodes of one method in a fixed order that depends only on the structure (values before the statement that
        // uses them, then the bodies): the same graph read from the same code gives the same list. Used to store layouts.
        std::vector<int> CanonicalOrder(int hat) const;

        // ---- checks ----
        // Problems that are not about one method: unconnected nodes, wrong function names, a function that does not return ...
        std::vector<Diagnostic> Diagnose() const;

        // ---- starters ----
        static ScriptGraph MakeEmpty(const std::string& name);

        int NextId() const { return m_nextId; }
        void SetNextId(int id) { m_nextId = id; }

    private:
        bool ReachesByData(int fromNode, int target) const;
        bool ReachesByFlow(int fromNode, int target) const;
        std::shared_ptr<const NodeDesc> Resolve(const GraphNode& n) const;
        void  LayoutChain(int first, float x, float y, std::set<int>& placed, float& right, float& bottom);
        float LayoutValues(int node, float x, float y, std::set<int>& placed);
        int   ValueLevels(int node, int depth) const;
        int  m_nextId = 1;
    };

    // The shape of a node, for the panel and the auto layout (graph units, 100 % zoom).
    namespace NodeMetrics {
        constexpr float kWidth = 236.0f, kHeader = 32.0f, kRow = 28.0f, kGapX = 64.0f, kGapY = 30.0f;
        int   Rows(const NodeDesc& d);                         // body rows below the header
        float Height(const NodeDesc& d);
    }

    // Config of the dynamic nodes.
    nlohmann::json MakeFuncConfig(const std::string& name, const std::string& returns, const std::vector<FuncSig::Param>& params, const std::string& mods = "");
    nlohmann::json MakeSwitchConfig(const std::vector<std::vector<std::string>>& cases);

} // namespace Sage
