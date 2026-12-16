// Put this file in Editor/UI/EditorProject.cpp
#include "UI/EditorProject.h"

#include "Core/Log.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>

namespace Sage {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::string ReadAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Does not touch the file (and its modification time) when the content is already right.
void WriteIfChanged(const fs::path& p, const std::string& text) {
    if (ReadAll(p) == text) return;
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) { SAGE_LOG_WARN("Cannot write %s", PathToUtf8(p).c_str()); return; }
    out << text;
}

std::string XmlEscape(const std::string& s) {
    std::string r;
    for (char c : s) {
        switch (c) {
            case '&': r += "&amp;"; break;
            case '<': r += "&lt;";  break;
            case '>': r += "&gt;";  break;
            case '"': r += "&quot;"; break;
            default:  r += c;
        }
    }
    return r;
}

} // namespace

// ---- EditorProject ------------------------------------------------------------------------------------------------
bool EditorProject::HasScripts() const {
    std::error_code ec;
    return fs::exists(ScriptsProject(), ec);
}

bool EditorProject::Load(const fs::path& folderOrFile, EditorProject& out, std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };

    std::error_code ec;
    fs::path file = folderOrFile;
    if (fs::is_directory(folderOrFile, ec)) file = folderOrFile / kProjectFileName;

    std::ifstream in(file, std::ios::binary);
    if (!in) return fail("cannot open " + PathToUtf8(file));

    json doc = json::parse(in, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object() || doc.value("format", std::string()) != kProjectFormat)
        return fail(PathToUtf8(file) + " is not a SAGE project file");

    EditorProject project;
    project.root       = fs::absolute(file.parent_path(), ec).lexically_normal();
    project.name       = doc.value("name", PathToUtf8(project.root.filename()));
    project.startScene = doc.value("startScene", std::string("Scenes/Main.scene"));
    project.previewMap = doc.value("previewMap", std::string());
    if (doc.contains("player")) project.player = PlayerSettings::FromJson(doc["player"]);
    out = std::move(project);
    return true;
}

bool EditorProject::Save(std::string* error) const {
    json doc = json::object();
    doc["format"]     = kProjectFormat;
    doc["version"]    = 1;
    doc["name"]       = name;
    doc["startScene"] = startScene;
    if (!previewMap.empty()) doc["previewMap"] = previewMap;
    doc["player"] = player.ToJson();

    std::error_code ec;
    fs::create_directories(root, ec);
    std::ofstream out(FilePath(), std::ios::binary | std::ios::trunc);
    if (!out) {
        if (error) *error = "cannot write " + PathToUtf8(FilePath());
        return false;
    }
    out << doc.dump(2) << "\n";
    return true;
}

