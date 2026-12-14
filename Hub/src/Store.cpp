#include "Store.h"

#include "UI/ActiveProject.h"   // Sage::ProjectHost::CreateProject, DefaultProjectsFolder: the same code the editor uses
#include "UI/EditorProject.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

#ifndef SAGE_HUB_VERSION
#define SAGE_HUB_VERSION "0.0.1"
#endif
#ifndef SAGE_SAMPLES_DIR
#define SAGE_SAMPLES_DIR ""
#endif
#ifndef SAGE_EDITOR_BUILD_HINT
#define SAGE_EDITOR_BUILD_HINT ""
#endif

namespace Hub {

using nlohmann::json;
using Sage::PathFromUtf8;
using Sage::PathToUtf8;

namespace {

constexpr const char* kEditorExe =
#if defined(_WIN32)
    "MyEngine.exe";
#else
    "MyEngine";
#endif

fs::path BasePath() {
    const char* base = SDL_GetBasePath();
    return base ? fs::path(PathFromUtf8(base)) : fs::path();
}

std::time_t ToTimeT(const fs::file_time_type& ft) {
    // file_clock -> system_clock without clock_cast, which not every standard library has yet
    const auto sys = std::chrono::system_clock::now() + (ft - fs::file_time_type::clock::now());
    return std::chrono::system_clock::to_time_t(std::chrono::time_point_cast<std::chrono::system_clock::duration>(sys));
}

std::string Trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n' || s.back() == '\r')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

std::string CanonKey(const fs::path& p) {
    std::error_code ec;
    fs::path c = fs::weakly_canonical(p, ec);
    return PathToUtf8(ec ? p : c);
}

// A file, a folder, a SAGE.app or a build folder -> the editor executable inside it (empty if there is none).
fs::path ResolveEditorExe(const fs::path& picked, int depth = 0) {
    std::error_code ec;
    if (picked.empty() || depth > 3) return {};
    if (fs::is_regular_file(picked, ec)) return picked;
    if (!fs::is_directory(picked, ec)) return {};

    if (picked.extension() == ".app") {
        const fs::path inside = picked / "Contents" / "MacOS" / kEditorExe;
        if (fs::is_regular_file(inside, ec)) return inside;
        return {};
    }
    if (fs::is_regular_file(picked / kEditorExe, ec)) return picked / kEditorExe;
    if (fs::is_directory(picked / "SAGE Editor.app", ec)) return ResolveEditorExe(picked / "SAGE Editor.app", depth + 1);
    if (fs::is_directory(picked / "SAGE.app", ec)) return ResolveEditorExe(picked / "SAGE.app", depth + 1);
    if (fs::is_directory(picked / "build", ec))    return ResolveEditorExe(picked / "build", depth + 1);
    return {};
}

// macOS: the bundle's Info.plist says what the version is without starting anything.
std::string VersionFromPlist(const fs::path& exe) {
    const fs::path plist = exe.parent_path().parent_path() / "Info.plist";
    std::ifstream in(plist, std::ios::binary);
    if (!in) return {};
    std::stringstream ss; ss << in.rdbuf();
    const std::string text = ss.str();
    const size_t key = text.find("<key>CFBundleShortVersionString</key>");
    if (key == std::string::npos) return {};
    const size_t open = text.find("<string>", key);
    const size_t close = open == std::string::npos ? open : text.find("</string>", open);
    if (open == std::string::npos || close == std::string::npos) return {};
    return Trim(text.substr(open + 8, close - open - 8));
}

// Asks the editor itself: `MyEngine --version` prints the number and exits. An editor too old to know the flag would
// open its window instead, so it gets a few seconds and is then closed again.
std::string VersionFromProcess(const fs::path& exe) {
    const std::string exeUtf8 = PathToUtf8(exe);
    const char* args[] = { exeUtf8.c_str(), "--version", nullptr };
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, const_cast<char**>(args));
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,  SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_Process* process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!process) return {};

