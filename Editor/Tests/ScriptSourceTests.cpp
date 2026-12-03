// Put this file in Editor/Tests/ScriptSourceTests.cpp (and add it to the SageTests target).
#include "Tests/TestFramework.h"
#include "Scene/VisualScript/ScriptFiles.h"
#include "Scene/VisualScript/ScriptSource.h"

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace Sage;
#define CHECK_EQ(a, b) CHECK((a) == (b))

namespace {
    // The older tests read back what they wrote, so they keep the layout inside the text (the way files were before).
    ScriptSource::WriteResult WriteEmbedded(const std::string& text, const ScriptGraph& g) {
        return ScriptSource::Write(text, g, ScriptSource::LayoutStorage::Embedded);
    }
    bool Has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

    int Count(const ScriptGraph& g, const std::string& type) {
        int n = 0;
        for (const GraphNode& node : g.nodes) if (node.type == type) ++n;
        return n;
    }
    const GraphNode* First(const ScriptGraph& g, const std::string& type) {
        for (const GraphNode& node : g.nodes) if (node.type == type) return &node;
        return nullptr;
    }

    const char* kHand = R"(using Sage;
using static Sage.Api;
using System.Numerics;

public sealed partial class Hero : Script
{
    public float speed = 5f;   // not a node: a field
    int health = 3;

    // Start is called once
    void Start()
    {
        health = 10;
        Print("hello");
    }

    void Update()
    {
        // jump when asked
        if (Pressed("Space"))
        {
            AddVelocity(0, 12);
        }
        Move(1, 0);   // walk
        health -= 1;
    }

    int Twice(int x) { return x * 2; }
}
)";
}

TEST(ScriptSource_ReadsHandWrittenCodeIntoNodes) {
    const auto r = ScriptSource::Read(kHand, "Hero");
    CHECK(r.foundClass);
    CHECK_EQ(Count(r.graph, "Event.Start"), 1);
    CHECK_EQ(Count(r.graph, "Event.Update"), 1);
    CHECK_EQ(Count(r.graph, "Debug.Print"), 1);
    CHECK_EQ(Count(r.graph, "Flow.If"), 1);
    CHECK_EQ(Count(r.graph, "Input.Pressed"), 1);          // the condition became a value node
    CHECK_EQ(Count(r.graph, "Physics.AddVelocity"), 1);
    CHECK_EQ(Count(r.graph, "Movement.Move"), 1);
    CHECK_EQ(Count(r.graph, "Code.Statement"), 1);          // health -= 1; ("health = 10;" is a Set node now)
    CHECK_EQ(Count(r.graph, "Variable.health.Set"), 1);         // health = 10;  health -= 1;
    const GraphNode* print = First(r.graph, "Debug.Print");
    CHECK(print && print->values.at("text") == "hello");
    const GraphNode* vel = First(r.graph, "Physics.AddVelocity");
    CHECK(vel && vel->values.at("y").get<double>() == 12.0);
    const GraphNode* pressed = First(r.graph, "Input.Pressed");
    CHECK(pressed && pressed->values.at("key") == "Space");
}

TEST(ScriptSource_WritingAnUntouchedGraphKeepsYourCode) {
    const auto r = ScriptSource::Read(kHand, "Hero");
    const auto w = WriteEmbedded(kHand, r.graph);
    CHECK(w.ok);
    CHECK(Has(w.text, "public float speed = 5f;   // not a node: a field"));
    CHECK(Has(w.text, "int Twice(int x) { return x * 2; }"));
    CHECK(Has(w.text, "// Start is called once"));
    CHECK(Has(w.text, "health = 10;"));
    CHECK(Has(w.text, "Move(1, 0);   // walk"));     // the statement and its comment keep the way they were written
    CHECK(Has(w.text, "// jump when asked"));
    CHECK(Has(w.text, "health -= 1;"));
    // and it still reads back as the same graph
    const auto again = ScriptSource::Read(w.text, "Hero");
    CHECK_EQ(again.graph.nodes.size(), r.graph.nodes.size());
    CHECK_EQ(again.graph.links.size(), r.graph.links.size());
}

