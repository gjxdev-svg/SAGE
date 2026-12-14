#include "Tests/TestFramework.h"

#include "Export/GameExporter.h"

#include <algorithm>
#include <vector>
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
            Put(kit / "kit.json", "{ \"platform\": \"linux-x64\", \"player\": \"SagePlayer\", \"playerDev\": \"SagePlayerDev\", \"layout\": \"data-folder\" }");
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

TEST(Export_WindowsPackage) {
    Fixture f("sage_export_windows");
    const fs::path kit = f.root / "kit" / "windows-x64";
    Put(kit / "kit.json", "{ \"platform\": \"windows-x64\", \"player\": \"SagePlayer.exe\", \"playerDev\": \"SagePlayerDev.exe\", \"layout\": \"data-folder\" }");
    Put(kit / "SagePlayer.exe", "release-win"); Put(kit / "SagePlayerDev.exe", "dev-win"); Put(kit / "Shaders" / "Sprite.spv");
    ExportOptions o = f.Options("windows-x64", false);
    o.kitDir = kit;
    ExportResult r = GameExporter::Export(o);
    CHECK(r.ok);
    const fs::path pkg = f.out / "My Game";
    CHECK(fs::exists(pkg / "My Game.exe"));
    CHECK(!fs::exists(pkg / "SagePlayer.exe") && !fs::exists(pkg / "SagePlayerDev.exe") && !fs::exists(pkg / "kit.json"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Shaders" / "Sprite.spv") && fs::exists(pkg / "SAGE_Data" / "Game" / "project.sage"));
    CHECK(!fs::exists(pkg / "Shaders") && !fs::exists(pkg / "Game"));   // tidy: only the exe and SAGE_Data
    CHECK(!fs::exists(pkg / "Info.plist") && !fs::exists(pkg / "Contents"));
    {   // scoped: Windows cannot delete a file that is still open, and the next Export replaces this folder
        std::ifstream in(pkg / "My Game.exe"); std::string s; in >> s;
        CHECK(s == "release-win");
    }
    o.development = true;
    CHECK(GameExporter::Export(o).ok);
    {
        std::ifstream in2(pkg / "My Game.exe"); std::string s2; in2 >> s2;
        CHECK(s2 == "dev-win");
    }
    // a Linux kit must not be passed off as a Windows one
    o.kitDir = f.kit; o.development = false;
    ExportResult bad = GameExporter::Export(o);
    CHECK(!bad.ok && bad.error.find("not a Windows player kit") != std::string::npos);
}

TEST(Export_WindowsReservedNames) {
    CHECK(GameExporter::SafeName("Con") == "Con_");
    CHECK(GameExporter::SafeName("nul") == "nul_");
    CHECK(GameExporter::SafeName("COM3") == "COM3_");
    CHECK(GameExporter::SafeName("Lpt9.demo") == "Lpt9.demo_");
    CHECK(GameExporter::SafeName("Console") == "Console");
    CHECK(GameExporter::SafeName("COM10") == "COM10");
}

TEST(Export_InstallKitAddsAPlatform) {
    Fixture f("sage_export_installkit");
    const fs::path download = f.root / "download" / "PlayerKit-windows-x64";
    Put(download / "kit.json", "{ \"platform\": \"windows-x64\", \"player\": \"SagePlayer.exe\", \"playerDev\": \"SagePlayerDev.exe\", \"layout\": \"data-folder\" }");
    Put(download / "SagePlayer.exe"); Put(download / "SagePlayerDev.exe"); Put(download / "Shaders" / "Sprite.spv");
    const fs::path root = f.root / "userkits";
    std::string error;
    // the kit folder itself, and the folder that holds it
    CHECK(GameExporter::InstallKit(download, root, error) == "windows-x64");
    CHECK(fs::exists(root / "windows-x64" / "Shaders" / "Sprite.spv"));
    fs::remove_all(root);
    CHECK(GameExporter::InstallKit(f.root / "download", root, error) == "windows-x64");
    auto list = GameExporter::Platforms({ root });
    for (const auto& p : list) CHECK(p.available == (p.id == "windows-x64"));
    // installing again replaces the old copy
    Put(root / "windows-x64" / "stale.txt");
    CHECK(GameExporter::InstallKit(download, root, error) == "windows-x64");
    CHECK(!fs::exists(root / "windows-x64" / "stale.txt"));
    CHECK(!fs::exists(root / "windows-x64.installing"));
}

TEST(Export_InstallKitRejectsBadKits) {
    Fixture f("sage_export_badkit");
    const fs::path root = f.root / "userkits";
    std::string error;
    CHECK(GameExporter::InstallKit(f.root / "out", root, error).empty() && !error.empty());           // no kit.json
    const fs::path odd = f.root / "odd";
    Put(odd / "kit.json", "{ \"platform\": \"../evil\", \"player\": \"P\", \"playerDev\": \"D\" }");
    Put(odd / "P"); Put(odd / "D");
    CHECK(GameExporter::InstallKit(odd, root, error).empty() && error.find("unknown platform") != std::string::npos);
    const fs::path half = f.root / "half";
    Put(half / "kit.json", "{ \"platform\": \"windows-x64\", \"player\": \"SagePlayer.exe\", \"playerDev\": \"SagePlayerDev.exe\", \"layout\": \"data-folder\" }");
    Put(half / "SagePlayer.exe");
    CHECK(GameExporter::InstallKit(half, root, error).empty() && error.find("incomplete") != std::string::npos);
    const fs::path notExe = f.root / "notexe";
    Put(notExe / "kit.json", "{ \"platform\": \"windows-x64\", \"player\": \"SagePlayer\", \"playerDev\": \"SagePlayerDev\" }");
    Put(notExe / "SagePlayer"); Put(notExe / "SagePlayerDev");
    CHECK(GameExporter::InstallKit(notExe, root, error).empty() && error.find(".exe") != std::string::npos);
    CHECK(!fs::exists(root / "windows-x64"));
}

TEST(Export_NamesAreSafe) {
    CHECK(GameExporter::SafeName("My: Game?") == "My Game");
    CHECK(GameExporter::SafeName("  ..  ") == "Game");
    EditorProject p; p.name = "Star Run"; p.player.companyName = "Rogue Flame";
    CHECK(GameExporter::BundleId(p) == "com.rogueflame.starrun");
}

TEST(Export_OldKitKeepsTheFlatLayout) {
    // a kit built before the SAGE_Data layout has a player that only finds its files beside itself
    Fixture f("sage_export_oldkit");
    const fs::path kit = f.root / "kit" / "windows-x64";
    Put(kit / "kit.json", "{ \"platform\": \"windows-x64\", \"player\": \"SagePlayer.exe\", \"playerDev\": \"SagePlayerDev.exe\" }");
    Put(kit / "SagePlayer.exe", "r"); Put(kit / "SagePlayerDev.exe", "d"); Put(kit / "Shaders" / "Sprite.spv");
    ExportOptions o = f.Options("windows-x64", false);
    o.kitDir = kit;
    CHECK(GameExporter::Export(o).ok);
    const fs::path pkg = f.out / "My Game";
    CHECK(fs::exists(pkg / "Shaders" / "Sprite.spv") && fs::exists(pkg / "Game" / "project.sage") && !fs::exists(pkg / "SAGE_Data"));
}

// A minimal Windows program with one 16 px bitmap icon, built byte by byte (what the player kit's exe has, in miniature).
static std::vector<uint8_t> MakePeWithIcon16(uint32_t& imageFileOffset) {
    std::vector<uint8_t> f(0x800, 0);
    auto p16 = [&](size_t at, uint32_t v) { f[at] = uint8_t(v); f[at + 1] = uint8_t(v >> 8); };
    auto p32 = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) f[at + i] = uint8_t(v >> (8 * i)); };
    f[0] = 'M'; f[1] = 'Z'; p32(0x3C, 0x40);
    std::memcpy(&f[0x40], "PE\0\0", 4);
    p16(0x44, 0x8664); p16(0x46, 1); p16(0x44 + 16, 240);       // machine, one section, optional header size
    p16(0x58, 0x20B); p32(0x58 + 108, 16);                       // PE32+, 16 data directories
    p32(0x58 + 112 + 2 * 8, 0x1000); p32(0x58 + 112 + 2 * 8 + 4, 0x600);   // resource table: RVA, size
    const size_t sec = 0x58 + 240;
    std::memcpy(&f[sec], ".rsrc", 5);
    p32(sec + 8, 0x600); p32(sec + 12, 0x1000); p32(sec + 16, 0x600); p32(sec + 20, 0x200);   // virtual size/address, raw size/offset
    const size_t rs = 0x200;                                     // the resource table: type -> id -> language -> data
    p16(rs + 14, 1);  p32(rs + 16, 3);      p32(rs + 20, 0x80000000u | 0x18);
    p16(rs + 0x18 + 14, 1); p32(rs + 0x18 + 16, 1); p32(rs + 0x18 + 20, 0x80000000u | 0x30);
    p16(rs + 0x30 + 14, 1); p32(rs + 0x30 + 16, 1033); p32(rs + 0x30 + 20, 0x48);
    p32(rs + 0x48, 0x1000 + 0x60); p32(rs + 0x48 + 4, 1128);
    const size_t img = rs + 0x60;
    p32(img, 40); p32(img + 4, 16); p32(img + 8, 32); p16(img + 12, 1); p16(img + 14, 32); p32(img + 20, 1088);
    imageFileOffset = uint32_t(img);
    return f;
}

