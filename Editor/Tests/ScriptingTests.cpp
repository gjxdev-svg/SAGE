// Put this file in Editor/Tests/ScriptingTests.cpp  (the SageTests target picks up Tests/*.cpp).
// Replaces ScriptGraphTests.cpp and ScriptSourceTests.cpp.
#include "Tests/TestFramework.h"

#include "Scene/VisualScript/ApiNodes.h"
#include "Scene/VisualScript/CSharpSyntax.h"
#include "Scene/VisualScript/ScriptFiles.h"
#include "Scene/VisualScript/ScriptGraph.h"
#include "Scene/VisualScript/ScriptSource.h"

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace Sage;
namespace fs = std::filesystem;

namespace {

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

    int HatNamed(const ScriptGraph& g, const std::string& name) {
        for (const int h : g.Hats()) if (g.MethodName(h) == name) return h;
        return 0;
    }

    // The engine API, when the source tree is there (it is for a normal build of the repository).
    void LoadApi() {
        static bool done = false;
        if (done) return;
        done = true;
        const fs::path api = fs::path(__FILE__).parent_path().parent_path().parent_path() / "Scripts" / "SageScriptCore" / "Api";
        if (fs::exists(api)) ApiNodes::LoadFolder(api);
    }

    std::string Read(const fs::path& p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }

    const char* kShapes = R"(public sealed class Shapes : Script
{
    // how fast it goes
    public float speed = 5f;
    int _count;

    void Start()
    {
        Report();
        Heal(3);
        int total = Add(2, 3);
        Print("total", total);
    }

    void Update()
    {
        if (Pressed("Space") && _count < 3)
        {
            _count++;
            AddVelocity(0f, Boost(speed));
        }
        else if (Pressed("E"))
            _count = 0;   // reset
        for (int i = 0; i < 4; i++)
        {
            _count += i;
        }
        foreach (var item in new[] { 1, 2 })
        {
            Print(item);
        }
        switch (_count)
        {
            case 1:
            case 2:
                Print("small");
                break;
            default:
                break;
        }
    }

    void Report()
    {
        Print("count", _count);
    }

    void Heal(int amount)
    {
        _count += amount;
    }

    int Add(int a, int b)
    {
        return a + b;
    }

    float Boost(float amount) => amount * 2f;
}
)";

} // namespace

// ---- the reader ----------------------------------------------------------------------------------------------------
TEST(Syntax_StatementsAndRawFallback) {
    const std::string body = "int a = 1; if (a > 0) { a++; } else a--; try { a = 2; } catch { } var f = (int x) => x + 1; Foo(out var z);";
    const Cs::ParsedBlock pb = Cs::ParseStatements(body, 0, body.size());
    CHECK(pb.stmts.size() == 5);
    CHECK(pb.stmts[0]->kind == Cs::Stmt::Kind::Local);
    CHECK(pb.stmts[1]->kind == Cs::Stmt::Kind::If);
    CHECK(pb.stmts[2]->kind == Cs::Stmt::Kind::Raw);   // try
    CHECK(pb.stmts[3]->kind == Cs::Stmt::Kind::Local); // the lambda is one expression
    CHECK(pb.stmts[4]->kind == Cs::Stmt::Kind::ExprS);   // out var is kept as written
}

TEST(Syntax_Class_Members) {
    const Cs::ClassInfo ci = Cs::ScanClass(kShapes, "Shapes");
    CHECK(ci.found);
    int methods = 0, fields = 0;
    for (const Cs::Member& m : ci.members) { if (m.kind == Cs::Member::Kind::Method) ++methods; if (m.kind == Cs::Member::Kind::Field) ++fields; }
    CHECK(methods == 6);
    CHECK(fields == 2);
    CHECK(ci.members[0].doc.find("how fast") != std::string::npos);
}

// ---- reading -------------------------------------------------------------------------------------------------------
TEST(Read_FunctionShapes) {
    LoadApi();
    const auto r = ScriptSource::Read(kShapes, "Shapes");
    CHECK(r.foundClass);
    const ScriptGraph& g = r.graph;
    CHECK(g.variables.size() == 2);

    const GraphNode* report = g.Find(HatNamed(g, "Report"));   // no inputs, no output
    const GraphNode* heal = g.Find(HatNamed(g, "Heal"));       // input, no output
    const GraphNode* add = g.Find(HatNamed(g, "Add"));         // inputs and an output
    const GraphNode* boost = g.Find(HatNamed(g, "Boost"));     // expression-bodied
    CHECK(report && heal && add && boost);
    if (!(report && heal && add && boost)) return;
    CHECK(report->type == "Func.Define" && report->desc->outputs.empty());
    CHECK(heal->desc->outputs.size() == 1 && heal->desc->outputs[0].type == PinType::Int);
    CHECK(add->config["returns"] == "int" && add->desc->outputs.size() == 2);
    CHECK(boost->config.value("exprBody", false));

    CHECK(Count(g, "Call.Do") == 2);       // Report(); Heal(3);
    CHECK(Count(g, "Call.Value") == 2);    // Add(2, 3) and Boost(speed)
    CHECK(Count(g, "Flow.If") == 2);       // if + else if
    CHECK(Count(g, "Flow.For") == 1);
    CHECK(Count(g, "Flow.ForEach") == 1);
    CHECK(Count(g, "Flow.Switch") == 1);
    CHECK(Count(g, "Flow.Return") == 2);
    CHECK(Count(g, "Var.Declare") == 1);
    CHECK(Count(g, "Code.Statement") == 0);
    CHECK(g.Diagnose().empty());
}

