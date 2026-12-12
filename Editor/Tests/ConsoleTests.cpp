#include "Tests/TestFramework.h"

#include "Core/ConsoleModel.h"
#include "Core/Log.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

using namespace Sage;

namespace {
    LogEntry E(LogLevel level, const std::string& raw) { return Log::MakeEntry(level, raw); }
    std::filesystem::path TempFolder(const char* name) {
        auto p = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(p);
        return p;
    }
}

TEST(Log_SplitsSourceTags) {
    std::string source, text;
    Log::Split("[script] Hello", source, text);          CHECK(source == "script" && text == "Hello");
    Log::Split("[Vulkan ERROR] bad thing", source, text); CHECK(source == "vulkan" && text == "bad thing");
    Log::Split("Scripts: build FAILED", source, text);   CHECK(source == "script" && text == "build FAILED");
    Log::Split("RHI/Vulkan: no window", source, text);   CHECK(source == "rhi" && text == "no window");
    Log::Split("HUD text disabled: copy font", source, text); CHECK(source == "engine" && text == "HUD text disabled: copy font");
    Log::Split("C:\\game\\file.cs", source, text);       CHECK(source == "engine");
    Log::Split("[12] numbers are not sources", source, text); CHECK(source == "engine");
    Log::Split("plain", source, text);                   CHECK(source == "engine" && text == "plain");
}

TEST(Log_MultiLineBecomesDetail) {
    LogEntry e = Log::MakeEntry(LogLevel::Error, "[script] Player.Update threw\n   at Player.Update() in /x/Player.cs:line 12\n");
    CHECK(e.source == "script");
    CHECK(e.text == "Player.Update threw");
    CHECK(e.detail.find("Player.cs:line 12") != std::string::npos);
}

TEST(Log_GuessLevel) {
    CHECK(Log::GuessLevel("RHI: could not load") == LogLevel::Error);
    CHECK(Log::GuessLevel("texture skipped") == LogLevel::Warn);
    CHECK(Log::GuessLevel("all good") == LogLevel::Info);
}

TEST(Log_EntrySinkReceivesEntries) {
    int errors = 0; std::string lastSource;
    Log::SetEntrySink([&](const LogEntry& e) { if (e.level == LogLevel::Error) ++errors; lastSource = e.source; });
    SAGE_LOG_ERROR("[build] oops %d", 5);
    Log::SetEntrySink(nullptr);
    CHECK(errors == 1);
    CHECK(lastSource == "build");
}

TEST(Console_ParseCompilerLocation) {
    SourceLocation loc;
    CHECK(ParseCompilerLocation("Player.cs(3,7): error CS0103: The name 'x' does not exist", loc));
    CHECK(loc.file == "Player.cs" && loc.line == 3 && loc.column == 7);
    CHECK(ParseCompilerLocation("Blueprints/DoesSomething.g.cs(12,5,12,9): warning CS0168: unused", loc));
    CHECK(loc.file == "Blueprints/DoesSomething.g.cs" && loc.line == 12 && loc.column == 5);
    CHECK(!ParseCompilerLocation("Build FAILED.", loc));
    CHECK(!ParseCompilerLocation("Print(3): not a file", loc));   // no extension
}

TEST(Console_ParseStackLocation) {
    SourceLocation loc;
    const std::string trace =
        "   at Sage.ScriptRuntime.Foo() in C:\\engine\\SageScriptCore\\ScriptRuntime.cs:line 5\n"
        "   at Player.Update() in C:\\game\\Player.cs:line 42\n";
    CHECK(ParseStackLocation(trace, loc));
    CHECK(loc.file == "C:\\game\\Player.cs" && loc.line == 42);   // the engine's own frame is skipped
    CHECK(!ParseStackLocation("no frames here", loc));
}