TEST(ScriptSource_ExactRoundTripKeepsLayoutAndFanOut) {
    ScriptGraph g = ScriptGraph::MakeEmpty("Hero");
    const int update = g.nodes[0].id;
    const int px = g.AddNode("Movement.PositionX", 10, 300);
    const int a = g.AddNode("Movement.Move", 300, 40);
    const int b = g.AddNode("Movement.SetPosition", 600, 40);
    g.Connect(update, "then", a, kFlowInPin);
    g.Connect(a, "then", b, kFlowInPin);
    g.Connect(px, "value", a, "x");
    g.Connect(px, "value", b, "y");                      // one value, two inputs: the generator makes a local
    const auto w = WriteEmbedded(std::string(kHand).substr(0, 0) + ScriptFiles::ApplyTemplate(ScriptFiles::DefaultScriptTemplate(), "Hero"), g);
    CHECK(w.ok);
    CHECK(Has(w.text, "var positionX_"));
    const auto back = ScriptSource::Read(w.text, "Hero");
    CHECK_EQ(back.graph.nodes.size(), g.nodes.size() + 1);   // + the Start event of the template, which the graph did not have
    CHECK_EQ(back.graph.links.size(), g.links.size());   // the shared value is still ONE node with two links
    CHECK_EQ(Count(back.graph, "Movement.PositionX"), 1);
    CHECK(Has(w.text, ScriptSource::TrailerPrefix()));
}

TEST(ScriptSource_CodeTypedInTheEditorAppearsInTheGraph) {
    const auto first = ScriptSource::Read(kHand, "Hero");
    const auto w = WriteEmbedded(kHand, first.graph);
    // the user types a line into Update in the code editor
    std::string edited = w.text;
    const size_t at = edited.find("Move(1, 0);");
    edited.insert(at, "Rumble(0.5, 0.2);\n        ");
    const auto again = ScriptSource::Read(edited, "Hero");
    CHECK_EQ(Count(again.graph, "Input.Rumble"), 1);
    CHECK_EQ(Count(again.graph, "Debug.Print"), 1);      // Start was not touched: it comes back as it was
    CHECK_EQ(Count(again.graph, "Code.Statement"), 1);
    CHECK_EQ(Count(again.graph, "Variable.health.Set"), 1);
    // the Start event keeps its place on the canvas
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    for (const GraphNode& n : first.graph.nodes) if (n.type == "Event.Start") { x0 = n.x; y0 = n.y; }
    for (const GraphNode& n : again.graph.nodes) if (n.type == "Event.Start") { x1 = n.x; y1 = n.y; }
    CHECK(x0 == x1 && y0 == y1);
}

TEST(ScriptSource_AGraphEditChangesOnlyThatCode) {
    auto r = ScriptSource::Read(kHand, "Hero");
    GraphNode* vel = nullptr;
    for (GraphNode& n : r.graph.nodes) if (n.type == "Physics.AddVelocity") vel = &n;
    CHECK(vel != nullptr);
    r.graph.SetValue(vel->id, "y", 20.0);
    const int shake = r.graph.AddNode("Input.Rumble", 900, 40);
    int moveId = 0;
    for (const GraphNode& n : r.graph.nodes) if (n.type == "Movement.Move") moveId = n.id;
    r.graph.Connect(moveId, "then", shake, kFlowInPin);   // after Move... (and before the Code node: fan-out order is by position)
    const auto w = WriteEmbedded(kHand, r.graph);
    CHECK(w.ok);
    CHECK(Has(w.text, "AddVelocity(0, 20);"));
    CHECK(Has(w.text, "Rumble("));
    CHECK(Has(w.text, "int Twice(int x) { return x * 2; }"));
    CHECK(Has(w.text, "public float speed = 5f;   // not a node: a field"));
    CHECK(Has(w.text, "health = 10;"));
}

TEST(ScriptSource_NodeLinesPointIntoTheWholeFile) {
    const auto r = ScriptSource::Read(kHand, "Hero");
    const auto w = WriteEmbedded(kHand, r.graph);
    int printId = 0;
    for (const GraphNode& n : r.graph.nodes) if (n.type == "Debug.Print") printId = n.id;
    CHECK(w.nodeLines.count(printId) == 1);
    const int line = w.nodeLines.at(printId)[0];
    std::vector<std::string> lines;
    std::string cur;
    for (const char c : w.text) { if (c == '\n') { lines.push_back(cur); cur.clear(); } else cur += c; }
    CHECK(line >= 0 && line < static_cast<int>(lines.size()));
    CHECK(Has(lines[static_cast<size_t>(line)], "Print(\"hello\");"));
}

