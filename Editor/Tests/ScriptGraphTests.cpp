// Put this file in Editor/Tests/ScriptGraphTests.cpp
#include "Tests/TestFramework.h"

#include "Scene/VisualScript/ScriptFiles.h"
#include "Scene/VisualScript/ScriptGraph.h"

#include <filesystem>
#include <fstream>
#include <sstream>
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
    CHECK(Contains(code.text, "public sealed partial class PlayerJump : Script"));
    CHECK(Contains(code.text, "void Blueprint_Update()"));
    CHECK(!Contains(code.text, "void Update()"));   // Update itself belongs to the code half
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
    CHECK(!Contains(code.text, "Blueprint_Update"));   // an event with nothing connected generates no method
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


// ---- Job A1: two halves, fan-out, run-once locals ------------------------------------------------------------------------

namespace {
    int IndexOf(const std::string& text, const std::string& part) {
        const size_t at = text.find(part);
        return at == std::string::npos ? -1 : static_cast<int>(at);
    }
}

TEST(ScriptGraph_BlueprintHalfNeverDefinesPlainEventMethods) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Halves");
    const int start = g.AddNode("Event.Start", 0, 200);
    const int fixedUpdate = g.AddNode("Event.FixedUpdate", 0, 400);
    const int draw = g.AddNode("Event.Draw", 0, 600);
    const int end = g.AddNode("Event.End", 0, 800);
    int n = 0;
    for (const int e : { 1, start, fixedUpdate, draw, end }) {
        const int p = g.AddNode("Debug.Print", 300, 100.0f * ++n);
        CHECK(g.Connect(e, "then", p, kFlowInPin));
    }
    const std::string code = g.GenerateCSharp().text;
    CHECK(Contains(code, "public sealed partial class Halves : Script"));
    for (const char* m : { "Start", "Update", "FixedUpdate", "Draw", "End" }) {
        CHECK(Contains(code, std::string("void Blueprint_") + m + "()"));
        CHECK(!Contains(code, std::string("void ") + m + "()"));
    }
}

TEST(ScriptGraph_FlowOutputFansOutTopToBottom) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Fan");
    const int lower = g.AddNode("Debug.Print", 300, 300);    // made first, but lower on the canvas
    const int upper = g.AddNode("Debug.PrintWarning", 300, 100);
    g.SetValue(lower, "text", "X");
    g.SetValue(upper, "text", "Y");
    CHECK(g.Connect(1, "then", lower, kFlowInPin));
    CHECK(g.Connect(1, "then", upper, kFlowInPin));           // a second link from the same output is kept
    CHECK(g.links.size() == 2);
    CHECK(g.FlowTargets(1, "then") == std::vector<int>({ upper, lower }));

    const GeneratedCode code = g.GenerateCSharp();
    CHECK(!code.HasErrors());
    CHECK(IndexOf(code.text, "PrintWarning(\"Y\");") < IndexOf(code.text, "Print(\"X\");"));   // Y first, then X
    CHECK(code.nodeLines.count(lower) && code.nodeLines.count(upper));
}

TEST(ScriptGraph_FanOutInsideChainsAndBranches) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Deep");
    const int first = g.AddNode("Debug.Print", 100, 0);
    const int a = g.AddNode("Debug.Print", 300, 0);
    const int b = g.AddNode("Debug.Print", 300, 100);
    const int c = g.AddNode("Debug.Print", 500, 0);
    g.SetValue(first, "text", "first"); g.SetValue(a, "text", "a"); g.SetValue(b, "text", "b"); g.SetValue(c, "text", "c");
    CHECK(g.Connect(1, "then", first, kFlowInPin));
    CHECK(g.Connect(first, "then", a, kFlowInPin));
    CHECK(g.Connect(first, "then", b, kFlowInPin));
    CHECK(g.Connect(a, "then", c, kFlowInPin));
    const std::string code = g.GenerateCSharp().text;
    CHECK(IndexOf(code, "\"first\"") < IndexOf(code, "\"a\""));
    CHECK(IndexOf(code, "\"a\"") < IndexOf(code, "\"c\""));
    CHECK(IndexOf(code, "\"c\"") < IndexOf(code, "\"b\""));   // a's whole chain, then b

    // both branches of an If may fan out too
    ScriptGraph h = ScriptGraph::MakeEmpty("Branchy");
    const int iff = h.AddNode("Flow.If", 100, 0);
    const int t1 = h.AddNode("Debug.Print", 300, 0), t2 = h.AddNode("Debug.Print", 300, 100), f1 = h.AddNode("Debug.PrintWarning", 300, 200);
    h.SetValue(t1, "text", "t1"); h.SetValue(t2, "text", "t2"); h.SetValue(f1, "text", "f1");
    CHECK(h.Connect(1, "then", iff, kFlowInPin));
    CHECK(h.Connect(iff, "True", t1, kFlowInPin));
    CHECK(h.Connect(iff, "True", t2, kFlowInPin));
    CHECK(h.Connect(iff, "False", f1, kFlowInPin));
    const std::string hc = h.GenerateCSharp().text;
    CHECK(IndexOf(hc, "\"t1\"") < IndexOf(hc, "\"t2\""));
    CHECK(IndexOf(hc, "\"t2\"") < IndexOf(hc, "else"));
    CHECK(IndexOf(hc, "else") < IndexOf(hc, "\"f1\""));
}

