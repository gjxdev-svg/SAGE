#pragma once

// Put this file in Editor/Export/GameExporter.h
//
// Packs a game into a folder (Windows, Linux) or an app bundle (macOS) that runs without the editor.
// The package is the engine's player plus the game's own data, nothing else:
//
//   macOS    <Name>.app/Contents/MacOS/<Name>                     the player
//                       /Resources/{Shaders, dotnet, SageScriptCore.*, Assets/Fonts}    engine runtime
//                       /Resources/Game/{project.sage, Assets/, GameScripts.dll, controls.input, scene_scripts.json}
//                       /Frameworks/SDL3.framework (when the player links it dynamically)
//   others   <Name>/<Name>[.exe]  + the same runtime files beside it + Game/
//
// The player comes from a "player kit" (PlayerKit/<platform>/, assembled by the SagePlayerKit build target). A kit only
// exists for platforms it was built on, so a platform without a kit is listed but cannot be exported to yet.
// No ImGui and no editor code is in a release player; a development player adds the debug overlay.

#include "Export/IconWriter.h"
#include "Export/PeIcon.h"
#include "UI/EditorProject.h"

#include <stb_image.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace Sage {

struct ExportPlatform {
    std::string           id;        // "macos-arm64"
    std::string           label;     // "macOS (Apple silicon)"
    std::string           os;        // "macos" | "windows" | "linux"
    bool                  available = false;
    std::filesystem::path kitDir;    // where its player kit was found
};

struct ExportOptions {
    EditorProject         project;
    std::string           platform;               // ExportPlatform::id
    bool                  development = false;    // development player: F9 debug overlay, script error console
    std::filesystem::path outputDir;              // the package is created inside this folder
    std::filesystem::path kitDir;                 // the kit of 'platform'
    std::filesystem::path gameAssembly;           // compiled GameScripts.dll (empty: the project has no scripts)
    std::filesystem::path controlsFile;           // controls.input (may not exist)
    std::filesystem::path attachmentsFile;        // scene_scripts.json (may not exist)
};

struct ExportResult {
    bool                     ok = false;
    std::string              error;
    std::filesystem::path    output;              // the .app or the folder
    std::filesystem::path    executable;
    uint64_t                 files = 0;
    uint64_t                 bytes = 0;
    std::vector<std::string> log;
};

class GameExporter {
public:
    static std::vector<ExportPlatform> Platforms(const std::vector<std::filesystem::path>& kitRoots) {
        struct Row { const char* id; const char* label; const char* os; };
        static const Row rows[] = {
            { "macos-arm64",   "macOS (Apple silicon)", "macos"   },
            { "macos-x64",     "macOS (Intel)",         "macos"   },
            { "windows-x64",   "Windows (64-bit)",      "windows" },
            { "linux-x64",     "Linux (x86-64)",        "linux"   },
            { "linux-arm64",   "Linux (ARM64)",         "linux"   },
        };
        std::vector<ExportPlatform> out;
        for (const Row& r : rows) {
            ExportPlatform p;
            p.id = r.id; p.label = r.label; p.os = r.os;
            for (const auto& root : kitRoots) {
                std::error_code ec;
                if (std::filesystem::exists(root / r.id / "kit.json", ec)) { p.available = true; p.kitDir = root / r.id; break; }
            }
            out.push_back(std::move(p));
        }
        return out;
    }