TEST(Console_ScriptMessageWithLocationIsClickable) {
    // what Native LogAt delivers: the script's category as source, the file and line that wrote it
    ConsoleModel m;
    LogEntry e;
    e.source = "combat"; e.text = "hit for 12 damage"; e.file = "ConsoleTest.cs"; e.line = 21;
    m.Add(e);
    m.Flush(1.0);
    bool seen = false;
    m.Visit([&](const ConsoleRow& r) { seen = r.HasLocation() && r.entry.source == "combat" && r.entry.line == 21 && r.entry.text == "hit for 12 damage"; });
    CHECK(seen);
}

TEST(Log_FormatLineShowsTheScriptLine) {
    LogEntry e;
    e.source = "script"; e.text = "hello"; e.file = "ConsoleTest.cs"; e.line = 17; e.clock = "10:00:00.000";
    CHECK(Log::FormatLine(e).find("hello  @ ConsoleTest.cs:17") != std::string::npos);
    e.file.clear();
    CHECK(Log::FormatLine(e).find("@") == std::string::npos);
}

TEST(Console_WindowsStackTraceGivesLocation) {
    SourceLocation loc;
    const std::string trace =
        "   at ConsoleTest.Update() in C:\\dev\\SAGE\\Scripts\\GameScripts\\ConsoleTest.cs:line 28\n"
        "   at Sage.Interop.ScriptRuntime.Instance.Run(Action method, String methodName, Single dt) in C:\\dev\\SAGE\\Scripts\\SageScriptCore\\ScriptRuntime.cs:line 260";
    CHECK(ParseStackLocation(trace, loc));
    CHECK(loc.file == "C:\\dev\\SAGE\\Scripts\\GameScripts\\ConsoleTest.cs" && loc.line == 28);
}

TEST(Console_ErrorGetsLocationFromBuildLine) {
    ConsoleModel m;
    m.Add(E(LogLevel::Error, "[build] Player.cs(3,7): error CS0103: nope"));
    m.Flush(1.0);
    bool seen = false;
    m.Visit([&](const ConsoleRow& r) { seen = r.entry.file == "Player.cs" && r.entry.line == 3 && r.entry.source == "build"; });
    CHECK(seen);
}

TEST(Console_ExceptionGetsLocationFromTrace) {
    ConsoleModel m;
    m.Add(E(LogLevel::Error, "[script] Player.Update threw\n   at Player.Update() in /g/Player.cs:line 9"));
    m.Flush(1.0);
    bool seen = false;
    m.Visit([&](const ConsoleRow& r) { seen = r.entry.file == "/g/Player.cs" && r.entry.line == 9 && !r.entry.detail.empty(); });
    CHECK(seen);
}

TEST(Console_CollapsesRepeatsAndCounts) {
    ConsoleModel m;
    for (int i = 0; i < 50; ++i) m.Add(E(LogLevel::Info, "[script] tick"));
    m.Add(E(LogLevel::Warn, "careful"));
    m.Flush(1.0);
    CHECK(m.Size() == 2);
    const ConsoleCounts c = m.Counts();
    CHECK(c.messages == 50 && c.warnings == 1 && c.errors == 0);
}

TEST(Console_CollapseOffKeepsEveryRow) {
    ConsoleModel m;
    m.collapse = false;
    for (int i = 0; i < 5; ++i) m.Add(E(LogLevel::Info, "same"));
    m.Flush(1.0);
    CHECK(m.Size() == 5);
}

TEST(Console_InterleavedRepeatsWithinASecondCollapse) {
    ConsoleModel m;
    for (int i = 0; i < 10; ++i) { m.Add(E(LogLevel::Info, "[script] a")); m.Add(E(LogLevel::Info, "[script] b")); }
    m.Flush(5.0);
    CHECK(m.Size() == 2);
}

TEST(Console_CapsStoredRowsAndKeepsCountsRight) {
    ConsoleModel m(10);
    m.collapse = false;
    for (int i = 0; i < 100; ++i) { m.Add(E(LogLevel::Info, "m" + std::to_string(i))); m.Flush(i); }
    CHECK(m.Size() == 10);
    CHECK(m.Counts().messages == 10);
}