TEST(ScriptGraph_OldSingleLinkFilesStillLoad) {
    const ScriptGraph a = ScriptGraph::MakeJumpExample("Old");
    ScriptGraph b;
    std::vector<std::string> warnings;
    CHECK(ScriptGraph::FromJson(a.ToJson(), b, nullptr, &warnings));
    CHECK(warnings.empty());
    CHECK(b.links.size() == a.links.size());
}

TEST(ScriptGraph_OneValueFeedsManyInputsAndIsComputedOnce) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Shared");
    const int x = g.AddNode("Movement.PositionX", 0, 0);
    const int move = g.AddNode("Movement.Move", 300, 0);
    const int rot = g.AddNode("Movement.Rotate", 500, 0);
    CHECK(g.Connect(1, "then", move, kFlowInPin));
    CHECK(g.Connect(move, "then", rot, kFlowInPin));
    CHECK(g.Connect(x, "value", move, "x"));
    CHECK(g.Connect(x, "value", move, "y"));
    CHECK(g.Connect(x, "value", rot, "radians"));    // one output, three inputs
    CHECK(g.LinkIntoInput(move, "x")->from == x && g.LinkIntoInput(move, "y")->from == x);

    const GeneratedCode code = g.GenerateCSharp();
    CHECK(!code.HasErrors());
    CHECK(Contains(code.text, "var positionX_" + std::to_string(x) + " = Position().X;"));
    CHECK(Contains(code.text, "Move(positionX_" + std::to_string(x) + ", positionX_" + std::to_string(x) + ");"));
    CHECK(Contains(code.text, "Rotate(positionX_" + std::to_string(x) + ");"));
    // the declaration comes before every use, inside the method, and belongs to the value node
    CHECK(IndexOf(code.text, "var positionX_") < IndexOf(code.text, "Move("));
    CHECK(IndexOf(code.text, "Blueprint_Update()") < IndexOf(code.text, "var positionX_"));
    CHECK(code.nodeLines.at(x).size() >= 3);          // the declaration and the uses all light up with the node
    for (const auto& [id, lines] : code.nodeLines)
        for (const int line : lines) CHECK(line >= 0 && line < CountLines(code.text));
}

TEST(ScriptGraph_ImpureValueIsComputedOnceEvenWithOneConsumer) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Dice");
    const int dice = g.AddNode("Math.RandomNumber", 0, 0);
    const int move = g.AddNode("Movement.Move", 300, 0);
    CHECK(!FindNodeDesc("Math.RandomNumber")->pure);
    CHECK(FindNodeDesc("Movement.PositionX")->pure);
    CHECK(g.Connect(1, "then", move, kFlowInPin));
    CHECK(g.Connect(dice, "value", move, "x"));
    const std::string code = g.GenerateCSharp().text;
    CHECK(Contains(code, "var randomNumber_" + std::to_string(dice) + " = RandomNumber(0, 1);"));
    CHECK(Contains(code, "Move(randomNumber_" + std::to_string(dice) + ", 0);"));
}

TEST(ScriptGraph_SingleUsePureValuesStayInline) {
    const std::string code = ScriptGraph::MakeJumpExample("Inline").GenerateCSharp().text;
    CHECK(!Contains(code, "var "));
    CHECK(Contains(code, "if (Pressed(\"Space\"))"));
}

