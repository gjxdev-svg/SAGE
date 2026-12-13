#include "Tests/TestFramework.h"

#include "Export/GameExporter.h"

#include <algorithm>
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

namespace {
    Icon::Image SolidImage(uint32_t size, uint8_t r, uint8_t g, uint8_t b) {
        Icon::Image img;
        img.width = img.height = size;
        img.rgba.resize(size_t(size) * size * 4);
        for (size_t i = 0; i < img.rgba.size(); i += 4) { img.rgba[i] = r; img.rgba[i + 1] = g; img.rgba[i + 2] = b; img.rgba[i + 3] = 255; }
        return img;
    }
    void PutPng(const fs::path& file, const Icon::Image& img) {
        fs::create_directories(file.parent_path());
        const std::vector<uint8_t> bytes = Icon::EncodePng(img);
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
}

TEST(Icon_PngEncoderRoundTrips) {
    Icon::Image img = SolidImage(5, 10, 20, 30);
    img.rgba[7] = 128;   // one half-transparent pixel
    const std::vector<uint8_t> png = Icon::EncodePng(img);
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &w, &h, &n, 4);
    CHECK(px != nullptr);
    if (!px) return;
    CHECK(w == 5 && h == 5);
    CHECK(std::equal(img.rgba.begin(), img.rgba.end(), px));
    stbi_image_free(px);
}

TEST(Icon_ResizeKeepsColorAndCropsToSquare) {
    Icon::Image wide;
    wide.width = 8; wide.height = 4; wide.rgba.resize(8 * 4 * 4);
    for (size_t i = 0; i < wide.rgba.size(); i += 4) { wide.rgba[i] = 200; wide.rgba[i + 3] = 255; }
    const Icon::Image small = Icon::ResizeBox(wide, 2);
    CHECK(small.Valid() && small.width == 2 && small.height == 2);
    CHECK(small.rgba[0] == 200 && small.rgba[3] == 255);
}

TEST(Icon_IcnsFileIsWellFormed) {
    const std::vector<uint8_t> icns = Icon::BuildIcns(SolidImage(256, 255, 128, 0));
    CHECK(icns.size() > 16);
    CHECK(icns[0] == 'i' && icns[1] == 'c' && icns[2] == 'n' && icns[3] == 's');
    const uint32_t total = (uint32_t(icns[4]) << 24) | (uint32_t(icns[5]) << 16) | (uint32_t(icns[6]) << 8) | icns[7];
    CHECK(total == icns.size());
    // every entry: type, length, PNG signature; the lengths add up to the file
    size_t at = 8; int entries = 0;
    while (at + 8 <= icns.size()) {
        const uint32_t len = (uint32_t(icns[at + 4]) << 24) | (uint32_t(icns[at + 5]) << 16) | (uint32_t(icns[at + 6]) << 8) | icns[at + 7];
        CHECK(len > 16 && at + len <= icns.size());
        CHECK(icns[at + 9] == 'P' && icns[at + 10] == 'N' && icns[at + 11] == 'G');
        at += len; ++entries;
    }
    CHECK(at == icns.size());
    CHECK(entries >= 8);
}

TEST(Export_MacAppGetsTheProjectIcon) {
    Fixture f("sage_export_icon");
    PutPng(f.project / "icon.png", SolidImage(256, 200, 50, 50));
    ExportResult r = GameExporter::Export(f.Options("macos-arm64", false));
    CHECK(r.ok);
    const fs::path app = f.out / "My Game.app" / "Contents";
    CHECK(fs::exists(app / "Resources" / "AppIcon.icns"));
    CHECK(fs::exists(app / "Resources" / "Game" / "icon.png"));
    std::ifstream in(app / "Info.plist"); std::string plist((std::istreambuf_iterator<char>(in)), {});
    CHECK(plist.find("<key>CFBundleIconFile</key>") != std::string::npos);
}

TEST(Export_IconFromSettingsBeatsIconPng_AndTheEngineIconIsTheFallback) {
    Fixture f("sage_export_icon2");
    PutPng(f.kit / "sage_icon_1024.png", SolidImage(128, 0, 0, 255));
    EditorProject p; p.root = f.project;

    CHECK(GameExporter::ResolveIcon(p, f.kit) == f.kit / "sage_icon_1024.png");       // nothing chosen: the engine icon
    PutPng(f.project / "icon.png", SolidImage(128, 1, 1, 1));
    CHECK(GameExporter::ResolveIcon(p, f.kit) == f.project / "icon.png");             // convention file
    PutPng(f.project / "Art" / "logo.png", SolidImage(128, 2, 2, 2));
    p.player.iconPath = "Art/logo.png";
    CHECK(GameExporter::ResolveIcon(p, f.kit) == f.project / "Art" / "logo.png");     // Player Settings wins
    p.player.iconPath = "Art/missing.png";
    CHECK(GameExporter::ResolveIcon(p, f.kit) == f.project / "icon.png");             // a wrong path falls back

    // the kit's own icon never ends up in the game
    CHECK(GameExporter::Export(f.Options("linux-x64", false)).ok);
    CHECK(!fs::exists(f.out / "My Game" / "sage_icon_1024.png"));
    CHECK(fs::exists(f.out / "My Game" / "Game" / "icon.png"));
}

TEST(PlayerSettings_WindowTitleFormats) {
    PlayerSettings s;
    s.titleFormat = 0;
    CHECK(s.WindowTitle("Proj", "macOS", "Metal") == "Proj");
    s.titleFormat = 1;
    CHECK(s.WindowTitle("Proj", "macOS", "Metal") == "Proj | SAGE | macOS | Metal");
    s.titleFormat = 2;
    CHECK(s.WindowTitle("Proj", "Windows", "Vulkan") == "Proj | SAGE | Windows - Vulkan");
    s.productName = "Ember";   // the product name wins over the project name
    CHECK(s.WindowTitle("Proj", "Linux", "Vulkan") == "Ember | SAGE | Linux - Vulkan");

    const PlayerSettings back = PlayerSettings::FromJson(s.ToJson());
    CHECK(back.titleFormat == 2 && back.showSplash && back.iconPath.empty());
    s.splashTitle = "Ember"; s.splashSubtitle = ""; s.splashShowIcon = false;
    const PlayerSettings sp = PlayerSettings::FromJson(s.ToJson());
    CHECK(sp.splashTitle == "Ember" && sp.splashSubtitle.empty() && !sp.splashShowIcon);
    CHECK(PlayerSettings{}.splashSubtitle == "Made with the SAGE engine" && PlayerSettings{}.splashShowIcon);
    PlayerSettings odd = PlayerSettings::FromJson(nlohmann::json{ { "titleFormat", 9 }, { "splashSeconds", 99 }, { "iconPath", "a/b.png" } });
    CHECK(odd.titleFormat == 2 && odd.splashSeconds == 10.0f && odd.iconPath == "a/b.png");
}