    std::string out;
    bool finished = false;
    for (int waited = 0; waited < 4000; waited += 20) {
        int code = 0;
        if (SDL_WaitProcess(process, false, &code)) { finished = true; break; }
        SDL_Delay(20);
    }
    if (finished) {
        size_t size = 0; int code = 0;
        if (void* data = SDL_ReadProcess(process, &size, &code)) {
            out.assign(static_cast<const char*>(data), size);
            SDL_free(data);
        }
    } else {
        SDL_KillProcess(process, true);
        int code = 0; SDL_WaitProcess(process, true, &code);
    }
    SDL_DestroyProcess(process);

    out = Trim(out);
    if (out.empty() || !std::isdigit(static_cast<unsigned char>(out[0]))) return {};
    size_t end = 0;
    while (end < out.size() && (std::isalnum(static_cast<unsigned char>(out[end])) || out[end] == '.' || out[end] == '-' || out[end] == '+')) ++end;
    return out.substr(0, end);
}

std::string ProbeVersion(const fs::path& exe) {
    std::string v = VersionFromPlist(exe);
    if (v.empty()) v = VersionFromProcess(exe);
    return v;
}

bool SkipWhenCopying(const fs::path& rel) {
    static const std::set<std::string> skipDirs = { "Library", ".git", ".vs", ".vscode", ".idea", "bin", "obj" };
    static const std::set<std::string> skipFiles = { "Sage.user.props", "global.json", "imgui.ini", "template.json", ".DS_Store" };
    for (const fs::path& part : rel) {
        const std::string s = PathToUtf8(part);
        if (skipDirs.count(s)) return true;
    }
    return skipFiles.count(PathToUtf8(rel.filename())) > 0;
}

bool CopyProjectTree(const fs::path& from, const fs::path& to, std::string* error) {
    std::error_code ec;
    fs::create_directories(to, ec);
    for (auto it = fs::recursive_directory_iterator(from, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const fs::path rel = fs::relative(it->path(), from, ec);
        if (ec || SkipWhenCopying(rel)) {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        const fs::path target = to / rel;
        std::error_code cec;
        if (it->is_directory(cec)) fs::create_directories(target, cec);
        else if (it->is_regular_file(cec)) {
            fs::create_directories(target.parent_path(), cec);
            fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing, cec);
        }
        if (cec) { if (error) *error = "Could not copy " + PathToUtf8(rel) + ": " + cec.message(); return false; }
    }
    return true;
}

std::string PercentEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string r;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':') r += char(c);
        else { r += '%'; r += hex[c >> 4]; r += hex[c & 15]; }
    }
    return r;
}

} // namespace

// ---- PathPick -----------------------------------------------------------------------------------------------------
void PathPick::Callback(void* user, const char* const* list, int) {
    auto* self = static_cast<PathPick*>(user);
    if (list && list[0]) {
        std::lock_guard<std::mutex> lock(self->m_mutex);
        self->m_path = list[0];
        self->m_ready = true;
    }
    self->m_open = false;
}
void PathPick::ShowFolder(SDL_Window* window, const std::string& start) {
    if (m_open.exchange(true)) return;
    SDL_ShowOpenFolderDialog(&PathPick::Callback, this, window, start.empty() ? nullptr : start.c_str(), false);
}
void PathPick::ShowFile(SDL_Window* window, const std::string& start) {
    if (m_open.exchange(true)) return;
    SDL_ShowOpenFileDialog(&PathPick::Callback, this, window, nullptr, 0, start.empty() ? nullptr : start.c_str(), false);
}
bool PathPick::Take(std::string& out) {
    if (!m_ready.exchange(false)) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    out = m_path;
    return true;
}

// ---- helpers ------------------------------------------------------------------------------------------------------
std::string HostPlatformName() {
#if defined(__APPLE__)
    return "macOS";
#elif defined(_WIN32)
    return "Windows";
#else
    return "Linux";
#endif
}