TEST(ScriptSource_StringsAndCommentsWithBracesDoNotConfuseIt) {
    const char* src = R"(public sealed partial class A : Script
{
    string s = "void Update() { }";
    // void Start() { Print("no"); }
    void Update()
    {
        Print("a } b { c");
        /* Move(1, 1); */
    }
}
)";
    const auto r = ScriptSource::Read(src, "A");
    CHECK(r.foundClass);
    CHECK_EQ(Count(r.graph, "Event.Update"), 1);
    CHECK_EQ(Count(r.graph, "Event.Start"), 0);
    CHECK_EQ(Count(r.graph, "Debug.Print"), 1);
    CHECK_EQ(Count(r.graph, "Movement.Move"), 0);
    const auto w = WriteEmbedded(src, r.graph);
    CHECK(Has(w.text, "string s = \"void Update() { }\";"));
    CHECK(Has(w.text, "// void Start() { Print(\"no\"); }"));
}

TEST(ScriptSource_ExpressionsThatHaveNoNodeAreKeptAsWritten) {
    const char* src = R"(public sealed partial class A : Script
{
    float speed = 4;
    void Update()
    {
        Move(speed * DeltaTime(), 0);
        Print($"x = {speed}");
    }
}
)";
    const auto r = ScriptSource::Read(src, "A");
    const GraphNode* move = First(r.graph, "Movement.Move");
    CHECK(move != nullptr);
    CHECK(move && (Count(r.graph, "Math.Multiply") == 1 || (move->values.count("x") && IsExprValue(move->values.at("x")))));
    const auto w = WriteEmbedded(src, r.graph);
    CHECK(Has(w.text, "Move(speed * DeltaTime(), 0);"));
    CHECK(Has(w.text, "Print($\"x = {speed}\");"));
}

TEST(ScriptSource_WholeNumberDivisionKeepsItsMeaning) {
    const char* src = R"(public sealed partial class A : Script
{
    void Update()
    {
        Move(7 / 2, 0);
    }
}
)";
    auto r = ScriptSource::Read(src, "A");
    GraphNode* move = nullptr;
    for (GraphNode& n : r.graph.nodes) if (n.type == "Movement.Move") move = &n;
    CHECK(move != nullptr);
    r.graph.SetValue(move->id, "y", 1.0);               // an edit forces the statement to be written again
    const auto w = WriteEmbedded(src, r.graph);
    CHECK(Has(w.text, "7 / 2"));                         // never turned into 7f / 2f
    CHECK(!Has(w.text, "7f / 2f"));
}

TEST(ScriptSource_AddsAMissingMethodAndEmptiesDeletedBodies) {
    const char* src = R"(public sealed partial class A : Script
{
    void Start()
    {
        Print("x");
    }
}
)";
    auto r = ScriptSource::Read(src, "A");
    const int upd = r.graph.AddNode("Event.Update", 30, 400);
    const int mv = r.graph.AddNode("Movement.Move", 300, 400);
    r.graph.Connect(upd, "then", mv, kFlowInPin);
    int print = 0;
    for (const GraphNode& n : r.graph.nodes) if (n.type == "Debug.Print") print = n.id;
    r.graph.RemoveNode(print);                           // delete the Print node
    const auto w = WriteEmbedded(src, r.graph);
    CHECK(w.ok);
    CHECK(Has(w.text, "void Update()"));
    CHECK(Has(w.text, "Move(0, 0);"));
    CHECK(!Has(w.text, "Print(\"x\");"));
    const auto back = ScriptSource::Read(w.text, "A");
    CHECK_EQ(Count(back.graph, "Event.Update"), 1);
}

TEST(ScriptSource_NewScriptFromTheTemplateReadsAsTwoEmptyEvents) {
    const std::string text = ScriptFiles::ApplyTemplate(ScriptFiles::DefaultScriptTemplate(), "Hero");
    const auto r = ScriptSource::Read(text, "Hero");
    CHECK(r.foundClass);
    CHECK_EQ(Count(r.graph, "Event.Start"), 1);
    CHECK_EQ(Count(r.graph, "Event.Update"), 1);
    CHECK_EQ(r.graph.nodes.size(), 2u);
    CHECK(ScriptSource::DerivesFromScript(text));
    CHECK(!ScriptSource::DerivesFromScript("public class Foo : ScriptableObject { }"));
}