TEST(Read_UnchangedFileIsWrittenBackIdentically) {
    LoadApi();
    const auto r = ScriptSource::Read(kShapes, "Shapes");
    const auto w = ScriptSource::Write(kShapes, r.graph);
    CHECK(w.ok);
    CHECK(w.text == kShapes);
}

TEST(Read_ApiCallsBecomeNodes) {
    LoadApi();
    if (!FindNodeDesc("Api.Print")) return;   // no source tree
    const auto r = ScriptSource::Read(kShapes, "Shapes");
    CHECK(Count(r.graph, "Api.Print") >= 3);
    CHECK(Count(r.graph, "Api.AddVelocity") + Count(r.graph, "Entity.AddVelocity") == 1);
    CHECK(Count(r.graph, "Api.Pressed") == 2);
}

TEST(Read_UnknownCodeStaysAsText) {
    LoadApi();
    const std::string cs = "public sealed class T : Script\n{\n    void Update()\n    {\n        try { Mystery(); } catch { }\n        var list = new List<int>();\n        list.Add(1);\n    }\n}\n";
    const auto r = ScriptSource::Read(cs, "T");
    CHECK(Count(r.graph, "Code.Statement") == 2);   // try + list.Add
    CHECK(ScriptSource::Write(cs, r.graph).text == cs);
}

// ---- writing -------------------------------------------------------------------------------------------------------
TEST(Write_ChangeOneValue_OnlyThatMethodChanges) {
    LoadApi();
    ScriptSource::ReadResult r = ScriptSource::Read(kShapes, "Shapes");
    ScriptGraph& g = r.graph;
    // Heal(3) -> Heal(9): the first Call.Do has the literal
    GraphNode* call = nullptr;
    for (GraphNode& n : g.nodes) if (n.type == "Call.Do" && n.config.value("target", "") == "Heal") call = &n;
    CHECK(call != nullptr);
    if (!call) return;
    g.SetValue(call->id, "amount", 9);
    const auto w = ScriptSource::Write(kShapes, g);
    CHECK(w.ok);
    CHECK(Has(w.text, "Heal(9);"));
    CHECK(Has(w.text, "int total = Add(2, 3);"));        // untouched statement keeps its text
    CHECK(Has(w.text, "_count = 0;   // reset"));        // ...and the comment after it
    CHECK(Has(w.text, "// how fast it goes"));           // the field's comment
    CHECK(Has(w.text, "float Boost(float amount) => amount * 2f;"));   // untouched method
    CHECK(Has(w.text, "else if (Pressed(\"E\"))\n            _count = 0;   // reset"));
}

TEST(Write_NewFunction_AllFourShapes) {
    LoadApi();
    ScriptSource::ReadResult r = ScriptSource::Read(ScriptFiles::NewScriptText("Shapes2"), "Shapes2");
    ScriptGraph& g = r.graph;
    const int a = g.AddNode("Func.Define", 0, 0, MakeFuncConfig("Ping", "void", {}));
    const int b = g.AddNode("Func.Define", 0, 0, MakeFuncConfig("Damage", "void", { FuncSig::Param{ "amount", "int", "" } }));
    const int c = g.AddNode("Func.Define", 0, 0, MakeFuncConfig("Seven", "int", {}));
    const int d = g.AddNode("Func.Define", 0, 0, MakeFuncConfig("Twice", "float", { FuncSig::Param{ "x", "float", "" } }));
    for (const int id : { c, d }) {
        const int ret = g.AddNode("Flow.Return", 0, 0, nlohmann::json{ { "hasValue", true } });
        CHECK(g.Connect(id, kNext, ret, kFlowInPin));
        if (id == c) g.SetValue(ret, "value", 7);
        else {
            const int mul = g.AddNode("Op.Math", 0, 0);
            g.SetValue(mul, "op", "*"); g.SetValue(mul, "b", 2.0);
            const int get = g.AddNode("Var.Get", 0, 0);
            g.SetValue(get, "name", "x");
            CHECK(g.Connect(get, "value", mul, "a"));
            CHECK(g.Connect(mul, "value", ret, "value"));
        }
    }
    (void)a; (void)b;
    CHECK(g.Diagnose().empty());
    const auto w = ScriptSource::Write(ScriptFiles::NewScriptText("Shapes2"), g);
    CHECK(w.ok);
    CHECK(Has(w.text, "void Ping()"));
    CHECK(Has(w.text, "void Damage(int amount)"));
    CHECK(Has(w.text, "int Seven()"));
    CHECK(Has(w.text, "return 7;"));
    CHECK(Has(w.text, "float Twice(float x)"));
    CHECK(Has(w.text, "return x * 2f;") || Has(w.text, "return x * 2;"));
    // and it reads back as the same four functions
    const auto back = ScriptSource::Read(w.text, "Shapes2");
    CHECK(Count(back.graph, "Func.Define") == 4);
}

