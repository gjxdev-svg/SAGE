// Put this file in Editor/Tests/ScriptGraphTests.cpp
#include "Tests/TestFramework.h"

#include "Scene/VisualScript/ScriptGraph.h"

#include <string>

using namespace Sage;

namespace {

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

int CountLines(const std::string& text) {
    int n = 0;
    for (const char c : text) if (c == '\n') ++n;
    return n;
}

} // namespace

TEST(ScriptGraph_JumpExampleGeneratesTheExpectedCode) {
    const ScriptGraph g = ScriptGraph::MakeJumpExample("PlayerJump");
    const GeneratedCode code = g.GenerateCSharp();

    CHECK(!code.HasErrors());
    CHECK(Contains(code.text, "public sealed class PlayerJump : Script"));
    CHECK(Contains(code.text, "void Update()"));
    CHECK(Contains(code.text, "if (Pressed(\"Space\"))"));
    CHECK(Contains(code.text, "AddVelocity(0, 12);"));
    CHECK(Contains(code.text, "Rumble(0.4f, 0.1f);"));
}

TEST(ScriptGraph_NodesMapToTheirGeneratedLines) {
    const ScriptGraph g = ScriptGraph::MakeJumpExample("PlayerJump");
    const GeneratedCode code = g.GenerateCSharp();

    int jumpId = 0, keyId = 0, ifId = 0;
    for (const GraphNode& n : g.nodes) {
        if (n.type == "Physics.AddVelocity") jumpId = n.id;
        if (n.type == "Input.Pressed") keyId = n.id;
        if (n.type == "Flow.If") ifId = n.id;
    }
    CHECK(jumpId != 0 && keyId != 0 && ifId != 0);

    // The statement is one line; the key node lives in the line of the 'if' that uses it.
    CHECK(code.nodeLines.at(jumpId).size() == 1);
    CHECK(code.nodeLines.at(keyId).size() == 1);
    CHECK(code.nodeLines.at(ifId).size() >= 3);   // if, {, }
    CHECK(code.nodeLines.at(keyId)[0] == code.nodeLines.at(ifId)[0]);
    CHECK(code.nodeLines.at(jumpId)[0] > code.nodeLines.at(ifId)[0]);
    for (const auto& [id, lines] : code.nodeLines)
        for (const int line : lines) CHECK(line >= 0 && line < CountLines(code.text));
}

TEST(ScriptGraph_IfWithElseAndOnlyFalse) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Branches");
    const int update = g.Find(1)->id;
    const int branch = g.AddNode("Flow.If", 0, 0);
    const int yes = g.AddNode("Debug.Print", 0, 0);
    const int no = g.AddNode("Debug.PrintWarning", 0, 0);
    g.SetValue(yes, "text", "yes");
    g.SetValue(no, "text", "no");
    CHECK(g.Connect(update, "then", branch, kFlowInPin));
    CHECK(g.Connect(branch, "True", yes, kFlowInPin));
    CHECK(g.Connect(branch, "False", no, kFlowInPin));

    std::string code = g.GenerateCSharp().text;
    CHECK(Contains(code, "else"));
    CHECK(Contains(code, "Print(\"yes\");"));
    CHECK(Contains(code, "PrintWarning(\"no\");"));

    g.RemoveLink({ branch, "True", yes, kFlowInPin });
    code = g.GenerateCSharp().text;
    CHECK(Contains(code, "if (!(false))"));   // only the False branch is connected
    CHECK(!Contains(code, "else"));
}

TEST(ScriptGraph_ValueNodesNestAndKeepFloatMath) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Math");
    const int move = g.AddNode("Movement.Move", 0, 0);
    const int div = g.AddNode("Math.Divide", 0, 0);
    const int add = g.AddNode("Math.Add", 0, 0);
    g.SetValue(div, "a", 1.0);
    g.SetValue(div, "b", 2.0);
    g.SetValue(add, "b", 3.0);
    CHECK(g.Connect(1, "then", move, kFlowInPin));
    CHECK(g.Connect(div, "value", add, "a"));
    CHECK(g.Connect(add, "value", move, "x"));

    const std::string code = g.GenerateCSharp().text;
    CHECK(Contains(code, "Move(((1f / 2f) + 3), 0);"));   // 1 / 2 must not become integer division
}

