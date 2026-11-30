#pragma once

// Put this file in Editor/UI/VisualScriptPanel.h
//
// Visual scripting: a node graph that is turned into a real C# ScriptBehaviour. The graph is saved as
// Scripts/GameScripts/Visual/<Name>.vscript.json and the generated class as <Name>.g.cs next to it, so the normal
// "Build scripts" step compiles it and the game hot reloads it. The code pane under the graph shows exactly what is
// generated and highlights the lines of the selected node.
//
//   Graph:  Update --> If --> AddVelocity          (white arrows = what runs, in order)
//                      ^ Condition  <-- ActionPressed("Game.Jump")      (colored dots = values flowing in)
//   Code:   if (Input.WasPressed("Game.Jump")) { Entity.Velocity += new Vector2(0f, 12f); }

#include "UI/ImGuiStd.h"

#include "imgui.h"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace Sage {
namespace vs {

// ---- node catalog -----------------------------------------------------------------------------------------------
enum class PinKind { Exec, Float, Bool };
enum class ParamKind { None, Text, Choice, Number };

enum class NodeType {
    Start, Update, FixedUpdate,
    If,
    ActionPressed, ActionDown, Axis,
    AddVelocity, SetVelocity, IsGrounded, VelocityX, VelocityY,
    Rotate, Teleport,
    FlipSprite,
    CameraFollow, CameraZoom,
    Number, Compare, Not, And, Or, Multiply, Add,
    Log, DestroySelf, RestartLevel,
};

struct PinDef {
    const char* name;
    PinKind     kind;
    float       def;   // value when nothing is connected
};

struct NodeDef {
    NodeType                  type;
    const char*               key;        // stable name in the saved file
    const char*               title;
    const char*               category;
    ImU32                     header;
    std::vector<PinDef>       in, out;
    ParamKind                 param = ParamKind::None;
    const char*               paramLabel = "";
    const char*               paramDefault = "";
    std::vector<const char*>  choices;
    const char*               description = "";
};

inline const std::vector<NodeDef>& Defs() {
    static const std::vector<NodeDef> defs = [] {
        const ImU32 kEvent = IM_COL32(125, 34, 34, 255), kFlow = IM_COL32(70, 70, 76, 255),
                    kData = IM_COL32(32, 66, 128, 255), kAction = IM_COL32(32, 98, 52, 255),
                    kMath = IM_COL32(88, 56, 128, 255), kGame = IM_COL32(32, 98, 108, 255);
        const PinKind E = PinKind::Exec, F = PinKind::Float, B = PinKind::Bool;
        std::vector<NodeDef> d;
        auto add = [&](NodeDef n) { d.push_back(std::move(n)); };

        add({ NodeType::Start, "Start", "Start", "Events", kEvent, {}, { { "On start", E, 0 } }, ParamKind::None, "", "", {},
              "Runs once, when the script starts." });
        add({ NodeType::Update, "Update", "Update", "Events", kEvent, {}, { { "Every frame", E, 0 } }, ParamKind::None, "", "", {},
              "Runs every frame. Read one-shot input (pressed / released) here." });
        add({ NodeType::FixedUpdate, "FixedUpdate", "Fixed Update", "Events", kEvent, {}, { { "60 times a second", E, 0 } }, ParamKind::None, "", "", {},
              "Runs at the fixed physics rate, right after each physics step." });

        add({ NodeType::If, "If", "If", "Flow", kFlow, { { "", E, 0 }, { "Condition", B, 0 } },
              { { "True", E, 0 }, { "False", E, 0 } }, ParamKind::None, "", "", {},
              "Runs True when the condition is on, otherwise False." });

        add({ NodeType::ActionPressed, "ActionPressed", "Was Pressed", "Input", kData, {}, { { "Pressed", B, 0 } },
              ParamKind::Text, "action", "Game.Jump", {},
              "True on the frame the input action was pressed. Actions are bound in C++ (Game.Jump, Game.Restart ...)." });
        add({ NodeType::ActionDown, "ActionDown", "Is Held", "Input", kData, {}, { { "Held", B, 0 } },
              ParamKind::Text, "action", "Game.Jump", {}, "True while the input action is held down." });
        add({ NodeType::Axis, "Axis", "Axis", "Input", kData, {}, { { "Value", F, 0 } },
              ParamKind::Text, "action", "Game.Move", {}, "The value of an axis action, from -1 to 1." });

        add({ NodeType::AddVelocity, "AddVelocity", "Add Velocity", "Physics", kAction,
              { { "", E, 0 }, { "x", F, 0 }, { "y", F, 12 } }, { { "", E, 0 } }, ParamKind::None, "", "", {},
              "Pushes this object by this much speed. Upward speed makes it jump." });
        add({ NodeType::SetVelocity, "SetVelocity", "Set Velocity", "Physics", kAction,
              { { "", E, 0 }, { "x", F, 0 }, { "y", F, 0 } }, { { "", E, 0 } }, ParamKind::None, "", "", {},
              "Replaces this object's speed." });
        add({ NodeType::IsGrounded, "IsGrounded", "Is Grounded", "Physics", kData, {}, { { "Grounded", B, 0 } },
              ParamKind::None, "", "", {}, "True while this object stands on something." });
        add({ NodeType::VelocityX, "VelocityX", "Velocity X", "Physics", kData, {}, { { "Speed", F, 0 } },
              ParamKind::None, "", "", {}, "Horizontal speed of this object." });
        add({ NodeType::VelocityY, "VelocityY", "Velocity Y", "Physics", kData, {}, { { "Speed", F, 0 } },
              ParamKind::None, "", "", {}, "Vertical speed of this object (positive is up)." });

        add({ NodeType::Rotate, "Rotate", "Rotate", "Movement", kAction, { { "", E, 0 }, { "speed", F, 2 } }, { { "", E, 0 } },
              ParamKind::None, "", "", {}, "Spins this object. Speed is in radians per second." });
        add({ NodeType::Teleport, "Teleport", "Teleport", "Movement", kAction,
              { { "", E, 0 }, { "x", F, 0 }, { "y", F, 0 } }, { { "", E, 0 } }, ParamKind::None, "", "", {},
              "Moves this object to a world position and stops it." });

        add({ NodeType::FlipSprite, "FlipSprite", "Flip Sprite", "Sprites", kAction, { { "", E, 0 }, { "flip", B, 0 } }, { { "", E, 0 } },
              ParamKind::None, "", "", {}, "Mirrors this object's sprite left to right." });

        add({ NodeType::CameraFollow, "CameraFollow", "Camera Follow", "Camera", kAction, { { "", E, 0 }, { "speed", F, 8 } }, { { "", E, 0 } },
              ParamKind::None, "", "", {}, "Smoothly moves the camera toward this object." });
        add({ NodeType::CameraZoom, "CameraZoom", "Camera Zoom", "Camera", kAction, { { "", E, 0 }, { "height", F, 10 } }, { { "", E, 0 } },
              ParamKind::None, "", "", {}, "Sets how many world units the camera sees vertically." });

        add({ NodeType::Number, "Number", "Number", "Math", kMath, {}, { { "Value", F, 0 } }, ParamKind::Number, "value", "", {},
              "A fixed number." });
        add({ NodeType::Compare, "Compare", "Compare", "Math", kMath, { { "a", F, 0 }, { "b", F, 0 } }, { { "Result", B, 0 } },
              ParamKind::Choice, "is", "", { ">", "<", ">=", "<=", "==", "!=" }, "Compares two numbers." });
        add({ NodeType::Not, "Not", "Not", "Math", kMath, { { "value", B, 0 } }, { { "Result", B, 0 } }, ParamKind::None, "", "", {},
              "Turns on into off and off into on." });
        add({ NodeType::And, "And", "And", "Math", kMath, { { "a", B, 0 }, { "b", B, 0 } }, { { "Result", B, 0 } }, ParamKind::None, "", "", {},
              "On only when both inputs are on." });
        add({ NodeType::Or, "Or", "Or", "Math", kMath, { { "a", B, 0 }, { "b", B, 0 } }, { { "Result", B, 0 } }, ParamKind::None, "", "", {},
              "On when at least one input is on." });
        add({ NodeType::Multiply, "Multiply", "Multiply", "Math", kMath, { { "a", F, 1 }, { "b", F, 1 } }, { { "Result", F, 0 } }, ParamKind::None, "", "", {},
              "a times b." });
        add({ NodeType::Add, "Add", "Add", "Math", kMath, { { "a", F, 0 }, { "b", F, 0 } }, { { "Result", F, 0 } }, ParamKind::None, "", "", {},
              "a plus b." });

        add({ NodeType::Log, "Log", "Log", "Game", kGame, { { "", E, 0 } }, { { "", E, 0 } }, ParamKind::Text, "message", "Hello", {},
              "Writes a line to the Console." });
        add({ NodeType::DestroySelf, "DestroySelf", "Destroy Self", "Game", kGame, { { "", E, 0 } }, { { "", E, 0 } }, ParamKind::None, "", "", {},
              "Removes this object from the scene." });
        add({ NodeType::RestartLevel, "RestartLevel", "Restart Level", "Game", kGame, { { "", E, 0 } }, { { "", E, 0 } }, ParamKind::None, "", "", {},
              "Restarts the level from the beginning." });
        return d;
    }();
    return defs;
}

inline const NodeDef* FindDef(NodeType type) {
    for (const NodeDef& d : Defs()) if (d.type == type) return &d;
    return nullptr;
}
inline const NodeDef* FindDef(const std::string& key) {
    for (const NodeDef& d : Defs()) if (key == d.key) return &d;
    return nullptr;
}

// ---- graph ------------------------------------------------------------------------------------------------------
struct Node {
    int                id = 0;
    NodeType           type = NodeType::Update;
    float              x = 0.0f, y = 0.0f;   // position in "units" (1 unit = one UI row height), so it scales with DPI
    std::vector<float> in;                   // value of every unconnected input pin
    std::string        text;
    int                choice = 0;
    float              number = 0.0f;
};

struct Link {
    int fromNode, fromPin;   // output pin
    int toNode, toPin;       // input pin
};

struct Graph {
    std::string       name = "PlayerBlueprint";
    std::vector<Node> nodes;
    std::vector<Link> links;
    int               nextId = 1;