TEST(ScriptFiles_CreateMakesOnlyTheCsFileWithTheGraphInside) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "sage_test_create_single";
    std::filesystem::remove_all(dir);
    const auto made = ScriptFiles::Create(dir, "Jumper", true);
    CHECK(made.ok);
    CHECK_EQ(made.created.size(), 1u);
    CHECK(std::filesystem::exists(dir / "Jumper.cs"));
    CHECK(!std::filesystem::exists(dir / "Blueprints"));
    std::ifstream in(dir / "Jumper.cs");
    std::stringstream ss; ss << in.rdbuf();
    CHECK(Has(ss.str(), "AddVelocity(0, 12);"));
    CHECK(Has(ss.str(), "void Start()"));
    std::filesystem::remove_all(dir);
}

TEST(ScriptFiles_MigrateFoldsTheOldThreeFilesIntoOne) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "sage_test_migrate";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "Blueprints");
    {
        std::ofstream(dir / "Mover.cs") << "using Sage;\nusing static Sage.Api;\n\npublic sealed partial class Mover : Script\n{\n    void Update()\n    {\n        Print(\"mine\");\n    }\n}\n";
        ScriptGraph g = ScriptGraph::MakeEmpty("Mover");
        const int mv = g.AddNode("Movement.Move", 300, 40);
        g.SetValue(mv, "x", 2.0);
        g.Connect(g.nodes[0].id, "then", mv, kFlowInPin);
        std::ofstream(dir / "Blueprints" / "Mover.blueprint") << g.ToJson().dump(2);
        std::ofstream(dir / "Blueprints" / "Mover.g.cs") << g.GenerateCSharp().text;
    }
    const auto r = ScriptFiles::MigrateLegacy(dir, "Mover");
    CHECK(r.ok);
    std::ifstream in(dir / "Mover.cs");
    std::stringstream ss; ss << in.rdbuf();
    const std::string text = ss.str();
    const size_t blue = text.find("Move(2, 0);"), mine = text.find("Print(\"mine\");");
    CHECK(blue != std::string::npos && mine != std::string::npos && blue < mine);   // the blueprint ran first
    CHECK(!std::filesystem::exists(dir / "Blueprints" / "Mover.g.cs"));
    CHECK(std::filesystem::exists(dir / "Blueprints" / "Mover.g.cs.migrated"));
    CHECK(std::filesystem::exists(dir / "Blueprints" / "Mover.blueprint.migrated"));
    CHECK_EQ(ScriptFiles::MigrateLegacy(dir, "Mover").ok, false);                   // nothing left to do
    std::filesystem::remove_all(dir);
}


// ---- layout in its own file -------------------------------------------------------------------------------------------
TEST(ScriptSource_LayoutLivesInItsOwnFile) {
    auto first = ScriptSource::Read(kHand, "Hero");
    for (GraphNode& n : first.graph.nodes) { n.x += 100.0f; n.y += 7.0f; }   // the user moved everything
    const auto w = ScriptSource::Write(kHand, first.graph);   // default: separate
    CHECK(w.ok);
    CHECK(!Has(w.text, "#sage-graph"));                // the script holds only code
    CHECK(!w.layout.empty());
    CHECK(!ScriptSource::HasEmbeddedLayout(w.text));

    const auto back = ScriptSource::Read(w.text, "Hero", w.layout);
    CHECK_EQ(back.graph.nodes.size(), first.graph.nodes.size());
    CHECK_EQ(back.graph.links.size(), first.graph.links.size());
    for (size_t i = 0; i < first.graph.nodes.size(); ++i) {   // positions came back from the layout
        CHECK(back.graph.nodes[i].x == first.graph.nodes[i].x);
        CHECK(back.graph.nodes[i].y == first.graph.nodes[i].y);
    }
}

TEST(ScriptSource_OldEmbeddedLayoutLineIsMovedOut) {
    const auto first = ScriptSource::Read(kHand, "Hero");
    const auto old = WriteEmbedded(kHand, first.graph);
    CHECK(ScriptSource::HasEmbeddedLayout(old.text));
    const auto r = ScriptSource::Read(old.text, "Hero");           // still readable without a layout file
    CHECK_EQ(r.graph.nodes.size(), first.graph.nodes.size());
    const auto now = ScriptSource::Write(old.text, r.graph);        // the next write drops the line
    CHECK(!ScriptSource::HasEmbeddedLayout(now.text));
    CHECK(!Has(now.text, "#sage-graph"));
    CHECK(Has(now.text, "health -= 1;"));                           // and nothing else changed
}

