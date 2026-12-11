#include "Tests/TestFramework.h"

#include "Export/GameExporter.h"

#include <filesystem>
#include <fstream>

using namespace Sage;
namespace fs = std::filesystem;

namespace {
    void Put(const fs::path& file, const std::string& text = "x") {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }

    struct Fixture {
        fs::path root, kit, project, out;
        Fixture(const char* name) {
            root = fs::temp_directory_path() / name;
            fs::remove_all(root);
            kit = root / "kit" / "linux-x64";
            Put(kit / "kit.json", "{ \"platform\": \"linux-x64\", \"player\": \"SagePlayer\", \"playerDev\": \"SagePlayerDev\" }");
            Put(kit / "SagePlayer", "release"); Put(kit / "SagePlayerDev", "dev");
            Put(kit / "Shaders" / "Sprite.spv"); Put(kit / "dotnet" / "host" / "x"); Put(kit / "SageScriptCore.dll");
            Put(kit / "Assets" / "Fonts" / "Roboto-Medium.ttf");
            Put(kit / "Frameworks" / "SDL3.framework" / "SDL3");
            project = root / "My Game";
            Put(project / "project.sage", "{}");
            Put(project / "Assets" / "Scenes" / "Main.scene", "{}");
            Put(project / "Assets" / "Art" / "a.png"); Put(project / "Assets" / "Art" / "b.tmp");
            Put(project / "Library" / "Scripts" / "GameScripts.dll", "dll");
            Put(project / "Scripts" / "controls.input", "c"); Put(project / "scene_scripts.json", "{}");
            out = root / "out";
        }
        ExportOptions Options(const char* platform, bool dev) const {
            ExportOptions o;
            o.project.name = "My: Game"; o.project.root = project; o.project.startScene = "Scenes/Main.scene";
            o.platform = platform; o.development = dev; o.outputDir = out; o.kitDir = kit;
            o.gameAssembly = project / "Library" / "Scripts" / "GameScripts.dll";
            o.controlsFile = project / "Scripts" / "controls.input";
            o.attachmentsFile = project / "scene_scripts.json";
            return o;
        }
        ~Fixture() { std::error_code ec; fs::remove_all(root, ec); }
    };
}

TEST(Export_NamesAreSafe) {
    CHECK(GameExporter::SafeName("My: Game?") == "My Game");
    CHECK(GameExporter::SafeName("  ..  ") == "Game");
    EditorProject p; p.name = "Star Run"; p.player.companyName = "Rogue Flame";
    CHECK(GameExporter::BundleId(p) == "com.rogueflame.starrun");
}

TEST(Export_LinuxReleaseHasOnlyRuntimeAndGame) {
    Fixture f("sage_export_linux");
    ExportResult r = GameExporter::Export(f.Options("linux-x64", false));
    CHECK(r.ok);
    const fs::path pkg = f.out / "My Game";
    CHECK(fs::exists(pkg / "My Game"));
    CHECK(fs::exists(pkg / "Shaders" / "Sprite.spv"));
    CHECK(fs::exists(pkg / "dotnet" / "host" / "x"));
    CHECK(fs::exists(pkg / "Assets" / "Fonts" / "Roboto-Medium.ttf"));
    CHECK(fs::exists(pkg / "Game" / "project.sage"));
    CHECK(fs::exists(pkg / "Game" / "Assets" / "Scenes" / "Main.scene"));
    CHECK(fs::exists(pkg / "Game" / "Assets" / "Art" / "a.png"));
    CHECK(!fs::exists(pkg / "Game" / "Assets" / "Art" / "b.tmp"));
    CHECK(fs::exists(pkg / "Game" / "GameScripts.dll"));
    CHECK(fs::exists(pkg / "Game" / "controls.input"));
    CHECK(fs::exists(pkg / "Game" / "scene_scripts.json"));
    CHECK(!fs::exists(pkg / "SagePlayerDev") && !fs::exists(pkg / "SagePlayer") && !fs::exists(pkg / "kit.json"));
    CHECK(!fs::exists(pkg / "Scripts") && !fs::exists(pkg / "Library"));   // no sources, no editor files
    std::ifstream in(pkg / "My Game"); std::string s; in >> s;
    CHECK(s == "release");
}

TEST(Export_DevelopmentUsesTheDevPlayer) {
    Fixture f("sage_export_dev");
    ExportResult r = GameExporter::Export(f.Options("linux-x64", true));
    CHECK(r.ok);
    std::ifstream in(f.out / "My Game" / "My Game"); std::string s; in >> s;
    CHECK(s == "dev");
}

TEST(Export_MacBundleLayout) {
    Fixture f("sage_export_mac");
    ExportResult r = GameExporter::Export(f.Options("macos-arm64", false));
    CHECK(r.ok);
    const fs::path app = f.out / "My Game.app" / "Contents";
    CHECK(fs::exists(app / "MacOS" / "My Game"));
    CHECK(fs::exists(app / "Info.plist"));
    CHECK(fs::exists(app / "Resources" / "Shaders" / "Sprite.spv"));
    CHECK(fs::exists(app / "Resources" / "Game" / "project.sage"));
    CHECK(fs::exists(app / "Frameworks" / "SDL3.framework" / "SDL3"));
    CHECK(!fs::exists(app / "Resources" / "Frameworks"));
    std::ifstream in(app / "Info.plist"); std::string plist((std::istreambuf_iterator<char>(in)), {});
    CHECK(plist.find("<string>My Game</string>") != std::string::npos);
    CHECK(plist.find("com.game.mygame") != std::string::npos);
}

TEST(Export_ReplacesOwnOutputButNotOtherFolders) {
    Fixture f("sage_export_replace");
    CHECK(GameExporter::Export(f.Options("linux-x64", false)).ok);
    Put(f.out / "My Game" / "stale.txt");
    CHECK(GameExporter::Export(f.Options("linux-x64", false)).ok);
    CHECK(!fs::exists(f.out / "My Game" / "stale.txt"));

    fs::remove_all(f.out / "My Game" / ".sage-export");
    ExportResult r = GameExporter::Export(f.Options("linux-x64", false));
    CHECK(!r.ok);                                      // a folder we did not make is never deleted
    CHECK(r.error.find("not made by the exporter") != std::string::npos);
}

TEST(Export_ReportsMissingPieces) {
    Fixture f("sage_export_missing");
    ExportOptions o = f.Options("windows-x64", false);
    o.kitDir = f.root / "nothing";
    CHECK(!GameExporter::Export(o).ok);
    o = f.Options("linux-x64", false);
    fs::remove(f.project / "Assets" / "Scenes" / "Main.scene");
    ExportResult r = GameExporter::Export(o);
    CHECK(!r.ok && r.error.find("start scene") != std::string::npos);
}

TEST(Export_PlatformsListKitsThatExist) {
    Fixture f("sage_export_platforms");
    auto list = GameExporter::Platforms({ f.root / "kit" });
    int available = 0;
    for (const auto& p : list) { available += p.available; if (p.id == "linux-x64") CHECK(p.available); }
    CHECK(available == 1);
    CHECK(list.size() == 5);
}