    Node* Find(int id) {
        for (Node& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }
    const Node* Find(int id) const {
        for (const Node& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }
    int FindLinkToInput(int node, int pin) const {
        for (size_t i = 0; i < links.size(); ++i)
            if (links[i].toNode == node && links[i].toPin == pin) return static_cast<int>(i);
        return -1;
    }
    int FindLinkFromOutput(int node, int pin) const {
        for (size_t i = 0; i < links.size(); ++i)
            if (links[i].fromNode == node && links[i].fromPin == pin) return static_cast<int>(i);
        return -1;
    }

    Node& AddNode(NodeType type, float x, float y) {
        const NodeDef* def = FindDef(type);
        Node n;
        n.id = nextId++;
        n.type = type;
        n.x = x;
        n.y = y;
        for (const PinDef& p : def->in) n.in.push_back(p.def);
        n.text = def->paramDefault;
        nodes.push_back(std::move(n));
        return nodes.back();
    }

    void RemoveLinksOf(int node) {
        links.erase(std::remove_if(links.begin(), links.end(),
                                   [&](const Link& l) { return l.fromNode == node || l.toNode == node; }), links.end());
    }
    void RemoveNode(int id) {
        RemoveLinksOf(id);
        nodes.erase(std::remove_if(nodes.begin(), nodes.end(), [&](const Node& n) { return n.id == id; }), nodes.end());
    }

    bool CanConnect(int outNode, int outPin, int inNode, int inPin) const {
        if (outNode == inNode) return false;
        const Node* a = Find(outNode);
        const Node* b = Find(inNode);
        if (!a || !b) return false;
        const NodeDef* da = FindDef(a->type);
        const NodeDef* db = FindDef(b->type);
        if (outPin < 0 || outPin >= static_cast<int>(da->out.size())) return false;
        if (inPin < 0 || inPin >= static_cast<int>(db->in.size())) return false;
        return da->out[static_cast<size_t>(outPin)].kind == db->in[static_cast<size_t>(inPin)].kind;
    }

    bool Connect(int outNode, int outPin, int inNode, int inPin) {
        if (!CanConnect(outNode, outPin, inNode, inPin)) return false;
        const int existingIn = FindLinkToInput(inNode, inPin);
        if (existingIn >= 0) links.erase(links.begin() + existingIn);
        const Node* a = Find(outNode);
        if (FindDef(a->type)->out[static_cast<size_t>(outPin)].kind == PinKind::Exec) {   // a "what runs next" arrow has one target
            const int existingOut = FindLinkFromOutput(outNode, outPin);
            if (existingOut >= 0) links.erase(links.begin() + existingOut);
        }
        links.push_back({ outNode, outPin, inNode, inPin });
        return true;
    }
};

// ---- save / load ------------------------------------------------------------------------------------------------
inline nlohmann::json ToJson(const Graph& g) {
    nlohmann::json doc = nlohmann::json::object();
    doc["format"] = "sage.visualscript";
    doc["version"] = 1;
    doc["name"] = g.name;
    nlohmann::json nodes = nlohmann::json::array();
    for (const Node& n : g.nodes) {
        nlohmann::json j = nlohmann::json::object();
        j["id"] = n.id;
        j["type"] = FindDef(n.type)->key;
        j["x"] = n.x;
        j["y"] = n.y;
        j["in"] = n.in;
        j["text"] = n.text;
        j["choice"] = n.choice;
        j["number"] = n.number;
        nodes.push_back(std::move(j));
    }
    doc["nodes"] = std::move(nodes);
    nlohmann::json links = nlohmann::json::array();
    for (const Link& l : g.links) links.push_back({ { "from", l.fromNode }, { "fromPin", l.fromPin }, { "to", l.toNode }, { "toPin", l.toPin } });
    doc["links"] = std::move(links);
    return doc;
}

inline bool FromJson(Graph& g, const nlohmann::json& doc) {
    if (!doc.is_object() || doc.value("format", std::string()) != "sage.visualscript") return false;
    Graph out;
    out.name = doc.value("name", std::string("VisualScript"));
    if (doc.contains("nodes") && doc["nodes"].is_array()) {
        for (const nlohmann::json& j : doc["nodes"]) {
            const NodeDef* def = FindDef(j.value("type", std::string()));
            if (!def) continue;   // unknown node type: skipped (its links are dropped below)
            Node n;
            n.id = j.value("id", 0);
            if (n.id <= 0 || out.Find(n.id)) continue;
            n.type = def->type;
            n.x = j.value("x", 0.0f);
            n.y = j.value("y", 0.0f);
            for (const PinDef& p : def->in) n.in.push_back(p.def);
            if (j.contains("in") && j["in"].is_array())
                for (size_t i = 0; i < j["in"].size() && i < n.in.size(); ++i)
                    if (j["in"][i].is_number()) n.in[i] = j["in"][i].get<float>();
            n.text = j.value("text", std::string(def->paramDefault));
            n.choice = j.value("choice", 0);
            n.number = j.value("number", 0.0f);
            out.nextId = std::max(out.nextId, n.id + 1);
            out.nodes.push_back(std::move(n));
        }
    }
    if (doc.contains("links") && doc["links"].is_array()) {
        for (const nlohmann::json& j : doc["links"])
            out.Connect(j.value("from", 0), j.value("fromPin", 0), j.value("to", 0), j.value("toPin", 0));
    }
    g = std::move(out);
    return true;
}

// ---- C# generation ----------------------------------------------------------------------------------------------
inline std::string Sanitize(const std::string& name) {
    std::string s;
    for (char c : name) if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') s += c;
    if (s.empty()) s = "VisualScript";
    if (std::isdigit(static_cast<unsigned char>(s[0]))) s.insert(s.begin(), '_');
    return s;
}

inline std::string FloatLiteral(float v) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.6g", static_cast<double>(v));
    return std::string(buf) + "f";
}

inline std::string Escape(const std::string& s) {
    std::string r;
    for (char c : s) {
        if (c == '\\' || c == '"') { r += '\\'; r += c; }
        else if (c == '\n') r += "\\n";
        else if (c != '\r') r += c;
    }
    return r;
}

struct Generated {
    std::vector<std::string> lines;
    std::vector<int>         lineNode;   // node that produced each line (0 = none), to highlight it in the code pane
    std::string Text() const {
        std::string t;
        for (const std::string& l : lines) { t += l; t += '\n'; }
        return t;
    }
};

class CodeGen {
public:
    explicit CodeGen(const Graph& g) : m_g(g) {}