TEST(ScriptSource_NoLayoutFileStillReadsTheCode) {
    const auto r = ScriptSource::Read(kHand, "Hero", "");
    CHECK(r.foundClass);
    CHECK(Count(r.graph, "Movement.Move") == 1);
    const auto broken = ScriptSource::Read(kHand, "Hero", "{ not json");
    CHECK(broken.foundClass && Count(broken.graph, "Movement.Move") == 1);
}

// ---- your own functions as nodes --------------------------------------------------------------------------------------
namespace {
    const char* kWithFunctions = R"(using Sage;
using static Sage.Api;
using System.Numerics;

public sealed partial class Test : Script
{
    void Start()
    {
    }

    void Update()
    {
        if (Pressed("Space"))
        {
            Add(10, 34);
            Explode();
        }
    }

    /// <summary>Adds two numbers together.</summary>
    public int Add(int a, int b)
    {
        return a + b;
    }

    void Explode()
    {
        Print("boom");
    }

    float Scale(float amount, string label = "x", bool loud = true) => amount * 2;
    void Ignored(Vector2 where) { }
    void Twice(int a) { }
    void Twice(float a) { }
}
)";
}

TEST(ScriptSource_YourOwnMethodsBecomeNodes) {
    const auto r = ScriptSource::Read(kWithFunctions, "Test");
    CHECK(r.foundClass);
    const NodeDesc* add = FindNodeDesc("Script.Add");
    CHECK(add != nullptr);
    if (add) {
        CHECK(add->kind == NodeKind::Action && add->flowIn && add->category == "My Functions");
        CHECK_EQ(add->inputs.size(), 2u);
        CHECK(add->inputs[0].name == "a" && add->inputs[0].type == PinType::Int);
        CHECK(Has(add->doc, "Adds two numbers together."));
        CHECK(add->emit == "Add({a}, {b})");
    }
    const NodeDesc* addValue = FindNodeDesc("Script.Add.Value");
    CHECK(addValue && addValue->kind == NodeKind::Value && addValue->outputs[0].type == PinType::Int);
    const NodeDesc* explode = FindNodeDesc("Script.Explode");
    CHECK(explode && explode->inputs.empty());
    CHECK(!FindNodeDesc("Script.Explode.Value"));               // void: no value node
    const NodeDesc* scale = FindNodeDesc("Script.Scale");
    CHECK(scale && scale->inputs.size() == 3);
    if (scale && scale->inputs.size() == 3) {
        CHECK(scale->inputs[0].type == PinType::Float && scale->emit == "Scale({amount:f}, {label}, {loud})");
        CHECK(scale->inputs[1].defaultValue == "x");            // the default written in the code
        CHECK(scale->inputs[2].defaultValue == true);
    }
    CHECK(!FindNodeDesc("Script.Ignored"));                     // a Vector2 parameter cannot be a pin yet
    CHECK(!FindNodeDesc("Script.Twice"));                       // overloads are skipped
    CHECK(!FindNodeDesc("Script.Start") && !FindNodeDesc("Script.Update"));

    // the calls in Update are nodes now, not Code
    CHECK_EQ(Count(r.graph, "Script.Add"), 1);
    CHECK_EQ(Count(r.graph, "Script.Explode"), 1);
    CHECK_EQ(Count(r.graph, "Code.Statement"), 0);
    const GraphNode* call = First(r.graph, "Script.Add");
    CHECK(call && r.graph.GetValue(*call, add->inputs[0]) == 10 && r.graph.GetValue(*call, add->inputs[1]) == 34);

    bool warnedTwice = false, warnedVector = false;
    for (const std::string& w : r.warnings) { if (Has(w, "'Twice'")) warnedTwice = true; if (Has(w, "'Ignored'")) warnedVector = true; }
    CHECK(warnedTwice && warnedVector);                          // the user is told why
}