void EditorProject::WriteMachineFiles(const fs::path& scriptCoreDll, const fs::path& dotnetRoot,
                                      const fs::path& controlsTargets) const {
    if (HasScripts() && !scriptCoreDll.empty()) {
        const std::string props =
            "<Project>\n"
            "  <!-- Written by the SAGE editor for this machine every time the project is opened. Do not commit. -->\n"
            "  <PropertyGroup>\n"
            "    <SageScriptCoreDll>" + XmlEscape(PathToUtf8(scriptCoreDll)) + "</SageScriptCoreDll>\n"
            "    <SageControlsTargets>" + XmlEscape(PathToUtf8(controlsTargets)) + "</SageControlsTargets>\n"
            "  </PropertyGroup>\n"
            "</Project>\n";
        WriteIfChanged(ScriptsDir() / "Sage.user.props", props);
    }

#ifdef SAGE_SCRIPT_TARGET_FRAMEWORK
    // A project made by an older editor may target an older .NET than SageScriptCore (error CS1705 when building scripts).
    // Bring its GameScripts.csproj to the engine's .NET; nothing else in the file is touched.
    if (HasScripts()) {
        std::ifstream in(ScriptsProject(), std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        const std::string open = "<TargetFramework>", close = "</TargetFramework>";
        const size_t a = text.find(open), b = a == std::string::npos ? a : text.find(close, a);
        if (b != std::string::npos) {
            const std::string current = text.substr(a + open.size(), b - a - open.size());
            if (current.rfind("net", 0) == 0 && current != SAGE_SCRIPT_TARGET_FRAMEWORK) {
                text.replace(a + open.size(), current.size(), SAGE_SCRIPT_TARGET_FRAMEWORK);
                std::ofstream out(ScriptsProject(), std::ios::binary | std::ios::trunc);
                out << text;
            }
        }
    }
#endif

    if (HasScripts() && !dotnetRoot.empty()) {
        json sdk = json::object();
        sdk["version"]         = "11.0.100";
        sdk["rollForward"]     = "latestFeature";
        sdk["allowPrerelease"] = false;
        std::string dotnetPath = PathToUtf8(dotnetRoot);
        std::replace(dotnetPath.begin(), dotnetPath.end(), '\\', '/');   // forward slashes read well in JSON on every OS
        sdk["paths"]           = json::array({ dotnetPath, "$host$" });
        sdk["errorMessage"]    = "The .NET SDK bundled with the SAGE engine was not found. Open this project once in the SAGE editor.";
        json doc = json::object();
        doc["sdk"] = std::move(sdk);
        WriteIfChanged(root / "global.json", doc.dump(2) + "\n");
    }

    std::error_code ec;
    if (!fs::exists(root / ".gitignore", ec)) {
        WriteIfChanged(root / ".gitignore",
                       "/Library/\n"
                       "/Scripts/bin/\n"
                       "/Scripts/obj/\n"
                       "/Scripts/Sage.user.props\n"
                       "/global.json\n"
                       "imgui.ini\n");
    }
}

// ---- ProjectRegistry ----------------------------------------------------------------------------------------------
fs::path ProjectRegistry::DefaultFile() {
    char* pref = SDL_GetPrefPath("SOL", "SAGE");   // %APPDATA%\SOL\SAGE\ on Windows; created if missing
    fs::path dir = pref ? PathFromUtf8(pref) : fs::path(".");
    if (pref) SDL_free(pref);
    return dir / "projects.json";
}

ProjectRegistry::ProjectRegistry(fs::path file) : m_file(std::move(file)) {}

void ProjectRegistry::Load() {
    m_entries.clear();
    std::ifstream in(m_file, std::ios::binary);
    if (!in) return;
    json doc = json::parse(in, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("projects") || !doc["projects"].is_array()) return;
    for (const json& p : doc["projects"]) {
        if (!p.is_object() || !p.contains("path") || !p["path"].is_string()) continue;
        m_entries.push_back({ p.value("name", std::string("Project")), p["path"].get<std::string>() });
    }
}

void ProjectRegistry::Save() const {
    json list = json::array();
    for (const Entry& e : m_entries) list.push_back({ { "name", e.name }, { "path", e.path } });
    json doc = json::object();
    doc["format"]   = "sage.projects";
    doc["projects"] = std::move(list);

    std::error_code ec;
    fs::create_directories(m_file.parent_path(), ec);
    std::ofstream out(m_file, std::ios::binary | std::ios::trunc);
    if (out) out << doc.dump(2) << "\n";
}

void ProjectRegistry::Touch(const EditorProject& project) {
    const std::string path = PathToUtf8(project.root);
    m_entries.erase(std::remove_if(m_entries.begin(), m_entries.end(), [&](const Entry& e) { return e.path == path; }),
                    m_entries.end());
    m_entries.insert(m_entries.begin(), Entry{ project.name, path });
    if (m_entries.size() > 20) m_entries.resize(20);
}

void ProjectRegistry::Remove(const std::string& path) {
    m_entries.erase(std::remove_if(m_entries.begin(), m_entries.end(), [&](const Entry& e) { return e.path == path; }),
                    m_entries.end());
}

fs::path ProjectRegistry::MostRecentValid() const {
    std::error_code ec;
    for (const Entry& e : m_entries) {
        const fs::path root = PathFromUtf8(e.path);
        if (fs::exists(root / kProjectFileName, ec)) return root;
    }
    return {};
}

} // namespace Sage