TEST(ScriptGraph_LiteralsAreEscaped) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Text");
    const int print = g.AddNode("Debug.Print", 0, 0);
    g.SetValue(print, "text", "say \"hi\"\\\n");
    g.Connect(1, "then", print, kFlowInPin);
    CHECK(Contains(g.GenerateCSharp().text, "Print(\"say \\\"hi\\\"\\\\\\n\");"));
}

TEST(ScriptGraph_ConnectRulesAndReplacement) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Rules");
    const int update = 1;
    const int cond = g.AddNode("Flow.If", 0, 0);
    const int key = g.AddNode("Input.Pressed", 0, 0);
    const int axis = g.AddNode("Input.Axis", 0, 0);
    const int add = g.AddNode("Math.Add", 0, 0);

    std::string why;
    CHECK(!g.CanConnect(cond, "True", cond, kFlowInPin, &why));          // itself
    CHECK(!g.CanConnect(key, "value", add, "a", &why));                  // Bool into Float
    CHECK(!why.empty());
    CHECK(!g.CanConnect(update, "then", add, "a", &why));                // flow into value
    CHECK(!g.CanConnect(axis, "value", cond, "Condition", &why));        // Float into Bool
    CHECK(g.Connect(key, "value", cond, "Condition"));
    CHECK(g.Connect(update, "then", cond, kFlowInPin));

    // A second source for the same input replaces the first one.
    const int key2 = g.AddNode("Input.Held", 0, 0);
    CHECK(g.Connect(key2, "value", cond, "Condition"));
    CHECK(g.LinkIntoInput(cond, "Condition")->from == key2);

    // Removing a node removes its links.
    g.RemoveNode(key2);
    CHECK(g.LinkIntoInput(cond, "Condition") == nullptr);
}

TEST(ScriptGraph_RejectsLoopsAndCycles) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Loops");
    const int a = g.AddNode("Movement.Move", 0, 0);
    const int b = g.AddNode("Movement.Rotate", 0, 0);
    CHECK(g.Connect(1, "then", a, kFlowInPin));
    CHECK(g.Connect(a, "then", b, kFlowInPin));
    CHECK(!g.CanConnect(b, "then", a, kFlowInPin));                       // flow loop

    const int x = g.AddNode("Math.Add", 0, 0);
    const int y = g.AddNode("Math.Multiply", 0, 0);
    CHECK(g.Connect(x, "value", y, "a"));
    CHECK(!g.CanConnect(y, "value", x, "a"));                              // value cycle
}

TEST(ScriptGraph_DisconnectedNodesAreReported) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Lonely");
    const int move = g.AddNode("Movement.Move", 0, 0);
    const GeneratedCode code = g.GenerateCSharp();

    bool warned = false;
    for (const Diagnostic& d : code.diagnostics) if (d.node == move) warned = true;
    CHECK(warned);
    CHECK(!Contains(code.text, "Move("));
    CHECK(!Contains(code.text, "void Update"));   // an event with nothing connected generates no method
}

TEST(ScriptGraph_JsonRoundTrip) {
    const ScriptGraph a = ScriptGraph::MakeJumpExample("RoundTrip");

    ScriptGraph b;
    std::string error;
    std::vector<std::string> warnings;
    CHECK(ScriptGraph::FromJson(a.ToJson(), b, &error, &warnings));
    CHECK(warnings.empty());
    CHECK(b.name == "RoundTrip");
    CHECK(b.nodes.size() == a.nodes.size());
    CHECK(b.links.size() == a.links.size());
    CHECK(b.GenerateCSharp().text == a.GenerateCSharp().text);

    // New nodes get fresh ids after a load.
    const int id = b.AddNode("Debug.Print", 0, 0);
    for (const GraphNode& n : a.nodes) CHECK(n.id != id);
}