TEST(PeIcon_ReplacesTheBitmapInPlace) {
    uint32_t at = 0;
    std::vector<uint8_t> pe = MakePeWithIcon16(at);
    const fs::path file = fs::temp_directory_path() / "sage_pe_test.exe";
    { std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(pe.data()), std::streamsize(pe.size())); }
    Icon::Image icon; icon.width = icon.height = 64; icon.rgba.assign(64 * 64 * 4, 0);
    for (size_t i = 0; i < icon.rgba.size(); i += 4) { icon.rgba[i] = 10; icon.rgba[i + 1] = 200; icon.rgba[i + 2] = 30; icon.rgba[i + 3] = 255; }
    std::string why;
    CHECK(PeIcon::ReplaceIcons(file, icon, &why) == 1);
    std::vector<uint8_t> after;
    { std::ifstream in(file, std::ios::binary); after.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()); }
    CHECK(after.size() == pe.size());                                   // nothing moved
    CHECK(after[at + 40] == 30 && after[at + 41] == 200 && after[at + 42] == 10 && after[at + 43] == 255);   // first pixel, BGRA
    size_t changed = 0, outside = 0;
    for (size_t i = 0; i < pe.size(); ++i) if (pe[i] != after[i]) { ++changed; if (i < at || i >= at + 1128) ++outside; }
    CHECK(changed > 0 && outside == 0);                                // only the icon image was touched
    std::error_code ec; fs::remove(file, ec);
}