std::string HostArchLabel() {
#if defined(__APPLE__) && (defined(__aarch64__) || defined(__arm64__))
    return "Silicon";
#elif defined(__APPLE__)
    return "Intel";
#elif defined(__aarch64__) || defined(_M_ARM64)
    return "ARM64";
#else
    return "x64";
#endif
}

std::string AgeString(std::time_t when) {
    if (when <= 0) return "unknown";
    const long long d = std::max<long long>(0, std::time(nullptr) - when);
    auto plural = [](long long n, const char* unit) { return std::to_string(n) + " " + unit + (n == 1 ? "" : "s") + " ago"; };
    if (d < 60)              return "now";
    if (d < 3600)            return plural(d / 60, "minute");
    if (d < 86400)           return plural(d / 3600, "hour");
    if (d < 86400LL * 30)    return plural(d / 86400, "day");
    if (d < 86400LL * 365)   return plural(d / (86400LL * 30), "month");
    return plural(d / (86400LL * 365), "year");
}

std::string ShortPath(const std::string& path) {
#if defined(_WIN32)
    return path;
#else
    if (const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME)) {
        std::string h = home;
        while (h.size() > 1 && h.back() == '/') h.pop_back();
        if (path.size() > h.size() && path.compare(0, h.size(), h) == 0 && path[h.size()] == '/') return "~" + path.substr(h.size());
    }
    return path;
#endif
}

std::string LatestVersion() { return SAGE_HUB_VERSION; }

void ShowInFileManager(const std::string& path) {
    std::string p = path;
#if defined(_WIN32)
    std::replace(p.begin(), p.end(), '\\', '/');
    p = "/" + p;
#endif
    SDL_OpenURL(("file://" + PercentEncode(p)).c_str());
}

// ---- persistence --------------------------------------------------------------------------------------------------
fs::path Store::StoreFile() {
    return Sage::ProjectRegistry::DefaultFile().parent_path() / "hub.json";
}

fs::path Store::TemplatesDir() const {
    return Sage::ProjectRegistry::DefaultFile().parent_path() / "Templates";
}

Store::Meta* Store::MetaFor(const std::string& path, bool create) {
    for (auto& [p, m] : m_meta) if (p == path) return &m;
    if (!create) return nullptr;
    m_meta.push_back({ path, Meta{} });
    return &m_meta.back().second;
}

void Store::Load() {
    settings = Settings{};
    installs.clear();
    m_meta.clear();

    std::ifstream in(StoreFile(), std::ios::binary);
    if (in) {
        json doc = json::parse(in, nullptr, false);
        if (!doc.is_discarded() && doc.is_object()) {
            if (doc.contains("settings") && doc["settings"].is_object()) {
                const json& s = doc["settings"];
                settings.projectsFolder   = s.value("projectsFolder", std::string());
                settings.defaultEditor    = s.value("defaultEditor", std::string());
                settings.quitOnLaunch     = s.value("quitOnLaunch", false);
                settings.setupDone        = s.value("setupDone", false);
                settings.sidebarCollapsed = s.value("sidebarCollapsed", false);
            }
            if (doc.contains("installs") && doc["installs"].is_array())
                for (const json& i : doc["installs"])
                    if (i.is_object() && i.contains("path") && i["path"].is_string())
                        installs.push_back({ i["path"].get<std::string>(), i.value("version", std::string()), true });
            if (doc.contains("projects") && doc["projects"].is_array())
                for (const json& p : doc["projects"])
                    if (p.is_object() && p.contains("path") && p["path"].is_string()) {
                        Meta m;
                        m.favorite   = p.value("favorite", false);
                        m.editor     = p.value("editor", std::string());
                        m.lastOpened = static_cast<std::time_t>(p.value("lastOpened", 0LL));
                        m.displayName = p.value("displayName", std::string());
                        m.commandLine = p.value("commandLine", std::string());
                        m.platform    = p.value("platform", std::string());
                        if (p.contains("tags") && p["tags"].is_array())
                            for (const json& t : p["tags"]) if (t.is_string()) m.tags.push_back(t.get<std::string>());
                        m_meta.push_back({ p["path"].get<std::string>(), m });
                    }
        }
    }

    // forget editors that were deleted since last time
    std::error_code ec;
    installs.erase(std::remove_if(installs.begin(), installs.end(),
        [&](const EditorInstall& e) { return !fs::exists(PathFromUtf8(e.path), ec); }), installs.end());
}