    // Adds a player kit built elsewhere (for example the PlayerKit-windows-x64 download of the Players workflow) to
    // 'kitRoot'/<platform>/, which is where Platforms() looks. 'source' is the kit folder (the one holding kit.json), or a
    // folder that contains exactly one such folder, which is what an unzipped download usually is.
    // Returns the platform id on success, an empty string and 'error' otherwise.
    static std::string InstallKit(const std::filesystem::path& source, const std::filesystem::path& kitRoot, std::string& error) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path dir = source;
        if (!fs::exists(dir / "kit.json", ec)) {
            fs::path found;
            int count = 0;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_directory(ec) && fs::exists(it->path() / "kit.json", ec)) { found = it->path(); ++count; }
            if (count != 1) { error = PathToUtf8(source) + " is not a player kit (no kit.json in it). Pick the unzipped PlayerKit-<platform> folder."; return {}; }
            dir = found;
        }
        std::string text;
        {
            std::ifstream in(dir / "kit.json", std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        const std::string platform = JsonField(text, "platform");
        const std::string player   = JsonField(text, "player");
        const std::string playerDev = JsonField(text, "playerDev");
        // only the platforms the exporter knows: the id becomes a folder name, so nothing else is accepted
        static const char* known[] = { "macos-arm64", "macos-x64", "windows-x64", "linux-x64", "linux-arm64" };
        if (std::none_of(std::begin(known), std::end(known), [&](const char* k) { return platform == k; })) {
            error = "kit.json names an unknown platform (\"" + platform + "\")."; return {};
        }
        for (const std::string& f : { player, playerDev }) {
            if (f.empty() || f.find_first_of("/\\") != std::string::npos || !fs::exists(dir / f, ec)) {
                error = "The player kit is incomplete: " + (f.empty() ? std::string("a player") : f) + " is missing."; return {};
            }
        }
        if (platform.rfind("windows", 0) == 0 && PathToUtf8(fs::path(player).extension()) != ".exe") {
            error = "kit.json says Windows but " + player + " is not an .exe."; return {};
        }

        const fs::path dest = kitRoot / platform;
        const fs::path temp = kitRoot / (platform + ".installing");
        fs::remove_all(temp, ec);
        fs::create_directories(temp, ec);
        fs::copy(dir, temp, fs::copy_options::recursive | fs::copy_options::overwrite_existing | fs::copy_options::skip_symlinks, ec);
        if (ec) { error = "Cannot copy the kit: " + ec.message(); fs::remove_all(temp, ec); return {}; }
        fs::remove_all(dest, ec);
        fs::rename(temp, dest, ec);
        if (ec) { error = "Cannot install the kit into " + PathToUtf8(dest) + ": " + ec.message(); fs::remove_all(temp, ec); return {}; }
        return platform;
    }

    // "My Game: Part 2" -> "My Game Part 2": safe as a file name on every platform
    static std::string SafeName(const std::string& name) {
        std::string s;
        for (unsigned char c : name) {
            if (c < 32 || std::string("<>:\"/\\|?*").find(char(c)) != std::string::npos) continue;
            s += char(c);
        }
        while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
        while (!s.empty() && s.front() == ' ') s.erase(s.begin());
        if (s.empty()) return "Game";
        // Windows cannot create a file called CON, NUL, COM1 ... (with or without an extension): "Con" becomes "Con_"
        std::string stem = s.substr(0, s.find('.'));
        while (!stem.empty() && stem.back() == ' ') stem.pop_back();
        std::string up;
        for (unsigned char c : stem) up += char(std::toupper(c));
        static const char* reserved[] = { "CON", "PRN", "AUX", "NUL" };
        bool bad = std::any_of(std::begin(reserved), std::end(reserved), [&](const char* r) { return up == r; });
        if (!bad && up.size() == 4 && (up.rfind("COM", 0) == 0 || up.rfind("LPT", 0) == 0) && up[3] >= '1' && up[3] <= '9') bad = true;
        return bad ? s + "_" : s;
    }

    static std::string DisplayName(const EditorProject& p) {
        return p.player.productName.empty() ? p.name : p.player.productName;
    }

    static std::string BundleId(const EditorProject& p) {
        if (!p.player.bundleId.empty()) return p.player.bundleId;
        auto slug = [](const std::string& s, const char* fallback) {
            std::string r;
            for (unsigned char c : s) if (std::isalnum(c)) r += char(std::tolower(c));
            return r.empty() ? std::string(fallback) : r;
        };
        return "com." + slug(p.player.companyName, "game") + "." + slug(DisplayName(p), "app");
    }

    static ExportResult Export(const ExportOptions& o) {
        namespace fs = std::filesystem;
        ExportResult r;
        auto fail = [&](const std::string& m) { r.ok = false; r.error = m; return r; };
        std::error_code ec;

        const bool mac = o.platform.rfind("macos", 0) == 0;
        const bool win = o.platform.rfind("windows", 0) == 0;
        const std::string name = SafeName(DisplayName(o.project));

        // --- the kit
        std::string kitText;
        {
            std::ifstream in(o.kitDir / "kit.json", std::ios::binary);
            if (!in) return fail("No player kit for " + o.platform + " (" + PathToUtf8(o.kitDir / "kit.json") + " is missing). Build the SagePlayerKit target on that platform and copy PlayerKit/" + o.platform + " here.");
            kitText.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        const std::string playerFile = JsonField(kitText, o.development ? "playerDev" : "player");
        const std::string otherFile  = JsonField(kitText, o.development ? "player" : "playerDev");
        // kits built since the tidy layout know to look in SAGE_Data; an older kit's player only finds its files beside itself
        const bool tidy = !mac && JsonField(kitText, "layout") == "data-folder";
        if (playerFile.empty() || !fs::exists(o.kitDir / playerFile, ec)) return fail("The player kit is incomplete: " + playerFile + " is missing.");
        if (win && PathToUtf8(fs::path(playerFile).extension()) != ".exe")
            return fail("This is not a Windows player kit (" + playerFile + " is not an .exe). Use the PlayerKit-windows-x64 kit.");

        // --- the game
        const fs::path assets = o.project.AssetsDir();
        if (!fs::is_directory(assets, ec)) return fail("The project has no Assets folder.");
        if (!fs::exists(o.project.StartScenePath(), ec))
            return fail("The start scene " + PathToUtf8(o.project.StartScenePath()) + " does not exist. Save the scene first.");
        const bool hasScripts = !o.gameAssembly.empty();
        if (hasScripts && !fs::exists(o.gameAssembly, ec)) return fail("GameScripts.dll was not built.");

        // --- the output location; an old export of the same game is replaced, anything else is left alone
        if (o.outputDir.empty()) return fail("Choose an output folder.");
        fs::create_directories(o.outputDir, ec);
        if (ec) return fail("Cannot create " + PathToUtf8(o.outputDir) + ": " + ec.message());
        const fs::path package = o.outputDir / (mac ? name + ".app" : name);
        const fs::path marker  = package / (mac ? "Contents/.sage-export" : ".sage-export");
        if (fs::exists(package, ec)) {
            if (!fs::exists(marker, ec)) return fail(PathToUtf8(package) + " already exists and was not made by the exporter. Pick another output folder or remove it.");
            fs::remove_all(package, ec);
            if (ec) return fail("Cannot replace " + PathToUtf8(package) + ": " + ec.message() + " (is the game still running?)");
        }

        const fs::path exeDir  = mac ? package / "Contents" / "MacOS" : package;
        // Windows/Linux (new kits) keep the folder tidy: the player next to one data folder (Core/BasePath.h looks for this name)
        const fs::path dataDir = mac ? package / "Contents" / "Resources" : (tidy ? package / "SAGE_Data" : package);
        const fs::path gameDir = dataDir / "Game";
        fs::create_directories(exeDir, ec);
        fs::create_directories(gameDir, ec);
        if (ec) return fail("Cannot create " + PathToUtf8(package) + ": " + ec.message());
        { std::ofstream(marker) << "SAGE export\n"; }

        auto copyFile = [&](const fs::path& from, const fs::path& to) {
            std::error_code e;
            fs::create_directories(to.parent_path(), e);
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, e);
            if (e) { r.error = "Cannot copy " + PathToUtf8(from) + ": " + e.message(); return false; }
            ++r.files; r.bytes += fs::file_size(to, e);
            return true;
        };
        auto copyTree = [&](const fs::path& from, const fs::path& to, auto&& skip) {
            std::error_code e;
            for (fs::recursive_directory_iterator it(from, fs::directory_options::skip_permission_denied, e), end; !e && it != end; it.increment(e)) {
                const fs::path rel = fs::relative(it->path(), from, e);
                if (skip(rel)) { if (it->is_directory()) it.disable_recursion_pending(); continue; }
                if (it->is_symlink(e)) continue;
                if (it->is_directory(e)) { fs::create_directories(to / rel, e); continue; }
                if (it->is_regular_file(e) && !copyFile(it->path(), to / rel)) return false;
            }
            if (e) { r.error = "Cannot read " + PathToUtf8(from) + ": " + e.message(); return false; }
            return true;
        };

        // the player itself
        const std::string exeName = name + (win ? ".exe" : "");
        if (!copyFile(o.kitDir / playerFile, exeDir / exeName)) return fail(r.error);
#ifndef _WIN32
        fs::permissions(exeDir / exeName, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                        fs::perms::others_read | fs::perms::others_exec, fs::perm_options::add, ec);
#endif
        r.executable = exeDir / exeName;
        r.log.push_back(std::string(o.development ? "Development" : "Release") + " player for " + o.platform);

        // the engine runtime: everything in the kit except the players, the manifest and the macOS frameworks
        auto skipKit = [&](const fs::path& rel) {
            const std::string top = PathToUtf8(*rel.begin());
            return top == playerFile || top == otherFile || top == "kit.json" || top == kDefaultIconFile || (mac && top == "Frameworks");
        };
        if (!copyTree(o.kitDir, dataDir, skipKit)) return fail(r.error);
        if (mac && fs::exists(o.kitDir / "Frameworks", ec) &&
            !copyTree(o.kitDir / "Frameworks", package / "Contents" / "Frameworks", [](const fs::path&) { return false; })) return fail(r.error);
        r.log.push_back("Engine runtime (renderer shaders, .NET runtime, script core)");

        // the game
        if (!copyFile(o.project.FilePath(), gameDir / kProjectFileName)) return fail(r.error);
        if (!copyTree(assets, gameDir / "Assets", [](const fs::path& rel) {
                const std::string ext = PathToUtf8(rel.extension());
                const std::string top = PathToUtf8(*rel.begin());
                return ext == ".tmp" || top == ".DS_Store" || PathToUtf8(rel.filename()) == ".DS_Store";
            })) return fail(r.error);

        // the game icon: the one chosen in Player Settings, else icon.png in the project, else the SAGE icon from the kit
        const fs::path iconSource = ResolveIcon(o.project, o.kitDir);
        Icon::Image icon;
        if (!iconSource.empty()) {
            if (!copyFile(iconSource, gameDir / "icon.png")) return fail(r.error);   // the window icon at run time
            // the splash shows the game's own icon only: a marker says the icon above is the engine's fallback
            if (iconSource.filename() == kDefaultIconFile) { std::ofstream(gameDir / "icon_is_default", std::ios::binary).put('\n'); }
            icon = LoadIcon(iconSource);
            if (!icon.Valid()) r.log.push_back("Icon " + PathToUtf8(iconSource) + " could not be read: the app gets no icon (use a PNG)");
            else if (icon.width != icon.height) r.log.push_back("Icon is not square (" + std::to_string(icon.width) + "x" + std::to_string(icon.height) + "): the middle is used");
            else if (icon.width < 256) r.log.push_back("Icon is small (" + std::to_string(icon.width) + " px): 1024x1024 looks best");
        }
        // the splash screen's own icon, a second file: the game icon above is for the window, taskbar and the exe
        const fs::path splashSource = ResolveSplashIcon(o.project);
        if (!splashSource.empty()) {
            if (!copyFile(splashSource, gameDir / "splash_icon.png")) return fail(r.error);
            r.log.push_back("Splash icon (" + PathToUtf8(splashSource.filename()) + ")");
        }
        // Windows: the same icon goes into the .exe itself (Explorer, taskbar, shortcuts), where a PNG next to it cannot reach
        if (win && icon.Valid() && iconSource.filename() != kDefaultIconFile) {
            std::string why;
            const int n = PeIcon::ReplaceIcons(exeDir / exeName, icon, &why);
            r.log.push_back(n > 0 ? "Exe icon (" + std::to_string(n) + " sizes)" : "The .exe keeps the SAGE icon: " + why);
        }
        if (hasScripts && !copyFile(o.gameAssembly, gameDir / "GameScripts.dll")) return fail(r.error);
        if (fs::exists(o.controlsFile, ec) && !copyFile(o.controlsFile, gameDir / "controls.input")) return fail(r.error);
        if (fs::exists(o.attachmentsFile, ec) && !copyFile(o.attachmentsFile, gameDir / "scene_scripts.json")) return fail(r.error);
        r.log.push_back("Game data: project.sage, Assets, " + std::string(hasScripts ? "GameScripts.dll, " : "") + "controls, script attachments");

        if (mac) {
            std::ofstream plist(package / "Contents" / "Info.plist", std::ios::binary);
            plist << InfoPlist(o.project, name, BundleId(o.project), icon.Valid());
            plist.close();
            if (!plist) return fail("Cannot write Info.plist");
            r.log.push_back("Info.plist (" + BundleId(o.project) + ")");
            if (icon.Valid()) {
                const std::vector<uint8_t> icns = Icon::BuildIcns(icon);
                std::ofstream f(package / "Contents" / "Resources" / "AppIcon.icns", std::ios::binary);
                f.write(reinterpret_cast<const char*>(icns.data()), static_cast<std::streamsize>(icns.size()));
                f.close();
                if (!f) return fail("Cannot write AppIcon.icns");
                r.log.push_back("App icon (AppIcon.icns from " + PathToUtf8(iconSource.filename()) + ")");
            }
#ifdef __APPLE__
            // an ad-hoc signature keeps the bundle consistent on this Mac; distributing it to other Macs needs a Developer ID
            const std::string cmd = "codesign --force --deep --sign - " + ShellQuote(PathToUtf8(package)) + " >/dev/null 2>&1";
            r.log.push_back(std::system(cmd.c_str()) == 0 ? "Signed (ad-hoc)" : "codesign failed: the app is unsigned");
#else
            r.log.push_back("Not signed (macOS apps are signed on a Mac). Run: codesign --force --deep --sign - <app>");
#endif
        }

        r.output = package;
        r.ok = true;
        return r;
    }

private:
    // Value of a top-level string field in the kit manifest (one flat object we write ourselves).
    static std::string JsonField(const std::string& text, const std::string& key) {
        const std::string pat = "\"" + key + "\"";
        size_t at = text.find(pat);
        if (at == std::string::npos) return {};
        at = text.find('"', text.find(':', at + pat.size()) + 1);
        if (at == std::string::npos) return {};
        const size_t end = text.find('"', at + 1);
        return end == std::string::npos ? std::string() : text.substr(at + 1, end - at - 1);
    }

    static std::string ShellQuote(const std::string& s) {
        std::string q = "'";
        for (char c : s) { if (c == '\'') q += "'\\''"; else q += c; }
        return q + "'";
    }

    static std::string XmlEscape(const std::string& s) {
        std::string r;
        for (char c : s) {
            switch (c) { case '&': r += "&amp;"; break; case '<': r += "&lt;"; break; case '>': r += "&gt;"; break; default: r += c; }
        }
        return r;
    }

    static constexpr const char* kDefaultIconFile = "sage_icon_1024.png";

    static Icon::Image LoadIcon(const std::filesystem::path& file) {
        Icon::Image img;
        int w = 0, h = 0, n = 0;
        unsigned char* px = stbi_load(PathToUtf8(file).c_str(), &w, &h, &n, 4);
        if (!px) return img;
        img.width = static_cast<uint32_t>(w); img.height = static_cast<uint32_t>(h);
        img.rgba.assign(px, px + size_t(w) * h * 4);
        stbi_image_free(px);
        return img;
    }

public:
    // The icon file a project's export uses: Player Settings, then icon.png in the project folder, then the engine's own.
    static std::filesystem::path ResolveIcon(const EditorProject& p, const std::filesystem::path& kitDir) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!p.player.iconPath.empty()) {
            fs::path chosen = PathFromUtf8(p.player.iconPath);
            if (chosen.is_relative()) chosen = p.root / chosen;
            if (fs::is_regular_file(chosen, ec)) return chosen;
        }
        if (fs::is_regular_file(p.root / "icon.png", ec)) return p.root / "icon.png";
        if (fs::is_regular_file(kitDir / kDefaultIconFile, ec)) return kitDir / kDefaultIconFile;
        return {};
    }

    // The splash's own icon: Player Settings > Splash icon. Empty when none is set (the splash then uses the game icon).
    static std::filesystem::path ResolveSplashIcon(const EditorProject& p) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (p.player.splashIconPath.empty()) return {};
        fs::path chosen = PathFromUtf8(p.player.splashIconPath);
        if (chosen.is_relative()) chosen = p.root / chosen;
        return fs::is_regular_file(chosen, ec) ? chosen : fs::path();
    }