    Generated Run() {
        const std::string cls = Sanitize(m_g.name);
        Line(0, "// <auto-generated> by the SAGE Visual Scripting panel. Edit the graph, not this file.");
        Line(0, "using System.Numerics;");
        Line(0, "using Sage;");
        Line(0, "");
        Line(0, "public sealed class " + cls + " : ScriptBehaviour");
        Line(0, "{");

        bool first = true;
        Method(NodeType::Start,       "public override void OnStart()",               first);
        Method(NodeType::Update,      "public override void OnUpdate(float dt)",      first);
        Method(NodeType::FixedUpdate, "public override void OnFixedUpdate(float dt)", first);
        if (first) Line(1, "// Add an Update node to start.");

        Line(0, "}");
        return std::move(m_out);
    }

private:
    void Line(int indent, const std::string& text, int node = 0) {
        m_out.lines.push_back(std::string(static_cast<size_t>(indent) * 4, ' ') + text);
        m_out.lineNode.push_back(node);
    }

    void Method(NodeType event, const char* signature, bool& first) {
        std::vector<const Node*> events;
        for (const Node& n : m_g.nodes) if (n.type == event) events.push_back(&n);
        if (events.empty()) return;
        std::sort(events.begin(), events.end(), [](const Node* a, const Node* b) { return a->y < b->y; });

        if (!first) Line(0, "");
        first = false;
        Line(1, signature, events[0]->id);
        Line(1, "{");
        const size_t bodyStart = m_out.lines.size();
        for (const Node* e : events) {
            m_budget = 200;
            Chain(NextOf(e->id, 0), 2);
        }
        if (event == NodeType::Start) {   // OnStart has no frame time; nodes that use dt get a harmless zero
            bool usesDt = false;
            for (size_t i = bodyStart; i < m_out.lines.size(); ++i)
                if (m_out.lines[i].find("dt") != std::string::npos) usesDt = true;
            if (usesDt) {
                m_out.lines.insert(m_out.lines.begin() + static_cast<std::ptrdiff_t>(bodyStart), std::string(8, ' ') + "const float dt = 0f;");
                m_out.lineNode.insert(m_out.lineNode.begin() + static_cast<std::ptrdiff_t>(bodyStart), 0);
            }
        }
        if (m_out.lines.size() == bodyStart) Line(2, "// Connect nodes to the " + std::string(FindDef(event)->title) + " node.");
        Line(1, "}");
    }

    int NextOf(int node, int outPin) const {
        const int li = m_g.FindLinkFromOutput(node, outPin);
        return li < 0 ? 0 : m_g.links[static_cast<size_t>(li)].toNode;
    }