void Store::Save() const {
    json doc = json::object();
    doc["format"] = "sage.hub";
    doc["version"] = 1;
    doc["settings"] = {
        { "projectsFolder", settings.projectsFolder }, { "defaultEditor", settings.defaultEditor },
        { "quitOnLaunch", settings.quitOnLaunch }, { "setupDone", settings.setupDone },
        { "sidebarCollapsed", settings.sidebarCollapsed } };
    json inst = json::array();
    for (const EditorInstall& e : installs) inst.push_back({ { "path", e.path }, { "version", e.version } });
    doc["installs"] = std::move(inst);
    json proj = json::array();
    for (const auto& [path, m] : m_meta)
        proj.push_back({ { "path", path }, { "favorite", m.favorite }, { "editor", m.editor }, { "lastOpened", static_cast<long long>(m.lastOpened) },
                         { "displayName", m.displayName }, { "commandLine", m.commandLine }, { "platform", m.platform }, { "tags", m.tags } });
    doc["projects"] = std::move(proj);

    std::error_code ec;
    fs::create_directories(StoreFile().parent_path(), ec);
    std::ofstream out(StoreFile(), std::ios::binary | std::ios::trunc);
    if (out) out << doc.dump(2) << "\n";
}

std::string Store::ProjectsFolder() const {
    if (!settings.projectsFolder.empty()) return settings.projectsFolder;
    return PathToUtf8(Sage::ProjectHost::DefaultProjectsFolder());
}

// ---- editors ------------------------------------------------------------------------------------------------------
const EditorInstall* Store::FindInstall(const std::string& path) const {
    for (const EditorInstall& e : installs) if (e.path == path) return &e;
    return nullptr;
}

const EditorInstall* Store::DefaultInstall() const {
    if (const EditorInstall* e = FindInstall(settings.defaultEditor)) return e;
    return installs.empty() ? nullptr : &installs.front();
}

const EditorInstall* Store::InstallFor(const ProjectRow& row) const {
    if (const EditorInstall* e = FindInstall(row.editor)) return e;
    return DefaultInstall();
}

bool Store::AddInstall(const std::string& picked, std::string* error) {
    const fs::path exe = ResolveEditorExe(PathFromUtf8(picked));
    if (exe.empty()) {
        if (error) *error = "That is not a SAGE Editor. Pick the MyEngine program, or SAGE.app.";
        return false;
    }
    const std::string key = CanonKey(exe);
    if (FindInstall(key)) { settings.defaultEditor = settings.defaultEditor.empty() ? key : settings.defaultEditor; return true; }

    EditorInstall e;
    e.path = key;
    e.version = ProbeVersion(exe);
    installs.push_back(e);
    if (settings.defaultEditor.empty()) settings.defaultEditor = key;
    Save();
    return true;
}

void Store::RemoveInstall(const std::string& path) {
    installs.erase(std::remove_if(installs.begin(), installs.end(), [&](const EditorInstall& e) { return e.path == path; }), installs.end());
    if (settings.defaultEditor == path) settings.defaultEditor.clear();
    for (auto& [p, m] : m_meta) if (m.editor == path) m.editor.clear();
    Save();
}