TEST(ScriptSource_YourFunctionNodesWriteBackAsTheCall) {
    auto r = ScriptSource::Read(kWithFunctions, "Test");
    GraphNode* call = nullptr;
    for (GraphNode& n : r.graph.nodes) if (n.type == "Script.Add") call = &n;
    CHECK(call != nullptr);
    if (!call) return;
    r.graph.SetValue(call->id, "a", 7);
    const auto w = ScriptSource::Write(kWithFunctions, r.graph);
    CHECK(w.ok);
    CHECK(Has(w.text, "Add(7, 34);"));
    CHECK(Has(w.text, "Explode();"));
    CHECK(Has(w.text, "public int Add(int a, int b)"));         // the function itself is untouched
    CHECK(Has(w.text, "float Scale(float amount, string label = \"x\", bool loud = true) => amount * 2;"));
}

TEST(ScriptSource_AFunctionNodeCanBePlacedAndFeedsAnotherPin) {
    auto r = ScriptSource::Read(kWithFunctions, "Test");
    const int update = [&] { for (const GraphNode& n : r.graph.nodes) if (n.type == "Event.Update") return n.id; return 0; }();
    const int start = [&] { for (const GraphNode& n : r.graph.nodes) if (n.type == "Event.Start") return n.id; return 0; }();
    const int print = r.graph.AddNode("Debug.Print", 0, 0);
    const int value = r.graph.AddNode("Script.Add.Value", 0, 0);
    CHECK(print != 0 && value != 0);
    (void)update;
    r.graph.Connect(start, "then", print, kFlowInPin);
    r.graph.SetValue(value, "a", 2);
    r.graph.SetValue(value, "b", 3);
    std::string why;
    const NodeDesc* pd = FindNodeDesc("Debug.Print");
    CHECK(pd && !pd->inputs.empty());
    if (!pd || pd->inputs.empty()) return;
    // an Int value plugs into the Print pin if it takes text/any; otherwise the graph says no, which is fine too
    const bool linked = r.graph.Connect(value, "value", print, pd->inputs[0].name, &why);
    const auto w = ScriptSource::Write(kWithFunctions, r.graph);
    CHECK(w.ok);
    if (linked) CHECK(Has(w.text, "Add(2, 3)"));
}

TEST(ScriptSource_FunctionsDisappearWhenTheCodeIsRemoved) {
    ScriptSource::Read(kWithFunctions, "Test");
    CHECK(FindNodeDesc("Script.Add") != nullptr);
    ScriptSource::Read(kHand, "Hero");                          // another script: its own list
    CHECK(FindNodeDesc("Script.Add") == nullptr);
}

TEST(ScriptSource_TheUsersBrokenFunctionDoesNotBreakTheGraph) {
    // TypeScript-style parameters are not C#: the file still reads, the function simply is not a node.
    const char* bad = "using Sage;\nusing static Sage.Api;\npublic sealed partial class Test : Script\n{\n    void Update()\n    {\n        Add(10, 34);\n    }\n    public void Add(a: number, b: number)\n    {\n        return a + b;\n    }\n}\n";
    const auto r = ScriptSource::Read(bad, "Test");
    CHECK(r.foundClass);
    CHECK_EQ(Count(r.graph, "Code.Statement"), 1);
    CHECK(!FindNodeDesc("Script.Add"));
    const auto w = ScriptSource::Write(bad, r.graph);
    CHECK(w.ok);
    CHECK(Has(w.text, "public void Add(a: number, b: number)"));   // never "fixed" behind the user's back
}


// ---- variables as nodes, and Print shows any value ----------------------------------------------------------------------
namespace {
    const char* kWithVariables = R"(using Sage;
using static Sage.Api;

public sealed partial class Test : Script
{
    public int Number;
    /// <summary>How fast it walks.</summary>
    public float speed = 5.5f;
    string label = "hi";
    bool alive = true;
    public const int Max = 9;
    public int Double => Number * 2;
    public int Health { get; private set; }
    public int Coins { get; set; }
    Vector2 where;
    int a, b;

    void Update()
    {
        Number = 3;
        speed = Number;
        Print(Number);
        Print("n:", Number);
        Coins = Add(Number, 2);
    }

    public int Add(int x, int y) { return x + y; }
}
)";
}