TEST(Write_DeleteAndAddMembers) {
    LoadApi();
    ScriptSource::ReadResult r = ScriptSource::Read(kShapes, "Shapes");
    ScriptGraph& g = r.graph;
    const int report = HatNamed(g, "Report");
    for (const GraphNode& n : std::vector<GraphNode>(g.nodes))   // the call to it goes too
        if (n.type == "Call.Do" && n.config.value("target", "") == "Report") g.RemoveNode(n.id);
    g.RemoveNode(report);
    g.variables.push_back(Variable{ "lives", "int", "3", "public", "", "", "" });
    const auto w = ScriptSource::Write(kShapes, g);
    CHECK(w.ok);
    CHECK(!Has(w.text, "void Report()"));
    CHECK(Has(w.text, "public int lives = 3;"));
    CHECK(Has(w.text, "int Add(int a, int b)"));
}

TEST(Write_Errors_BlockTheSave) {
    LoadApi();
    ScriptSource::ReadResult r = ScriptSource::Read(kShapes, "Shapes");
    GraphNode* add = r.graph.Find(HatNamed(r.graph, "Add"));
    for (const GraphLink& l : std::vector<GraphLink>(r.graph.links)) if (l.from == add->id) r.graph.RemoveLink(l);   // Add no longer returns
    const auto w = ScriptSource::Write(kShapes, r.graph);
    CHECK(!w.ok);
    CHECK(Has(w.error, "Add"));
}

TEST(Layout_IsKeptWhileTheMethodIsUnchanged) {
    LoadApi();
    ScriptSource::ReadResult r = ScriptSource::Read(kShapes, "Shapes");
    r.graph.Find(HatNamed(r.graph, "Heal"))->x = 1234.0f;
    const std::string layout = ScriptSource::MakeLayout(r.graph, kShapes);
    const auto again = ScriptSource::Read(kShapes, "Shapes", layout);
    CHECK(again.graph.Find(HatNamed(again.graph, "Heal"))->x == 1234.0f);
    // a changed method is arranged again
    std::string edited = kShapes;
    edited.replace(edited.find("_count += amount;"), 17, "_count += amount * 2;");
    const auto moved = ScriptSource::Read(edited, "Shapes", layout);
    CHECK(moved.graph.Find(HatNamed(moved.graph, "Heal"))->x != 1234.0f);
}

TEST(Generate_ImpureValueUsedTwice_IsComputedOnce) {
    LoadApi();
    if (!FindNodeDesc("Api.Spawn")) return;
    ScriptGraph g = ScriptGraph::MakeEmpty("T");
    const int hat = HatNamed(g, "Update");
    const int spawn = g.AddNode("Api.Spawn", 0, 0);
    const int a = g.AddNode("Eval.Do", 0, 0), b = g.AddNode("Eval.Do", 0, 0);
    CHECK(g.Connect(hat, kNext, a, kFlowInPin));
    CHECK(g.Connect(a, kNext, b, kFlowInPin));
    CHECK(g.Connect(spawn, "value", a, "value"));
    CHECK(g.Connect(spawn, "value", b, "value"));
    const std::string text = g.GenerateMethod(hat, "    ");
    size_t count = 0, at = 0;
    while ((at = text.find("Spawn(", at)) != std::string::npos) { ++count; ++at; }
    CHECK(count == 1);
}