void Store::DetectInstalls() {
    std::vector<fs::path> candidates;     // development builds (next to the Hub, or the build the Hub was configured with)
    std::vector<fs::path> installed;      // real installs: the app in /Applications and so on
    const fs::path base = BasePath();
    std::error_code ec;

    auto addFolder = [&](const fs::path& dir) {
        if (dir.empty()) return;
        candidates.push_back(dir);
        candidates.push_back(dir / "build");
    };
    if (!base.empty()) {
        // next to the Hub (a packaged install) and the dev layout: <repo>/Hub/build next to <repo>/Editor/build
        fs::path dir = base;
        for (int i = 0; i < 5 && !dir.empty(); ++i, dir = dir.parent_path()) {
            addFolder(dir);
            addFolder(dir / "Editor");
            addFolder(dir / "SAGE");            // the download: "SAGE Hub", "SAGE" (the editor) and "Sample" side by side
            addFolder(dir / "SAGE Editor");     // older downloads called the editor folder "SAGE Editor"
            if (dir == dir.parent_path()) break;
        }
    }
    if (const std::string hint = SAGE_EDITOR_BUILD_HINT; !hint.empty()) {
        candidates.push_back(PathFromUtf8(hint));
        candidates.push_back(PathFromUtf8(hint).parent_path());
    }
#if defined(__APPLE__)
    installed.push_back("/Applications/SAGE Editor.app");
    installed.push_back("/Applications/SAGE.app");
    if (const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME)) installed.push_back(fs::path(PathFromUtf8(home)) / "Applications" / "SAGE.app");
#elif defined(_WIN32)
    installed.push_back("C:/Program Files/SAGE");
    if (const char* pf = SDL_getenv("LOCALAPPDATA")) installed.push_back(fs::path(pf) / "Programs" / "SAGE");
#else
    installed.push_back("/usr/local/bin");
    installed.push_back("/usr/bin");
    if (const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME)) installed.push_back(fs::path(PathFromUtf8(home)) / ".local" / "bin");
#endif

    // An installed editor is the one to use. The build folder it was copied from is only listed when nothing is installed,
    // otherwise the same editor shows up twice.
    bool anyInstalled = false;
    for (const fs::path& c : installed) if (!ResolveEditorExe(c).empty()) { anyInstalled = true; break; }
    bool pruned = false;
    if (anyInstalled) {
        // Development-build entries remembered from earlier runs would list the same editor a second time.
        std::vector<std::string> devKeys;
        for (const fs::path& c : candidates) {
            const fs::path exe = ResolveEditorExe(c);
            if (!exe.empty()) devKeys.push_back(CanonKey(exe));
        }
        const std::string keep = [&] {
            for (const fs::path& c : installed) { const fs::path exe = ResolveEditorExe(c); if (!exe.empty()) return CanonKey(exe); }
            return std::string();
        }();
        for (size_t i = installs.size(); i-- > 0;) {
            const std::string& k = installs[i].path;
            if (k != keep && std::find(devKeys.begin(), devKeys.end(), k) != devKeys.end()) {
                if (settings.defaultEditor == k) settings.defaultEditor.clear();
                for (auto& [pp, m] : m_meta) if (m.editor == k) m.editor.clear();
                installs.erase(installs.begin() + long(i));
                pruned = true;
            }
        }
        if (pruned && settings.defaultEditor.empty() && !installs.empty()) settings.defaultEditor = installs.front().path;
    }
    if (anyInstalled) candidates = installed;
    else candidates.insert(candidates.end(), installed.begin(), installed.end());

    bool changed = false;
    for (const fs::path& c : candidates) {
        const fs::path exe = ResolveEditorExe(c);
        if (exe.empty()) continue;
        const std::string key = CanonKey(exe);
        if (FindInstall(key)) continue;
        EditorInstall e;
        e.path = key;
        e.version = ProbeVersion(exe);
        installs.push_back(e);
        changed = true;
    }
    if (changed || pruned) {
        if (settings.defaultEditor.empty() && !installs.empty()) settings.defaultEditor = installs.front().path;
        Save();
    }
}