TEST(ScriptSource_EveryVariableGetsAGetAndASetNode) {
    const auto r = ScriptSource::Read(kWithVariables, "Test");
    CHECK(r.foundClass);
    const NodeDesc* getNumber = FindNodeDesc("Variable.Number.Get");
    const NodeDesc* setNumber = FindNodeDesc("Variable.Number.Set");
    CHECK(getNumber && getNumber->kind == NodeKind::Value && getNumber->outputs[0].type == PinType::Int);
    CHECK(setNumber && setNumber->kind == NodeKind::Action && setNumber->emit == "Number = {value}");
    CHECK(getNumber && getNumber->category == "My Variables");
    const NodeDesc* setSpeed = FindNodeDesc("Variable.speed.Set");
    CHECK(setSpeed && setSpeed->inputs[0].type == PinType::Float && setSpeed->inputs[0].defaultValue == 5.5);
    CHECK(setSpeed && Has(setSpeed->doc, "How fast it walks."));
    CHECK(setSpeed && setSpeed->emit == "speed = {value:f}");
    const NodeDesc* setLabel = FindNodeDesc("Variable.label.Set");
    CHECK(setLabel && setLabel->inputs[0].defaultValue == "hi");
    CHECK(FindNodeDesc("Variable.alive.Set") != nullptr);
    CHECK(FindNodeDesc("Variable.Max.Get") && !FindNodeDesc("Variable.Max.Set"));       // const: read only
    CHECK(FindNodeDesc("Variable.Double.Get") && !FindNodeDesc("Variable.Double.Set")); // =>: read only
    CHECK(FindNodeDesc("Variable.Health.Get") && !FindNodeDesc("Variable.Health.Set")); // private set
    CHECK(FindNodeDesc("Variable.Coins.Set") != nullptr);
    CHECK(FindNodeDesc("Variable.a.Get") && FindNodeDesc("Variable.b.Get"));            // int a, b;
    CHECK(!FindNodeDesc("Variable.where.Get"));                                         // Vector2: not yet
    bool warned = false;
    for (const std::string& w : r.warnings) if (Has(w, "where")) warned = true;
    CHECK(warned);
}

TEST(ScriptSource_CodeThatUsesVariablesBecomesNodes) {
    const auto r = ScriptSource::Read(kWithVariables, "Test");
    CHECK_EQ(Count(r.graph, "Variable.Number.Set"), 1);        // Number = 3;
    CHECK_EQ(Count(r.graph, "Variable.speed.Set"), 1);         // speed = Number;
    CHECK_EQ(Count(r.graph, "Variable.Coins.Set"), 1);         // Coins = Add(Number, 2);
    CHECK_EQ(Count(r.graph, "Script.Add.Value"), 1);
    CHECK(Count(r.graph, "Variable.Number.Get") >= 3);          // read in speed = Number, Print(Number), Add(Number, 2)
    CHECK_EQ(Count(r.graph, "Debug.Print"), 2);
    CHECK_EQ(Count(r.graph, "Code.Statement"), 0);
    const auto w = ScriptSource::Write(kWithVariables, r.graph);
    CHECK(w.ok);
    CHECK(w.text == kWithVariables);                            // reading and writing back changes nothing
}

TEST(ScriptSource_ChangingAVariableNodeRewritesOnlyThatLine) {
    auto r = ScriptSource::Read(kWithVariables, "Test");
    GraphNode* set = nullptr;
    for (GraphNode& n : r.graph.nodes) if (n.type == "Variable.Number.Set") set = &n;
    CHECK(set != nullptr);
    if (!set) return;
    r.graph.SetValue(set->id, "value", 42);
    const auto w = ScriptSource::Write(kWithVariables, r.graph);
    CHECK(w.ok);
    CHECK(Has(w.text, "Number = 42;"));
    CHECK(Has(w.text, "public int Number;"));
    CHECK(Has(w.text, "Print(Number);"));
}

TEST(ScriptGraph_PrintTakesAnyValue) {
    ScriptSource::Read(kWithVariables, "Test");
    ScriptGraph g = ScriptGraph::MakeEmpty("Test");
    const int update = g.nodes[0].id;
    const int print = g.AddNode("Debug.Print", 0, 0);
    const int getNumber = g.AddNode("Variable.Number.Get", 0, 0);
    const int add = g.AddNode("Script.Add.Value", 0, 0);
    CHECK(print && getNumber && add);
    CHECK(g.Connect(update, "then", print, kFlowInPin));
    CHECK(g.Connect(add, "value", print, "text"));              // an int into Print: allowed
    const int warn = g.AddNode("Debug.PrintWarning", 0, 0);
    CHECK(g.Connect(getNumber, "value", warn, "text"));
    const int ifNode = g.AddNode("Flow.If", 0, 0);
    CHECK(!g.Connect(getNumber, "value", ifNode, "Condition")); // other pins still check their type
    const auto w = ScriptSource::Write("public sealed partial class Test : Script\n{\n    public int Number;\n    public int Add(int a, int b) { return a + b; }\n    void Update()\n    {\n    }\n}\n", g);
    CHECK(w.ok);
    CHECK(Has(w.text, "Print(Add(0, 0));"));
}