private:
    static std::string InfoPlist(const EditorProject& p, const std::string& exe, const std::string& id, bool hasIcon) {
        const std::string display = XmlEscape(DisplayName(p));
        const std::string version = XmlEscape(p.player.version.empty() ? "1.0.0" : p.player.version);
        return std::string("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
            "<plist version=\"1.0\">\n<dict>\n") +
            "    <key>CFBundleName</key>               <string>" + display + "</string>\n"
            "    <key>CFBundleDisplayName</key>        <string>" + display + "</string>\n"
            "    <key>CFBundleIdentifier</key>         <string>" + XmlEscape(id) + "</string>\n"
            "    <key>CFBundleExecutable</key>         <string>" + XmlEscape(exe) + "</string>\n" +
            (hasIcon ? "    <key>CFBundleIconFile</key>           <string>AppIcon</string>\n" : "") +
            "    <key>CFBundlePackageType</key>        <string>APPL</string>\n"
            "    <key>CFBundleShortVersionString</key> <string>" + version + "</string>\n"
            "    <key>CFBundleVersion</key>            <string>" + version + "</string>\n"
            "    <key>LSMinimumSystemVersion</key>     <string>12.0</string>\n"
            "    <key>NSHighResolutionCapable</key>    <true/>\n"
            "</dict>\n</plist>\n";
    }
};

} // namespace Sage