// ---- projects -----------------------------------------------------------------------------------------------------
void Store::RefreshProjects() {
    Sage::ProjectRegistry reg;
    reg.Load();
    projects.clear();
    std::error_code ec;
    for (const Sage::ProjectRegistry::Entry& entry : reg.Entries()) {
        ProjectRow row;
        row.name = entry.name;
        row.path = entry.path;
        const fs::path file = PathFromUtf8(entry.path) / Sage::kProjectFileName;
        row.exists = fs::exists(file, ec);
        if (row.exists) {
            Sage::EditorProject p;
            if (Sage::EditorProject::Load(PathFromUtf8(entry.path), p)) row.name = p.name;
            row.modified = ToTimeT(fs::last_write_time(file, ec));
        }
        if (const Meta* m = MetaFor(entry.path, false)) {
            row.favorite = m->favorite;
            row.editor   = m->editor;
            row.projectName = row.name;
            if (!m->displayName.empty()) row.name = m->displayName;
            row.commandLine = m->commandLine;
            row.platform    = m->platform;
            row.tags        = m->tags;
            row.modified = std::max(row.modified, m->lastOpened);
        }
        projects.push_back(std::move(row));
    }
}

bool Store::AddProject(const std::string& folder, std::string* error) {
    Sage::EditorProject p;
    std::string problem;
    if (!Sage::EditorProject::Load(PathFromUtf8(folder), p, &problem)) {
        if (error) *error = "That folder is not a SAGE project. A project folder has a project.sage file in it.";
        return false;
    }
    Sage::ProjectRegistry reg;
    reg.Load();
    reg.Touch(p);
    reg.Save();
    RefreshProjects();
    return true;
}

void Store::RemoveProject(const std::string& path) {
    Sage::ProjectRegistry reg;
    reg.Load();
    reg.Remove(path);
    reg.Save();
    m_meta.erase(std::remove_if(m_meta.begin(), m_meta.end(), [&](const auto& pm) { return pm.first == path; }), m_meta.end());
    Save();
    RefreshProjects();
}

void Store::SetDisplayName(const std::string& path, const std::string& name) {
    MetaFor(path, true)->displayName = name;
    Save();
    RefreshProjects();
}

void Store::SetCommandLine(const std::string& path, const std::string& args) {
    MetaFor(path, true)->commandLine = args;
    Save();
    RefreshProjects();
}

void Store::SetTags(const std::string& path, const std::vector<std::string>& tags) {
    MetaFor(path, true)->tags = tags;
    Save();
    RefreshProjects();
}

void Store::SetPlatform(const std::string& path, const std::string& platform) {
    MetaFor(path, true)->platform = platform;
    Save();
    RefreshProjects();
}

const ProjectRow* Store::FindProject(const std::string& path) const {
    for (const ProjectRow& r : projects) if (r.path == path) return &r;
    return nullptr;
}

std::vector<std::string> Store::AllTags() const {
    std::vector<std::string> all;
    for (const ProjectRow& r : projects)
        for (const std::string& t : r.tags)
            if (std::find(all.begin(), all.end(), t) == all.end()) all.push_back(t);
    std::sort(all.begin(), all.end());
    return all;
}

std::vector<std::string> Store::SplitCommandLine(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    char quote = 0;
    bool started = false;
    for (char c : line) {
        if (quote) {
            if (c == quote) quote = 0; else cur += c;
        } else if (c == '"' || c == '\'') {
            quote = c; started = true;
        } else if (c == ' ' || c == '\t') {
            if (started || !cur.empty()) { out.push_back(cur); cur.clear(); started = false; }
        } else {
            cur += c;
        }
    }
    if (started || !cur.empty()) out.push_back(cur);
    return out;
}

void Store::SetFavorite(const std::string& path, bool favorite) {
    MetaFor(path, true)->favorite = favorite;
    Save();
    RefreshProjects();
}

void Store::SetProjectEditor(const std::string& path, const std::string& editorPath) {
    MetaFor(path, true)->editor = editorPath;
    Save();
    RefreshProjects();
}