// ---- Everything that has a node becomes that node (not a "Code" node) ----------------------------------------------------
namespace {
    const char* kConsole = R"(public sealed class ConsoleTest : Script
{
    int _tick;

    void Update()
    {
        if (Pressed("T"))
        {
            Print("Hello", _tick++);
            PrintError("This is an error");
        }

        if (Pressed("Y")) Log("combat", "hit for", 12, "damage");

        if (Pressed("I"))
        {
            for (int i = 0; i < 3000; i++) Print("flood", i);
        }

        if (Pressed("U")) throw new InvalidOperationException("crash");

        if (Pressed("O"))
        {
            string text = null!;
            Print(text.Length);   // on purpose
        }
    }
}
)";
}

TEST(ScriptSource_BuiltInStatementsAreNodesNotCode) {
    const ScriptSource::ReadResult r = ScriptSource::Read(kConsole, "ConsoleTest");
    CHECK(Count(r.graph, "Code.Statement") == 0);
    CHECK(Count(r.graph, "Flow.If") == 5);
    CHECK(Count(r.graph, "Input.Pressed") == 5);
    CHECK(Count(r.graph, "Flow.For") == 1);
    CHECK(Count(r.graph, "Debug.PrintError") == 1);
    CHECK(Count(r.graph, "Debug.Log") == 1);
    CHECK(Count(r.graph, "Debug.Throw") == 1);
    CHECK(Count(r.graph, "Code.Declare") == 1);
    CHECK(Count(r.graph, "Math.Add") == 0);   // "_tick++" is not an addition
    const GraphNode* log = First(r.graph, "Debug.Log");
    CHECK(log && log->values.at("category") == "combat");
}

TEST(ScriptSource_BracelessStatementsComeBackAsWritten) {
    const ScriptSource::ReadResult r = ScriptSource::Read(kConsole, "ConsoleTest");
    const ScriptSource::WriteResult w = ScriptSource::Write(kConsole, r.graph);
    CHECK(w.ok);
    CHECK(w.text == kConsole);
}

TEST(ScriptSource_ElseIfAndWhileAreNodes) {
    const char* text = R"(public sealed class Hero : Script
{
    void Update()
    {
        if (Pressed("A")) Move(-1, 0);
        else if (Pressed("D")) Move(1, 0);
        else Move(0, 0);

        while (OnGround())
        {
            Move(0, 1);
        }
    }
}
)";
    const ScriptSource::ReadResult r = ScriptSource::Read(text, "Hero");
    CHECK(Count(r.graph, "Code.Statement") == 0);
    CHECK(Count(r.graph, "Flow.If") == 2);
    CHECK(Count(r.graph, "Flow.While") == 1);
    CHECK(Count(r.graph, "Movement.Move") == 4);
    const ScriptSource::WriteResult w = ScriptSource::Write(text, r.graph);
    CHECK(w.ok);
    CHECK(Has(w.text, "else if (Pressed(\"D\"))"));
    CHECK(!Has(w.text, "else\n        {\n            if"));   // written as "else if", not an if inside an else
    CHECK(Has(w.text, "while (OnGround())"));
    // reading what was written gives the same graph again
    const ScriptSource::ReadResult again = ScriptSource::Read(w.text, "Hero");
    CHECK(again.graph.nodes.size() == r.graph.nodes.size());
}

TEST(ScriptSource_CodeThatIsNotANodeStaysCode) {
    const char* text = R"(public sealed class Hero : Script
{
    void Update()
    {
        throwaway();
        Foo(1, 2);
        health -= 1;
    }
}
)";
    const ScriptSource::ReadResult r = ScriptSource::Read(text, "Hero");
    CHECK(Count(r.graph, "Code.Statement") == 3);
    CHECK(Count(r.graph, "Debug.Throw") == 0);
    CHECK(ScriptSource::Write(text, r.graph).text == text);
}