    void Chain(int nodeId, int indent) {
        while (nodeId != 0) {
            if (--m_budget < 0) { Line(indent, "// (stopped: this graph loops back on itself)"); return; }
            const Node* n = m_g.Find(nodeId);
            if (!n) return;
            if (n->type == NodeType::If) {
                Line(indent, "if (" + Input(*n, 1, 0) + ")", n->id);
                Line(indent, "{");
                Chain(NextOf(n->id, 0), indent + 1);
                Line(indent, "}");
                const int falseTarget = NextOf(n->id, 1);
                if (falseTarget != 0) {
                    Line(indent, "else");
                    Line(indent, "{");
                    Chain(falseTarget, indent + 1);
                    Line(indent, "}");
                }
                return;
            }
            Line(indent, Statement(*n), n->id);
            nodeId = NextOf(n->id, 0);
        }
    }

    std::string Statement(const Node& n) const {
        switch (n.type) {
            case NodeType::AddVelocity: return "Entity.Velocity += new Vector2(" + Input(n, 1, 0) + ", " + Input(n, 2, 0) + ");";
            case NodeType::SetVelocity: return "Entity.Velocity = new Vector2(" + Input(n, 1, 0) + ", " + Input(n, 2, 0) + ");";
            case NodeType::Rotate:      return "Entity.Rotation += " + Input(n, 1, 0) + " * dt;";
            case NodeType::Teleport:    return "Entity.Teleport(new Vector2(" + Input(n, 1, 0) + ", " + Input(n, 2, 0) + "));";
            case NodeType::FlipSprite:  return "Entity.SetSpriteFlipX(" + Input(n, 1, 0) + ");";
            case NodeType::CameraFollow:
                return "Camera.Follow(new Vector2(Entity.Position.X, Entity.Position.Y), dt, " + Input(n, 1, 0) + ");";
            case NodeType::CameraZoom:  return "Camera.SetOrthoHeight(" + Input(n, 1, 0) + ");";
            case NodeType::Log:         return "Log.Info(\"" + Escape(n.text) + "\");";
            case NodeType::DestroySelf: return "Entity.Destroy();";
            case NodeType::RestartLevel: return "Host.RequestRestart();";
            default:                    return "// " + std::string(FindDef(n.type)->title);
        }
    }

    // The C# expression that feeds input pin 'pin' of node n: a connected node's value, or the typed-in constant.
    std::string Input(const Node& n, int pin, int depth) const {
        const NodeDef* def = FindDef(n.type);
        const int li = m_g.FindLinkToInput(n.id, pin);
        if (li >= 0 && depth < 32) {
            const Link& l = m_g.links[static_cast<size_t>(li)];
            if (const Node* src = m_g.Find(l.fromNode)) return Value(*src, depth + 1);
        }
        const float v = static_cast<size_t>(pin) < n.in.size() ? n.in[static_cast<size_t>(pin)] : 0.0f;
        return def->in[static_cast<size_t>(pin)].kind == PinKind::Bool ? (v > 0.5f ? "true" : "false") : FloatLiteral(v);
    }

    std::string Value(const Node& n, int depth) const {
        const NodeDef* def = FindDef(n.type);
        switch (n.type) {
            case NodeType::ActionPressed: return "Input.WasPressed(\"" + Escape(n.text) + "\")";
            case NodeType::ActionDown:    return "Input.IsDown(\"" + Escape(n.text) + "\")";
            case NodeType::Axis:          return "Input.GetAxis(\"" + Escape(n.text) + "\")";
            case NodeType::IsGrounded:    return "Entity.IsGrounded";
            case NodeType::VelocityX:     return "Entity.Velocity.X";
            case NodeType::VelocityY:     return "Entity.Velocity.Y";
            case NodeType::Number:        return FloatLiteral(n.number);
            case NodeType::Compare: {
                const std::vector<const char*>& ops = def->choices;
                const char* op = (n.choice >= 0 && static_cast<size_t>(n.choice) < ops.size()) ? ops[static_cast<size_t>(n.choice)] : ">";
                return "(" + Input(n, 0, depth) + " " + op + " " + Input(n, 1, depth) + ")";
            }
            case NodeType::Not:      return "!(" + Input(n, 0, depth) + ")";
            case NodeType::And:      return "(" + Input(n, 0, depth) + " && " + Input(n, 1, depth) + ")";
            case NodeType::Or:       return "(" + Input(n, 0, depth) + " || " + Input(n, 1, depth) + ")";
            case NodeType::Multiply: return "(" + Input(n, 0, depth) + " * " + Input(n, 1, depth) + ")";
            case NodeType::Add:      return "(" + Input(n, 0, depth) + " + " + Input(n, 1, depth) + ")";
            default:                 return "default";
        }
    }

    const Graph& m_g;
    Generated    m_out;
    int          m_budget = 200;
};

inline Generated Generate(const Graph& g) { return CodeGen(g).Run(); }

inline Graph DefaultGraph() {
    Graph g;
    g.name = "PlayerBlueprint";
    const int u = g.AddNode(NodeType::Update, 1.0f, 1.0f).id;
    const int b = g.AddNode(NodeType::If, 8.0f, 1.0f).id;
    const int j = g.AddNode(NodeType::AddVelocity, 15.0f, 1.0f).id;
    const int k = g.AddNode(NodeType::ActionPressed, 8.0f, 6.5f).id;
    g.Connect(u, 0, b, 0);
    g.Connect(b, 0, j, 0);
    g.Connect(k, 0, b, 1);
    return g;
}

} // namespace vs

// ---- the panel --------------------------------------------------------------------------------------------------
class VisualScriptPanel {
public:
    std::function<void()>                                 onBuild;
    std::function<bool()>                                 isBuilding;
    std::function<void(const std::filesystem::path&)>     onOpenCode;      // show the generated .cs in the Script Editor
    std::function<void(const std::filesystem::path&)>     onGenerated;     // a .g.cs was written
    std::function<bool(const std::string& className)>     onAttach;        // add a Script component to the selected entity

    // scriptsDir = Scripts/GameScripts (the graphs live in <scriptsDir>/Visual)
    explicit VisualScriptPanel(std::filesystem::path scriptsDir) : m_dir(std::move(scriptsDir) / "Visual") {
        m_graph = vs::DefaultGraph();
        m_savedJson = vs::ToJson(m_graph).dump();
        RefreshList();
    }

    void Draw() {
        const float u = ImGui::GetFrameHeight();
        DrawToolbar(u);

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float codeH = std::max(u * 6.0f, avail.y * 0.36f);
        const float canvasH = std::max(u * 6.0f, avail.y - codeH - ImGui::GetStyle().ItemSpacing.y);
        DrawCanvas(u, canvasH);
        DrawCode(u);
    }

private:
    // ---- geometry ---------------------------------------------------------------------------------------------
    struct Geo { ImVec2 min, max; float headerH, rowH; };
    struct PinHit { int node; int pin; bool output; vs::PinKind kind; ImVec2 pos; };