TEST(Console_FloodBecomesOneHiddenRowAndErrorsSurvive) {
    ConsoleModel m(100000);
    m.collapse = false;
    for (int i = 0; i < 3000; ++i) m.Add(E(LogLevel::Info, "spam " + std::to_string(i)));
    m.Add(E(LogLevel::Error, "the real problem"));
    m.Flush(1.0);
    CHECK(m.Size() <= static_cast<size_t>(ConsoleModel::kMaxPerFrame) + 3);
    bool flood = false, error = false;
    m.Visit([&](const ConsoleRow& r) {
        if (r.flood && r.entry.text.find("more messages hidden") != std::string::npos) flood = true;
        if (r.entry.text == "the real problem") error = true;
        });
    CHECK(flood);
    CHECK(error);
    CHECK(m.Counts().errors == 1);
}

TEST(Console_ErrorSerialCountsEveryError) {
    ConsoleModel m;
    const uint64_t before = m.ErrorSerial();
    m.Add(E(LogLevel::Error, "boom"));
    m.Add(E(LogLevel::Error, "boom"));   // collapsed into one row, still two errors
    m.Add(E(LogLevel::Warn, "hmm"));
    m.Flush(1.0);
    CHECK(m.ErrorSerial() == before + 2);
}

TEST(Console_FiltersByLevelSourceAndSearch) {
    ConsoleRow a, b;
    a.entry = E(LogLevel::Error, "[build] Player.cs(1,1): error CS1");
    b.entry = E(LogLevel::Info, "[script] hello world");
    ConsoleFilter f;
    CHECK(ConsoleModel::Matches(a, f) && ConsoleModel::Matches(b, f));
    f.error = false;
    CHECK(!ConsoleModel::Matches(a, f) && ConsoleModel::Matches(b, f));
    f = ConsoleFilter{}; f.hiddenSources.insert("script");
    CHECK(ConsoleModel::Matches(a, f) && !ConsoleModel::Matches(b, f));
    f = ConsoleFilter{}; f.search = "HELLO";
    CHECK(!ConsoleModel::Matches(a, f) && ConsoleModel::Matches(b, f));
}

TEST(Console_SourcesAreListed) {
    ConsoleModel m;
    m.Add(E(LogLevel::Info, "[script] a")); m.Add(E(LogLevel::Info, "[build] b")); m.Add(E(LogLevel::Info, "c"));
    m.Flush(1.0);
    const auto s = m.Sources();
    CHECK(s.size() == 3 && s[0] == "build" && s[1] == "engine" && s[2] == "script");
}

TEST(Console_ClearEmptiesEverything) {
    ConsoleModel m;
    m.Add(E(LogLevel::Error, "x")); m.Flush(1.0);
    m.Add(E(LogLevel::Error, "queued"));
    m.Clear(); m.Flush(2.0);
    CHECK(m.Size() == 0);
    CHECK(m.Counts().errors == 0);
}

TEST(Console_ThreadSafeAdd) {
    ConsoleModel m(100000);
    m.collapse = false;
    std::thread t1([&] { for (int i = 0; i < 2000; ++i) m.Add(E(LogLevel::Info, "t1")); });
    std::thread t2([&] { for (int i = 0; i < 2000; ++i) m.Add(E(LogLevel::Info, "t2")); });
    t1.join(); t2.join();
    for (int i = 0; i < 20; ++i) m.Flush(i);
    const ConsoleCounts c = m.Counts();
    CHECK(c.messages + 0 > 0);
    bool onlyFloodOrMessages = true;
    m.Visit([&](const ConsoleRow& r) { if (!r.flood && r.entry.text != "t1" && r.entry.text != "t2") onlyFloodOrMessages = false; });
    CHECK(onlyFloodOrMessages);
}