TEST(ScriptGraph_LocalsDependOnEachOtherInOrder) {
    // dice -> add (twice consumed) -> two moves: dice must be declared before add
    ScriptGraph g = ScriptGraph::MakeEmpty("Chain");
    const int dice = g.AddNode("Math.RandomNumber", 0, 0);
    const int add = g.AddNode("Math.Add", 100, 0);
    const int m1 = g.AddNode("Movement.Move", 300, 0);
    const int m2 = g.AddNode("Movement.Rotate", 500, 0);
    CHECK(g.Connect(1, "then", m1, kFlowInPin));
    CHECK(g.Connect(m1, "then", m2, kFlowInPin));
    CHECK(g.Connect(dice, "value", add, "a"));
    CHECK(g.Connect(add, "value", m1, "x"));
    CHECK(g.Connect(add, "value", m2, "radians"));
    const std::string code = g.GenerateCSharp().text;
    const int d = IndexOf(code, "var randomNumber_"), a = IndexOf(code, "var add_");
    CHECK(d >= 0 && a >= 0 && d < a);
    CHECK(Contains(code, "= randomNumber_" + std::to_string(dice)) || Contains(code, "randomNumber_" + std::to_string(dice) + " +"));
}

// ---- the two files of a script ----

namespace {
    std::filesystem::path Fresh(const char* name) {
        auto p = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(p);
        std::filesystem::create_directories(p);
        return p;
    }
    std::string Slurp(const std::filesystem::path& p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }
}

TEST(ScriptFiles_CreateMakesBothHalvesAndTheBlueprint) {
    const auto dir = Fresh("sage_scriptfiles_1");
    const ScriptFiles::Result r = ScriptFiles::Create(dir, "Hero");
    CHECK(r.ok);
    CHECK(r.created.size() == 3);
    const std::string hand = Slurp(ScriptFiles::HandPath(dir, "Hero"));
    CHECK(Contains(hand, "public sealed partial class Hero : Script"));
    CHECK(Contains(hand, "void Start()") && Contains(hand, "void Update()"));
    CHECK(!Contains(hand, "$SCRIPTNAME$"));
    const std::string gen = Slurp(ScriptFiles::GeneratedPath(dir, "Hero"));
    CHECK(Contains(gen, "public sealed partial class Hero : Script"));
    CHECK(std::filesystem::exists(ScriptFiles::BlueprintPath(dir, "Hero")));

    CHECK(!ScriptFiles::Create(dir, "Hero").ok);                       // never overwrites
    CHECK(!ScriptFiles::Create(dir, "hero").ok);                       // same name in another case
    CHECK(!ScriptFiles::Create(dir, "class").ok);                      // a keyword
    CHECK(!ScriptFiles::Create(dir, "2Fast").ok);
    CHECK(!ScriptFiles::Create(dir, "").ok);
    CHECK(ScriptFiles::Create(dir, "Enemy_2", true).ok);
}

TEST(ScriptFiles_EnsureCodeHalfOnlyWritesWhenMissing) {
    const auto dir = Fresh("sage_scriptfiles_2");
    CHECK(ScriptFiles::EnsureCodeHalf(dir, "Old"));
    CHECK(Contains(Slurp(ScriptFiles::HandPath(dir, "Old")), "partial class Old : Script"));
    std::ofstream(ScriptFiles::HandPath(dir, "Old"), std::ios::binary | std::ios::trunc) << "// mine";
    CHECK(!ScriptFiles::EnsureCodeHalf(dir, "Old"));
    CHECK(Slurp(ScriptFiles::HandPath(dir, "Old")) == "// mine");     // the user's file is never touched
}

TEST(ScriptFiles_TemplateReplacesTheName) {
    CHECK(ScriptFiles::ApplyTemplate("class $SCRIPTNAME$ { $SCRIPTNAME$ x; }", "Foo") == "class Foo { Foo x; }");
    CHECK(Contains(ScriptFiles::ApplyTemplate("", "Bar"), "partial class Bar"));
}

TEST(ScriptGraph_PinHelpTextSaysWhatAPinTakes) {
    CHECK(Contains(PinHelpText(PinType::Float, false), "Accepts a Float or an Int"));
    CHECK(Contains(PinHelpText(PinType::Bool, false), "Accepts a Bool"));
    CHECK(Contains(PinHelpText(PinType::Int, true), "a Float input"));
    CHECK(Contains(PinHelpText(PinType::Flow, true), "flow input"));
    CHECK(Contains(PinHelpText(PinType::Flow, false), "flow output"));
}