    static ImVec2 V2Add(ImVec2 a, ImVec2 b) { return ImVec2(a.x + b.x, a.y + b.y); }
    static ImVec2 V2Sub(ImVec2 a, ImVec2 b) { return ImVec2(a.x - b.x, a.y - b.y); }

    static ImU32 PinColor(vs::PinKind k) {
        switch (k) {
            case vs::PinKind::Exec:  return IM_COL32(235, 235, 235, 255);
            case vs::PinKind::Float: return IM_COL32(120, 215, 135, 255);
            default:                 return IM_COL32(242, 112, 112, 255);
        }
    }

    Geo NodeGeo(const vs::Node& n, const vs::NodeDef& def, ImVec2 origin, float u) const {
        const int rows = std::max<int>(1, std::max<int>(static_cast<int>(def.in.size()), static_cast<int>(def.out.size()))) +
                         (def.param != vs::ParamKind::None ? 1 : 0);
        Geo g;
        g.headerH = u * 1.5f;
        g.rowH = u * 1.35f;
        g.min = V2Add(origin, ImVec2(n.x * u, n.y * u));
        g.max = V2Add(g.min, ImVec2(u * 12.5f, g.headerH + static_cast<float>(rows) * g.rowH + u * 0.35f));
        return g;
    }

    ImVec2 PinPos(const Geo& g, int row, bool output) const {
        return ImVec2(output ? g.max.x : g.min.x, g.min.y + g.headerH + (static_cast<float>(row) + 0.5f) * g.rowH);
    }

    // ---- drawing helpers --------------------------------------------------------------------------------------
    static ImVec2 Bezier(ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d, float t) {
        const float s = 1.0f - t;
        const float w0 = s * s * s, w1 = 3 * s * s * t, w2 = 3 * s * t * t, w3 = t * t * t;
        return ImVec2(w0 * a.x + w1 * b.x + w2 * c.x + w3 * d.x, w0 * a.y + w1 * b.y + w2 * c.y + w3 * d.y);
    }

    static void DrawLink(ImDrawList* dl, ImVec2 a, ImVec2 b, vs::PinKind kind, bool highlight, float u) {
        const float reach = std::max(u * 3.0f, std::fabs(b.x - a.x) * 0.5f);
        const ImVec2 c1(a.x + reach, a.y), c2(b.x - reach, b.y);
        const ImU32 col = highlight ? IM_COL32(120, 180, 255, 255) : PinColor(kind);
        if (kind == vs::PinKind::Exec) {
            dl->AddBezierCubic(a, c1, c2, b, col, std::max(2.0f, u * 0.12f));
        } else {   // dashed, like a wire that carries a value
            const int segments = 48;
            ImVec2 prev = a;
            for (int i = 1; i <= segments; ++i) {
                const ImVec2 p = Bezier(a, c1, c2, b, static_cast<float>(i) / static_cast<float>(segments));
                if (i % 2 == 1) dl->AddLine(prev, p, col, std::max(1.5f, u * 0.09f));
                prev = p;
            }
        }
    }

    static void DrawPin(ImDrawList* dl, ImVec2 p, vs::PinKind kind, bool connected, float u) {
        const ImU32 col = PinColor(kind);
        const float r = u * 0.3f;
        if (kind == vs::PinKind::Exec) {
            const ImVec2 a(p.x - r, p.y - r * 1.1f), b(p.x - r, p.y + r * 1.1f), c(p.x + r * 1.1f, p.y);
            if (connected) dl->AddTriangleFilled(a, b, c, col);
            else           dl->AddTriangle(a, b, c, col, 1.5f);
        } else {
            if (connected) dl->AddCircleFilled(p, r, col);
            else           { dl->AddCircleFilled(p, r, IM_COL32(30, 30, 34, 255)); dl->AddCircle(p, r, col, 0, 1.8f); }
        }
    }