TEST(ScriptGraph_FromJsonSurvivesBadFiles) {
    ScriptGraph g;
    std::string error;
    CHECK(!ScriptGraph::FromJson(nlohmann::json::parse("[1,2]"), g, &error));
    CHECK(!ScriptGraph::FromJson(nlohmann::json::parse("{\"format\":\"something.else\"}"), g, &error));

    const auto doc = nlohmann::json::parse(R"({
        "format": "sage.blueprint", "version": 1, "name": "Broken",
        "nodes": [
            { "id": 1, "type": "Event.Update", "x": "oops" },
            { "id": 1, "type": "Event.Start" },
            { "id": 2, "type": "Made.Up.Node" },
            { "id": 3, "type": "Physics.AddVelocity", "values": { "x": "not a number", "y": 5 } },
            7, "text"
        ],
        "links": [
            { "from": 1, "fromPin": "then", "to": 3, "toPin": "in" },
            { "from": 1, "fromPin": "then", "to": 99, "toPin": "in" },
            { "from": 3, "fromPin": "nope", "to": 1, "toPin": "in" }
        ]
    })");

    std::vector<std::string> warnings;
    CHECK(ScriptGraph::FromJson(doc, g, &error, &warnings));
    CHECK(g.nodes.size() == 3);        // the duplicate id and the non-objects are skipped; the unknown type is kept
    CHECK(g.links.size() == 1);        // the two bad links are dropped
    CHECK(warnings.size() >= 3);

    const GeneratedCode code = g.GenerateCSharp();
    CHECK(code.HasErrors());           // the unknown node is an error, not a crash
    CHECK(Contains(code.text, "AddVelocity(0, 5);"));   // wrong-typed value falls back to the default
}

TEST(ScriptGraph_ClassNamesAreValidIdentifiers) {
    CHECK(ScriptGraph::ClassNameFor("Player Jump") == "Player_Jump");
    CHECK(ScriptGraph::ClassNameFor("3d") == "_3d");
    CHECK(ScriptGraph::ClassNameFor("") == "NewScript");
    CHECK(ScriptGraph::ClassNameFor("class") == "classScript");
    CHECK(ScriptGraph::ClassNameFor("Script") == "ScriptScript");
    CHECK(ScriptGraph::ClassNameFor("a;b{c}") == "a_b_c_");
}

TEST(ScriptGraph_NodeLibraryIsConsistent) {
    for (const NodeDesc& d : AllNodeDescs()) {
        CHECK(FindNodeDesc(d.type) == &d);                       // ids are unique
        CHECK(!d.title.empty());
        if (d.kind == NodeKind::Value) CHECK(d.outputs.size() == 1 && !d.flowIn && d.flowOuts.empty());
        if (d.kind == NodeKind::Event) CHECK(!d.flowIn && d.flowOuts.size() == 1);
        if (d.kind == NodeKind::Flow)  CHECK(d.flowIn && d.flowOuts.size() == 2 && !d.inputs.empty());
        for (const PinDesc& p : d.inputs) {
            CHECK(p.name != kFlowInPin);
            CHECK(p.type != PinType::Flow);
            CHECK(!p.defaultValue.is_null());
        }
        // every {placeholder} in the template names a real input
        for (size_t i = 0; i < d.emit.size(); ++i) {
            if (d.emit[i] != '{') continue;
            const size_t j = d.emit.find('}', i);
            CHECK(j != std::string::npos);
            std::string token = d.emit.substr(i + 1, j - i - 1);
            if (const size_t c = token.find(':'); c != std::string::npos) token = token.substr(0, c);
            bool found = false;
            for (const PinDesc& p : d.inputs) found |= (p.name == token);
            CHECK(found);
        }
        bool inCategory = false;
        for (const std::string& c : NodeCategories()) inCategory |= (c == d.category);
        CHECK(inCategory);
    }
}