TEST(PeIcon_LeavesOtherFilesAlone) {
    const fs::path file = fs::temp_directory_path() / "sage_not_a_pe.exe";
    { std::ofstream(file, std::ios::binary) << "this is a text file, not a program"; }
    Icon::Image icon; icon.width = icon.height = 32; icon.rgba.assign(32 * 32 * 4, 255);
    std::string why;
    CHECK(PeIcon::ReplaceIcons(file, icon, &why) == 0 && !why.empty());
    std::ifstream in(file, std::ios::binary); std::string back; std::getline(in, back);
    CHECK(back == "this is a text file, not a program");
    in.close(); std::error_code ec; fs::remove(file, ec);
}

TEST(Export_LinuxReleaseHasOnlyRuntimeAndGame) {
    Fixture f("sage_export_linux");
    ExportResult r = GameExporter::Export(f.Options("linux-x64", false));
    CHECK(r.ok);
    const fs::path pkg = f.out / "My Game";
    CHECK(fs::exists(pkg / "My Game"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Shaders" / "Sprite.spv"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "dotnet" / "host" / "x"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Assets" / "Fonts" / "Roboto-Medium.ttf"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Game" / "project.sage"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Game" / "Assets" / "Scenes" / "Main.scene"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Game" / "Assets" / "Art" / "a.png"));
    CHECK(!fs::exists(pkg / "SAGE_Data" / "Game" / "Assets" / "Art" / "b.tmp"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Game" / "GameScripts.dll"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Game" / "controls.input"));
    CHECK(fs::exists(pkg / "SAGE_Data" / "Game" / "scene_scripts.json"));
    CHECK(!fs::exists(pkg / "SAGE_Data" / "SagePlayerDev") && !fs::exists(pkg / "SAGE_Data" / "SagePlayer") && !fs::exists(pkg / "SAGE_Data" / "kit.json"));
    { std::vector<std::string> top; for (auto& e : fs::directory_iterator(pkg)) top.push_back(e.path().filename().string()); CHECK(top.size() == 3); }   // My Game, SAGE_Data, .sage-export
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
    CHECK(!fs::exists(f.out / "My Game" / "sage_icon_1024.png") && !fs::exists(f.out / "My Game" / "SAGE_Data" / "sage_icon_1024.png"));
    CHECK(fs::exists(f.out / "My Game" / "SAGE_Data" / "Game" / "icon.png"));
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
    CHECK(back.titleFormat == 2 && back.showSplash && back.iconPath.empty() && back.splashIconPath.empty());
    s.splashTitle = "Ember"; s.splashSubtitle = ""; s.splashShowIcon = false;
    const PlayerSettings sp = PlayerSettings::FromJson(s.ToJson());
    CHECK(sp.splashTitle == "Ember" && sp.splashSubtitle.empty() && !sp.splashShowIcon);
    CHECK(PlayerSettings{}.splashSubtitle == "Made with the SAGE engine" && PlayerSettings{}.splashShowIcon);
    PlayerSettings odd = PlayerSettings::FromJson(nlohmann::json{ { "titleFormat", 9 }, { "splashSeconds", 99 }, { "iconPath", "a/b.png" } });
    CHECK(odd.titleFormat == 2 && odd.splashSeconds == 10.0f && odd.iconPath == "a/b.png");
}

TEST(Export_SplashIconIsAGameFileOfItsOwn) {
    Fixture f("sage_export_splash");
    PutPng(f.project / "icon.png", SolidImage(256, 200, 50, 50));
    PutPng(f.project / "Assets" / "Icons" / "splash.png", SolidImage(256, 20, 20, 220));
    ExportOptions o = f.Options("linux-x64", false);
    EditorProject& p = o.project;
    p.player.splashIconPath = "Assets/Icons/splash.png";
    CHECK(GameExporter::Export(o).ok);
    const fs::path game = f.out / "My Game" / "SAGE_Data" / "Game";
    CHECK(fs::exists(game / "icon.png") && fs::exists(game / "splash_icon.png"));
    CHECK(GameExporter::ResolveSplashIcon(p) == f.project / "Assets" / "Icons" / "splash.png");
    p.player.splashIconPath = "Assets/Icons/missing.png";
    CHECK(GameExporter::ResolveSplashIcon(p).empty());
}