// ---- templates ----------------------------------------------------------------------------------------------------
std::vector<Template> Store::Templates() const {
    std::vector<Template> list;
    list.push_back({ Template::Kind::Empty, "Empty Project",
        "A blank SAGE project: an empty scene, a Scripts folder with a first C# script, a data asset example and input actions.", "" });

    std::error_code ec;
    std::vector<fs::path> roots = { PathFromUtf8(SAGE_SAMPLES_DIR) };
    if (const fs::path base = BasePath(); !base.empty()) {
        roots.push_back(base / "Samples"); roots.push_back(base.parent_path() / "Samples");
        // the download keeps its sample game in a folder called "Sample" next to the Hub (or next to SAGE Hub.app)
        fs::path dir = base;
        for (int i = 0; i < 5 && !dir.empty(); ++i, dir = dir.parent_path()) {
            roots.push_back(dir / "Sample");
            roots.push_back(dir / "Samples");
            if (dir == dir.parent_path()) break;
        }
    }
    std::set<std::string> seen;
    for (const fs::path& root : roots) {
        if (root.empty() || !fs::is_directory(root, ec)) continue;
        std::vector<fs::path> dirs;
        for (const auto& e : fs::directory_iterator(root, ec)) if (e.is_directory(ec)) dirs.push_back(e.path());
        std::sort(dirs.begin(), dirs.end());
        for (const fs::path& d : dirs) {
            Sage::EditorProject p;
            if (!Sage::EditorProject::Load(d, p)) continue;
            if (!seen.insert(p.name).second) continue;
            list.push_back({ Template::Kind::Sample, p.name, "The " + p.name + " sample project, with its scripts and assets.", PathToUtf8(d) });
        }
    }

    const fs::path custom = TemplatesDir();
    if (fs::is_directory(custom, ec)) {
        std::vector<fs::path> dirs;
        for (const auto& e : fs::directory_iterator(custom, ec)) if (e.is_directory(ec)) dirs.push_back(e.path());
        std::sort(dirs.begin(), dirs.end());
        for (const fs::path& d : dirs) {
            Template t;
            t.kind = Template::Kind::Custom;
            t.name = PathToUtf8(d.filename());
            t.folder = PathToUtf8(d);
            t.description = "Your template, made from a project.";
            std::ifstream in(d / "template.json", std::ios::binary);
            if (in) {
                json doc = json::parse(in, nullptr, false);
                if (!doc.is_discarded() && doc.is_object()) {
                    t.name = doc.value("name", t.name);
                    const std::string desc = doc.value("description", std::string());
                    if (!desc.empty()) t.description = desc;
                }
            }
            list.push_back(std::move(t));
        }
    }
    return list;
}

bool Store::CreateTemplate(const std::string& projectFolder, const std::string& name, const std::string& description, std::string* error) {
    Sage::EditorProject p;
    if (!Sage::EditorProject::Load(PathFromUtf8(projectFolder), p, nullptr)) { if (error) *error = "That project could not be read."; return false; }
    std::string clean;
    for (char c : Trim(name)) if (std::string("/\\:*?\"<>|").find(c) == std::string::npos) clean += c;
    if (clean.empty()) { if (error) *error = "Give the template a name."; return false; }

    const fs::path dest = TemplatesDir() / PathFromUtf8(clean);
    std::error_code ec;
    if (fs::exists(dest, ec)) { if (error) *error = "A template called \"" + clean + "\" already exists."; return false; }
    if (!CopyProjectTree(p.root, dest, error)) { fs::remove_all(dest, ec); return false; }

    json doc = json::object();
    doc["name"] = clean;
    doc["description"] = description;
    std::ofstream(dest / "template.json", std::ios::binary | std::ios::trunc) << doc.dump(2) << "\n";
    return true;
}

bool Store::RemoveTemplate(const std::string& name) {
    std::error_code ec;
    const fs::path dir = TemplatesDir() / PathFromUtf8(name);
    return fs::is_directory(dir, ec) && fs::remove_all(dir, ec) > 0;
}