    // ---- toolbar ----------------------------------------------------------------------------------------------
    void DrawToolbar(float u) {
        ImGui::SetNextItemWidth(u * 11.0f);
        if (InputTextStd("##vsname", &m_graph.name)) m_dirty = true;
        ImGui::SameLine();
        ImGui::TextDisabled("%s", m_dirty ? "(unsaved)" : "");
        ImGui::SameLine();

        static const char* kCategories[] = { "Events", "Flow", "Input", "Movement", "Physics", "Sprites", "Camera", "Math", "Game" };
        for (const char* cat : kCategories) {
            if (ImGui::SmallButton(cat)) { m_chipCategory = cat; ImGui::OpenPopup("##chip"); }
            ImGui::SameLine();
        }
        ImGui::NewLine();

        if (ImGui::BeginPopup("##chip")) {
            for (const vs::NodeDef& d : vs::Defs()) {
                if (std::string(d.category) != m_chipCategory) continue;
                if (ImGui::MenuItem(d.title)) AddNodeAtView(d.type);
            }
            ImGui::EndPopup();
        }

        if (ImGui::Button("Save & Generate")) Save();
        ImGui::SameLine();
        const bool building = isBuilding && isBuilding();
        if (!onBuild || building) ImGui::BeginDisabled();
        if (ImGui::Button(building ? "Building..." : "Build scripts")) onBuild();
        if (!onBuild || building) ImGui::EndDisabled();
        ImGui::SameLine();
        if (!onAttach) ImGui::BeginDisabled();
        if (ImGui::Button("Attach to selected")) {
            const std::string cls = vs::Sanitize(m_graph.name);
            m_status = onAttach(cls) ? "Added Script \"" + cls + "\" to the selected entity (Save and Build first)"
                                     : "Select an entity in the Hierarchy first";
        }
        if (!onAttach) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Open code") && onOpenCode) { Save(); onOpenCode(GeneratedPath()); }
        ImGui::SameLine();

        ImGui::SetNextItemWidth(u * 11.0f);
        if (ImGui::BeginCombo("##vsfiles", "Open graph...")) {
            for (const std::string& f : m_files)
                if (ImGui::Selectable(f.c_str())) LoadByName(f);
            ImGui::Separator();
            if (ImGui::Selectable("New graph")) { m_graph = vs::Graph(); m_graph.name = "NewScript"; m_selected = 0; m_dirty = true; }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", m_status.c_str());
    }

    // ---- canvas -----------------------------------------------------------------------------------------------
    void DrawCanvas(float u, float height) {
        ImGui::BeginChild("##vscanvas", ImVec2(0.0f, height), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 areaMin = ImGui::GetCursorScreenPos();
        const ImVec2 areaSize = ImGui::GetContentRegionAvail();
        const ImVec2 areaMax = V2Add(areaMin, areaSize);
        const ImVec2 origin = V2Add(areaMin, ImVec2(m_pan.x * u, m_pan.y * u));
        m_viewCenter = ImVec2((areaSize.x * 0.5f) / u - m_pan.x, (areaSize.y * 0.5f) / u - m_pan.y);

        dl->AddRectFilled(areaMin, areaMax, IM_COL32(14, 14, 16, 255));
        dl->PushClipRect(areaMin, areaMax, true);

        // dotted background
        const float spacing = u * 1.6f;
        const float offX = std::fmod(origin.x - areaMin.x, spacing), offY = std::fmod(origin.y - areaMin.y, spacing);
        for (float y = areaMin.y + (offY < 0 ? offY + spacing : offY); y < areaMax.y; y += spacing)
            for (float x = areaMin.x + (offX < 0 ? offX + spacing : offX); x < areaMax.x; x += spacing)
                dl->AddCircleFilled(ImVec2(x, y), 1.1f, IM_COL32(70, 70, 76, 255));

        // background item: pan with the left or middle mouse button, right click = add node menu
        ImGui::InvisibleButton("##vsbg", areaSize,
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m_addPos = ImVec2((io.MousePos.x - origin.x) / u, (io.MousePos.y - origin.y) / u);
        if (ImGui::IsItemActive() && !m_drag.active &&
            (ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle))) {
            m_pan.x += io.MouseDelta.x / u;
            m_pan.y += io.MouseDelta.y / u;
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) m_selected = 0;
        if (ImGui::BeginPopupContextItem("##vsadd")) {
            static const char* kCats[] = { "Events", "Flow", "Input", "Movement", "Physics", "Sprites", "Camera", "Math", "Game" };
            for (const char* cat : kCats) {
                if (!ImGui::BeginMenu(cat)) continue;
                for (const vs::NodeDef& d : vs::Defs())
                    if (std::string(d.category) == cat && ImGui::MenuItem(d.title)) AddNode(d.type, m_addPos.x, m_addPos.y);
                ImGui::EndMenu();
            }
            ImGui::EndPopup();
        }

        // geometry and pin positions first, so wires can be drawn under the nodes
        std::vector<Geo> geos;
        geos.reserve(m_graph.nodes.size());
        m_pins.clear();
        for (const vs::Node& n : m_graph.nodes) {
            const vs::NodeDef& def = *vs::FindDef(n.type);
            geos.push_back(NodeGeo(n, def, origin, u));
            const Geo& g = geos.back();
            for (size_t i = 0; i < def.in.size(); ++i)  m_pins.push_back({ n.id, static_cast<int>(i), false, def.in[i].kind,  PinPos(g, static_cast<int>(i), false) });
            for (size_t i = 0; i < def.out.size(); ++i) m_pins.push_back({ n.id, static_cast<int>(i), true,  def.out[i].kind, PinPos(g, static_cast<int>(i), true) });
        }
        auto pinPos = [&](int node, int pin, bool output) {
            for (const PinHit& p : m_pins) if (p.node == node && p.pin == pin && p.output == output) return p.pos;
            return ImVec2(0, 0);
        };

        for (const vs::Link& l : m_graph.links) {
            const vs::Node* a = m_graph.Find(l.fromNode);
            if (!a) continue;
            const vs::PinKind kind = vs::FindDef(a->type)->out[static_cast<size_t>(l.fromPin)].kind;
            DrawLink(dl, pinPos(l.fromNode, l.fromPin, true), pinPos(l.toNode, l.toPin, false), kind, false, u);
        }

        // nodes
        int bringToFront = 0;
        for (size_t idx = 0; idx < m_graph.nodes.size(); ++idx) {
            vs::Node& n = m_graph.nodes[idx];
            const vs::NodeDef& def = *vs::FindDef(n.type);
            const Geo& g = geos[idx];
            const bool selected = (n.id == m_selected);
            ImGui::PushID(n.id);

            dl->AddRectFilled(g.min, g.max, IM_COL32(34, 34, 38, 255), u * 0.35f);
            dl->AddRectFilled(g.min, ImVec2(g.max.x, g.min.y + g.headerH), def.header, u * 0.35f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(g.min, g.max, selected ? IM_COL32(95, 160, 255, 255) : IM_COL32(78, 78, 84, 255), u * 0.35f, 0, selected ? 2.5f : 1.0f);
            dl->AddText(ImVec2(g.min.x + u * 0.7f, g.min.y + (g.headerH - ImGui::GetFontSize()) * 0.5f), IM_COL32(240, 240, 240, 255), def.title);

            // the whole node is one drag handle; widgets submitted after it sit on top of it
            ImGui::SetCursorScreenPos(g.min);
            ImGui::InvisibleButton("##node", V2Sub(g.max, g.min), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) { m_selected = n.id; bringToFront = n.id; }
            if (ImGui::IsItemActive() && !m_drag.active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
                n.x += io.MouseDelta.x / u;
                n.y += io.MouseDelta.y / u;
                m_dirty = true;
            }
            if (ImGui::BeginPopupContextItem("##nodectx")) {
                if (ImGui::MenuItem("Break links")) { m_graph.RemoveLinksOf(n.id); m_dirty = true; }
                if (ImGui::MenuItem("Delete node")) { m_deleteNode = n.id; }
                ImGui::EndPopup();
            }

            // pins, labels and inline values
            const int rows = std::max<int>(static_cast<int>(def.in.size()), static_cast<int>(def.out.size()));
            for (int row = 0; row < rows; ++row) {
                const float cy = g.min.y + g.headerH + (static_cast<float>(row) + 0.5f) * g.rowH;
                if (row < static_cast<int>(def.in.size())) {
                    const vs::PinDef& p = def.in[static_cast<size_t>(row)];
                    const bool connected = m_graph.FindLinkToInput(n.id, row) >= 0;
                    DrawPin(dl, ImVec2(g.min.x, cy), p.kind, connected, u);
                    float x = g.min.x + u * 0.75f;
                    if (p.name[0] != '\0') {
                        dl->AddText(ImVec2(x, cy - ImGui::GetFontSize() * 0.5f), IM_COL32(215, 215, 220, 255), p.name);
                        x += ImGui::CalcTextSize(p.name).x + u * 0.4f;
                    }
                    if (!connected && p.kind != vs::PinKind::Exec) {
                        ImGui::SetCursorScreenPos(ImVec2(x, cy - u * 0.5f));
                        ImGui::PushID(row);
                        ImGui::SetNextItemWidth(u * 4.2f);
                        if (p.kind == vs::PinKind::Float) {
                            if (ImGui::DragFloat("##v", &n.in[static_cast<size_t>(row)], 0.05f, 0.0f, 0.0f, "%.2f")) m_dirty = true;
                        } else {
                            bool on = n.in[static_cast<size_t>(row)] > 0.5f;
                            if (ImGui::Checkbox("##b", &on)) { n.in[static_cast<size_t>(row)] = on ? 1.0f : 0.0f; m_dirty = true; }
                        }
                        ImGui::PopID();
                    }
                }
                if (row < static_cast<int>(def.out.size())) {
                    const vs::PinDef& p = def.out[static_cast<size_t>(row)];
                    const bool connected = m_graph.FindLinkFromOutput(n.id, row) >= 0;
                    DrawPin(dl, ImVec2(g.max.x, cy), p.kind, connected, u);
                    if (p.name[0] != '\0') {
                        const float w = ImGui::CalcTextSize(p.name).x;
                        dl->AddText(ImVec2(g.max.x - u * 0.75f - w, cy - ImGui::GetFontSize() * 0.5f), IM_COL32(215, 215, 220, 255), p.name);
                    }
                }
            }

            // parameter row (action name, message, number, comparison)
            if (def.param != vs::ParamKind::None) {
                const float cy = g.min.y + g.headerH + (static_cast<float>(rows) + 0.5f) * g.rowH;
                dl->AddText(ImVec2(g.min.x + u * 0.75f, cy - ImGui::GetFontSize() * 0.5f), IM_COL32(170, 170, 176, 255), def.paramLabel);
                const float x = g.min.x + u * 0.75f + ImGui::CalcTextSize(def.paramLabel).x + u * 0.4f;
                ImGui::SetCursorScreenPos(ImVec2(x, cy - u * 0.5f));
                ImGui::SetNextItemWidth(g.max.x - u * 0.6f - x);
                if (def.param == vs::ParamKind::Text) {
                    if (InputTextStd("##p", &n.text)) m_dirty = true;
                } else if (def.param == vs::ParamKind::Number) {
                    if (ImGui::DragFloat("##p", &n.number, 0.05f, 0.0f, 0.0f, "%.2f")) m_dirty = true;
                } else if (def.param == vs::ParamKind::Choice) {
                    const char* current = (n.choice >= 0 && static_cast<size_t>(n.choice) < def.choices.size()) ? def.choices[static_cast<size_t>(n.choice)] : "";
                    if (ImGui::BeginCombo("##p", current)) {
                        for (size_t c = 0; c < def.choices.size(); ++c)
                            if (ImGui::Selectable(def.choices[c], static_cast<int>(c) == n.choice)) { n.choice = static_cast<int>(c); m_dirty = true; }
                        ImGui::EndCombo();
                    }
                }
            }
            ImGui::PopID();
        }

        // making and removing wires
        const PinHit* hover = nullptr;
        float best = u * u * 0.8f;
        for (const PinHit& p : m_pins) {
            const float dx = p.pos.x - io.MousePos.x, dy = p.pos.y - io.MousePos.y;
            if (dx * dx + dy * dy < best) { best = dx * dx + dy * dy; hover = &p; }
        }
        if (hover) dl->AddCircle(hover->pos, u * 0.5f, IM_COL32(120, 180, 255, 200), 0, 1.5f);

        if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_drag.active && hover) {
            if (hover->output) {
                m_drag = { true, hover->node, hover->pin, true };
            } else {
                const int li = m_graph.FindLinkToInput(hover->node, hover->pin);
                if (li >= 0) {   // pick the wire up from its input end, so it can be moved or dropped
                    const vs::Link l = m_graph.links[static_cast<size_t>(li)];
                    m_graph.links.erase(m_graph.links.begin() + li);
                    m_drag = { true, l.fromNode, l.fromPin, true };
                    m_dirty = true;
                } else {
                    m_drag = { true, hover->node, hover->pin, false };
                }
            }
        }
        if (m_drag.active) {
            const ImVec2 from = pinPos(m_drag.node, m_drag.pin, m_drag.fromOutput);
            const vs::Node* src = m_graph.Find(m_drag.node);
            if (src) {
                const vs::NodeDef& sd = *vs::FindDef(src->type);
                const vs::PinKind kind = m_drag.fromOutput ? sd.out[static_cast<size_t>(m_drag.pin)].kind : sd.in[static_cast<size_t>(m_drag.pin)].kind;
                if (m_drag.fromOutput) DrawLink(dl, from, io.MousePos, kind, true, u);
                else                   DrawLink(dl, io.MousePos, from, kind, true, u);
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                if (hover && hover->output != m_drag.fromOutput) {
                    const bool ok = m_drag.fromOutput ? m_graph.Connect(m_drag.node, m_drag.pin, hover->node, hover->pin)
                                                      : m_graph.Connect(hover->node, hover->pin, m_drag.node, m_drag.pin);
                    if (ok) m_dirty = true;
                    else    m_status = "Those pins do not match (white arrows connect to white arrows, values to the same kind of value)";
                }
                m_drag.active = false;
            }
        }

        if (bringToFront != 0) {
            for (size_t i = 0; i < m_graph.nodes.size(); ++i) {
                if (m_graph.nodes[i].id == bringToFront && i + 1 != m_graph.nodes.size()) {
                    vs::Node moved = std::move(m_graph.nodes[i]);
                    m_graph.nodes.erase(m_graph.nodes.begin() + static_cast<std::ptrdiff_t>(i));
                    m_graph.nodes.push_back(std::move(moved));
                    break;
                }
            }
        }
        if (m_deleteNode == 0 && m_selected != 0 && ImGui::IsWindowFocused() && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false))
            m_deleteNode = m_selected;
        if (m_deleteNode != 0) {
            m_graph.RemoveNode(m_deleteNode);
            if (m_selected == m_deleteNode) m_selected = 0;
            m_deleteNode = 0;
            m_dirty = true;
        }

        if (m_graph.nodes.empty())
            dl->AddText(ImVec2(areaMin.x + u, areaMin.y + u), IM_COL32(120, 120, 126, 255), "Right click to add a node, or use the buttons above.");

        dl->PopClipRect();
        ImGui::EndChild();
    }

    // ---- code pane --------------------------------------------------------------------------------------------
    static void DrawCodeLine(const std::string& s) {
        if (s.empty()) { ImGui::TextUnformatted(""); return; }
        static const std::set<std::string> keywords = { "using", "public", "sealed", "class", "override", "void", "if", "else", "new",
                                                        "const", "float", "bool", "true", "false", "return", "default" };
        static const std::set<std::string> types = { "ScriptBehaviour", "Vector2", "Vector3", "Entity", "Input", "Log", "Host", "Camera", "Sage", "System" };
        size_t i = 0;
        bool first = true;
        auto emit = [&](size_t a, size_t b, ImU32 col) {
            if (!first) ImGui::SameLine(0.0f, 0.0f);
            first = false;
            ImGui::PushStyleColor(ImGuiCol_Text, col);
            ImGui::TextUnformatted(s.data() + a, s.data() + b);
            ImGui::PopStyleColor();
        };
        while (i < s.size()) {
            const size_t start = i;
            const char c = s[i];
            if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') { emit(i, s.size(), IM_COL32(110, 160, 110, 255)); return; }
            if (c == '"') {
                ++i;
                while (i < s.size() && s[i] != '"') i += (s[i] == '\\' && i + 1 < s.size()) ? 2 : 1;
                if (i < s.size()) ++i;
                emit(start, i, IM_COL32(215, 160, 120, 255));
            } else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
                while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
                const std::string word = s.substr(start, i - start);
                emit(start, i, keywords.count(word) ? IM_COL32(120, 160, 245, 255)
                              : types.count(word)    ? IM_COL32(110, 205, 200, 255)
                                                     : IM_COL32(220, 220, 225, 255));
            } else if (std::isdigit(static_cast<unsigned char>(c))) {
                while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '.')) ++i;
                emit(start, i, IM_COL32(185, 215, 150, 255));
            } else {
                while (i < s.size() && !std::isalnum(static_cast<unsigned char>(s[i])) && s[i] != '_' && s[i] != '"' &&
                       !(s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/'))
                    ++i;
                if (i == start) ++i;
                emit(start, i, IM_COL32(190, 190, 196, 255));
            }
        }
    }