TEST(Connect_Rules) {
    ScriptGraph g = ScriptGraph::MakeEmpty("T");
    const int hat = HatNamed(g, "Update");
    const int iff = g.AddNode("Flow.If", 0, 0);
    const int num = g.AddNode("Op.Math", 0, 0);
    std::string why;
    CHECK(g.Connect(hat, kNext, iff, kFlowInPin));
    CHECK(!g.Connect(iff, "True", hat, kFlowInPin, &why));           // hats have no flow input
    CHECK(!g.Connect(num, "value", iff, kFlowInPin, &why));          // value into flow
    CHECK(g.Connect(num, "value", iff, "Condition", &why));          // Any into Bool is fine
    const int cmp = g.AddNode("Op.Compare", 0, 0);
    CHECK(g.Connect(cmp, "value", num, "a", &why));
    CHECK(!g.Connect(num, "value", cmp, "a", &why));                 // a loop of values
}

// ---- engine API as nodes --------------------------------------------------------------------------------------------
TEST(Api_NodesComeFromTheCSharpSource) {
    const std::vector<NodeDesc> d = ApiNodes::Scan({
        "public static partial class Api {\n"
        "    /// <summary>Adds speed.</summary>\n    [Blueprint(\"Movement\")] public static void Push(float x = 0f, float y = 0f, bool reset = false) { }\n"
        "    [Blueprint(\"Math\")] public static float Half(float v) => v / 2f;\n"
        "    [Blueprint(\"Debug\")] public static void Say(params object?[] values) { }\n"
        "    public static void Hidden() { }\n}\n"
        "public readonly partial record struct Entity {\n"
        "    [Blueprint(\"Objects\")] public void Wave(float turns) { }\n}\n" });
    CHECK(d.size() == 4);
    const NodeDesc* push = nullptr; const NodeDesc* say = nullptr; const NodeDesc* wave = nullptr;
    for (const NodeDesc& n : d) { if (n.call == "Push") push = &n; if (n.call == "Say") say = &n; if (n.call == "Wave") wave = &n; }
    CHECK(push && say && wave);
    if (!(push && say && wave)) return;
    CHECK(push->doc == "Adds speed." && push->category == "Movement" && push->kind == NodeKind::Action);
    CHECK(push->inputs.size() == 3 && push->inputs[2].optional);
    CHECK(!say->variadic.empty());
    CHECK(wave->hasTarget && wave->inputs[0].name == "target");
}

// ---- files ---------------------------------------------------------------------------------------------------------
TEST(Files_CreateRenameDuplicateDelete) {
    const fs::path dir = fs::temp_directory_path() / "sage_scripting_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    CHECK(ScriptFiles::Create(dir, "Alpha", 1).ok);
    CHECK(!ScriptFiles::Create(dir, "Alpha").ok);          // exists
    CHECK(!ScriptFiles::Create(dir, "class").ok);          // C# word
    CHECK(ScriptFiles::Duplicate(dir, "Alpha", "Beta").ok);
    CHECK(Has(Read(dir / "Beta.cs"), "class Beta"));
    CHECK(ScriptFiles::Rename(dir, "Beta", "Gamma").ok);
    CHECK(fs::exists(dir / "Gamma.cs") && !fs::exists(dir / "Beta.cs"));
    CHECK(ScriptFiles::Delete(dir, "Gamma").ok);
    CHECK(!fs::exists(dir / "Gamma.cs"));
    // the example script reads cleanly
    LoadApi();
    const auto r = ScriptSource::Read(Read(dir / "Alpha.cs"), "Alpha");
    CHECK(r.foundClass && r.graph.Diagnose().empty());
    fs::remove_all(dir, ec);
}

TEST(RealScripts_RoundTripUnchanged) {
    LoadApi();
    const fs::path dir = fs::path(__FILE__).parent_path().parent_path().parent_path() / "Scripts" / "GameScripts";
    if (!fs::exists(dir)) return;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() != ".cs") continue;
        const std::string text = Read(e.path());
        const std::string cls = ScriptSource::FirstScriptClass(text);
        if (cls.empty()) continue;
        const auto r = ScriptSource::Read(text, cls);
        const auto w = ScriptSource::Write(text, r.graph);
        if (!w.ok || w.text != text) std::fprintf(stderr, "    round trip changed %s\n", e.path().filename().string().c_str());
        CHECK(w.ok);
        CHECK(w.text == text);
    }
}

TEST(Scripting_CoroutineScriptHasNoProblemsAndRoundTrips) {
    const std::string cs =
        "using System.Collections;\n\npublic sealed class Co : Script\n{\n"
        "    void Start() => StartRoutine(Run());\n\n"
        "    IEnumerator Run()\n    {\n        yield return new WaitSeconds(1f);\n        Print(\"done\");\n    }\n}\n";
    const auto r = ScriptSource::Read(cs, "Co");
    CHECK(r.foundClass);
    CHECK(r.graph.Diagnose().empty());
    CHECK(ScriptSource::Write(cs, r.graph).text == cs);
}