// ---- making and opening -------------------------------------------------------------------------------------------
bool Store::ValidateProjectName(const std::string& rawName, const std::string& parent, std::string* error) {
    auto fail = [&](const char* m) { if (error) *error = m; return false; };
    const std::string name = Trim(rawName);
    if (name.empty()) return fail("Give the project a name.");
    if (name.find_first_of("/\\:*?\"<>|") != std::string::npos) return fail("A name cannot contain / \\ : * ? \" < > |");
    if (name.back() == '.') return fail("A name cannot end with a dot.");
    if (Trim(parent).empty()) return fail("Choose where the project goes.");
    std::error_code ec;
    const fs::path dest = PathFromUtf8(parent) / PathFromUtf8(name);
    if (fs::exists(dest / Sage::kProjectFileName, ec)) return fail("A project with this name already exists there.");
    if (fs::exists(dest, ec) && !fs::is_empty(dest, ec)) return fail("That folder already exists and is not empty.");
    return true;
}

bool Store::CreateProject(const Template& tmpl, const std::string& parent, const std::string& rawName, std::string* createdRoot, std::string* error) {
    const std::string name = Trim(rawName);
    if (!ValidateProjectName(name, parent, error)) return false;

    Sage::EditorProject made;
    if (tmpl.kind == Template::Kind::Empty) {
        if (!Sage::ProjectHost::CreateProject(PathFromUtf8(parent), name, made, error)) return false;
    } else {
        const fs::path dest = fs::absolute(PathFromUtf8(parent) / PathFromUtf8(name)).lexically_normal();
        if (!CopyProjectTree(PathFromUtf8(tmpl.folder), dest, error)) return false;
        std::string problem;
        if (!Sage::EditorProject::Load(dest, made, &problem)) { if (error) *error = "The template has no project.sage."; return false; }
        made.name = name;
        if (!made.Save(error)) return false;
    }

    Sage::ProjectRegistry reg;
    reg.Load();
    reg.Touch(made);
    reg.Save();
    if (createdRoot) *createdRoot = PathToUtf8(made.root);
    RefreshProjects();
    return true;
}

bool Store::Launch(const std::string& projectFolder, std::string* error) {
    Sage::EditorProject project;
    std::string problem;
    if (!Sage::EditorProject::Load(PathFromUtf8(projectFolder), project, &problem)) {
        if (error) *error = "This project cannot be opened: " + problem;
        return false;
    }

    ProjectRow row;
    row.path = projectFolder;
    if (const Meta* m = MetaFor(projectFolder, false)) row.editor = m->editor;
    const EditorInstall* editor = InstallFor(row);
    if (!editor) { if (error) *error = "No SAGE Editor is installed. Add one in Installs first."; return false; }

    std::error_code ec;
    if (!fs::exists(PathFromUtf8(editor->path), ec)) { if (error) *error = "The SAGE Editor was moved or deleted: " + editor->path; return false; }

    // The same command line the editor's own "open another project" uses, so it starts straight on this project.
    const std::string root = PathToUtf8(project.root);
    std::vector<std::string> extra;
    if (const Meta* m = MetaFor(projectFolder, false)) extra = SplitCommandLine(m->commandLine);   // the user's own arguments go last
    std::vector<const char*> args = { editor->path.c_str(), "--project", root.c_str() };
    for (const std::string& a : extra) args.push_back(a.c_str());
    args.push_back(nullptr);
    SDL_Process* process = SDL_CreateProcess(args.data(), false);
    if (!process) { if (error) *error = std::string("The editor could not be started: ") + SDL_GetError(); return false; }
    SDL_DestroyProcess(process);

    Sage::ProjectRegistry reg;
    reg.Load();
    reg.Touch(project);
    reg.Save();
    MetaFor(projectFolder, true)->lastOpened = std::time(nullptr);
    Save();
    RefreshProjects();
    return true;
}

} // namespace Hub