    void DrawCode(float u) {
        const vs::Generated code = vs::Generate(m_graph);
        const float captionH = u * 1.6f;
        const ImVec2 avail = ImGui::GetContentRegionAvail();

        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(18, 18, 20, 255));
        ImGui::BeginChild("##vscode", ImVec2(0.0f, std::max(u * 3.0f, avail.y - captionH)), ImGuiChildFlags_Borders);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float lineH = ImGui::GetTextLineHeightWithSpacing();
        const float width = ImGui::GetContentRegionAvail().x;
        for (size_t i = 0; i < code.lines.size(); ++i) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            if (m_selected != 0 && code.lineNode[i] == m_selected)
                dl->AddRectFilled(ImVec2(p.x - 2.0f, p.y - 1.0f), ImVec2(p.x + width, p.y + lineH - 1.0f), IM_COL32(35, 62, 110, 255));
            ImGui::TextDisabled("%2zu", i + 1);
            ImGui::SameLine(0.0f, u * 0.8f);
            DrawCodeLine(code.lines[i]);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        const vs::Node* sel = m_graph.Find(m_selected);
        const char* caption = sel ? vs::FindDef(sel->type)->description : "Select a node to see what it does.";
        ImGui::TextWrapped("%s", caption);
    }

    // ---- files ------------------------------------------------------------------------------------------------
    std::filesystem::path GraphPath() const { return m_dir / (vs::Sanitize(m_graph.name) + ".vscript.json"); }
    std::filesystem::path GeneratedPath() const { return m_dir / (vs::Sanitize(m_graph.name) + ".g.cs"); }