TEST(Console_BugReportListsErrorsAndNote) {
    ConsoleModel m;
    m.Add(E(LogLevel::Info, "fine")); m.Add(E(LogLevel::Error, "[build] Player.cs(2,2): error CS9")); m.Flush(1.0);
    const std::string report = m.BugReport("JOB 0.1 step 3");
    CHECK(report.find("JOB 0.1 step 3") != std::string::npos);
    CHECK(report.find("error CS9") != std::string::npos);
    CHECK(report.find("fine") == std::string::npos);   // only errors and warnings
    CHECK(report.find("1 errors") != std::string::npos);
}

TEST(Console_SessionLogWritesAndRotates) {
    const auto dir = TempFolder("sage_console_test_logs");
    {
        ConsoleModel m;
        m.Add(E(LogLevel::Info, "before the file")); m.Flush(1.0);
        CHECK(m.OpenSessionLog(dir));
        m.Add(E(LogLevel::Error, "[script] written")); m.Flush(2.0);
        std::ifstream in(m.SessionLogPath());
        std::stringstream all; all << in.rdbuf();
        CHECK(all.str().find("before the file") != std::string::npos);
        CHECK(all.str().find("[script] written") != std::string::npos);
    }
    // only the newest `keep` session files stay (names sort by time, so fake older ones)
    for (int i = 0; i < 8; ++i) { std::ofstream(dir / ("sage-2000010" + std::to_string(i) + "-000000.log")) << "old"; }
    SessionLog log;
    CHECK(log.Open(dir, 5));
    int logs = 0;
    for (auto& f : std::filesystem::directory_iterator(dir)) if (f.path().extension() == ".log") ++logs;
    CHECK(logs <= 5);

    // a file that grows past the limit is rolled into .old
    SessionLog small;
    CHECK(small.Open(TempFolder("sage_console_test_small"), 5, 200));
    for (int i = 0; i < 20; ++i) small.Append("0123456789012345678901234567890123456789");
    small.Flush();
    CHECK(std::filesystem::exists(small.Path().string() + ".old"));
    CHECK(std::filesystem::file_size(small.Path()) < 400);
}
TEST(Console_EngineMessagesCanBeHidden) {
    auto row = [](LogLevel level, const char* source, const char* text) {
        ConsoleRow r; r.entry.level = level; r.entry.source = source; r.entry.text = text; return r;
    };
    ConsoleFilter f;   // the model's default shows everything
    CHECK(ConsoleModel::Matches(row(LogLevel::Info, "rhi", "Metal device"), f));
    f.engineMessages = false;
    CHECK(!ConsoleModel::Matches(row(LogLevel::Info, "rhi", "Metal device"), f));
    CHECK(!ConsoleModel::Matches(row(LogLevel::Info, "scripting", ".NET runtime started"), f));
    CHECK(!ConsoleModel::Matches(row(LogLevel::Info, "script", "Scripts loaded: 11 script class(es)"), f));
    CHECK(ConsoleModel::Matches(row(LogLevel::Info, "script", "Player collected a coin"), f));   // the game's own Print stays
    CHECK(ConsoleModel::Matches(row(LogLevel::Warn, "rhi", "device lost"), f));                  // warnings and errors always show
    CHECK(ConsoleModel::Matches(row(LogLevel::Error, "scripting", "build failed"), f));
}

TEST(Console_StatusCountsSkipEngineMessagesWhenHidden) {
    ConsoleModel m;
    LogEntry a; a.source = "rhi"; a.text = "Metal device"; a.clock = "10:00:00.000"; m.Add(a);
    LogEntry b; b.source = "script"; b.text = "coin collected"; b.clock = "10:00:01.000"; m.Add(b);
    LogEntry c; c.source = "scripting"; c.text = ".NET runtime started"; c.clock = "10:00:02.000"; m.Add(c);
    m.Flush(1.0);
    CHECK(m.Counts().messages == 3);
    m.hideEngineMessages = true;
    CHECK(m.Counts().messages == 1);
    LogLevel level; std::string text;
    CHECK(m.Latest(level, text) && text == "coin collected");
}