    bool Save() {
        std::error_code ec;
        std::filesystem::create_directories(m_dir, ec);
        const std::string json = vs::ToJson(m_graph).dump(2) + "\n";
        const std::string code = vs::Generate(m_graph).Text();
        {
            std::ofstream out(GraphPath(), std::ios::binary | std::ios::trunc);
            if (!out) { m_status = "Cannot write " + GraphPath().string(); return false; }
            out << json;
        }
        {
            std::ofstream out(GeneratedPath(), std::ios::binary | std::ios::trunc);
            if (!out) { m_status = "Cannot write " + GeneratedPath().string(); return false; }
            out << code;
        }
        m_dirty = false;
        m_status = "Saved " + GeneratedPath().filename().string() + ". Press Build scripts to compile it.";
        RefreshList();
        if (onGenerated) onGenerated(GeneratedPath());
        return true;
    }

    void LoadByName(const std::string& file) {
        std::ifstream in(m_dir / file, std::ios::binary);
        if (!in) { m_status = "Cannot open " + file; return; }
        const nlohmann::json doc = nlohmann::json::parse(in, nullptr, false);
        vs::Graph g;
        if (doc.is_discarded() || !vs::FromJson(g, doc)) { m_status = file + " is not a visual script"; return; }
        m_graph = std::move(g);
        m_selected = 0;
        m_dirty = false;
        m_status = "Opened " + file;
    }

    void RefreshList() {
        m_files.clear();
        std::error_code ec;
        if (!std::filesystem::exists(m_dir, ec)) return;
        for (const auto& e : std::filesystem::directory_iterator(m_dir, ec)) {
            const std::string name = e.path().filename().string();
            if (name.size() > 13 && name.compare(name.size() - 13, 13, ".vscript.json") == 0) m_files.push_back(name);
        }
        std::sort(m_files.begin(), m_files.end());
    }

    void AddNode(vs::NodeType type, float x, float y) {
        vs::Node& n = m_graph.AddNode(type, x, y);
        m_selected = n.id;
        m_dirty = true;
    }
    void AddNodeAtView(vs::NodeType type) {
        const float jitter = static_cast<float>(m_graph.nodes.size() % 5) * 0.8f;
        AddNode(type, m_viewCenter.x - 6.0f + jitter, m_viewCenter.y - 2.0f + jitter);
    }

    // ---- state ------------------------------------------------------------------------------------------------
    struct DragLink { bool active = false; int node = 0; int pin = 0; bool fromOutput = true; };

    std::filesystem::path    m_dir;
    vs::Graph                m_graph;
    std::string              m_savedJson;
    std::vector<std::string> m_files;
    std::vector<PinHit>      m_pins;
    DragLink                 m_drag;
    ImVec2                   m_pan{ 1.0f, 1.0f };       // in units
    ImVec2                   m_viewCenter{ 8.0f, 4.0f };
    ImVec2                   m_addPos{ 4.0f, 4.0f };
    int                      m_selected = 0;
    int                      m_deleteNode = 0;
    bool                     m_dirty = false;
    std::string              m_status;
    std::string              m_chipCategory = "Events";
};

} // namespace Sage
