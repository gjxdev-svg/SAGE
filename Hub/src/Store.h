#pragma once

// Everything the Hub knows and does that is not drawing: which editors are installed, which projects exist, templates,
// creating a project and starting the editor on it.
//
// Projects themselves are read and written by the engine's own code (Editor/UI/EditorProject, ActiveProject), and the
// list of projects is the engine's ProjectRegistry (projects.json), so a project opened from inside the editor shows
// up here and the other way round. Hub-only things (favourites, which editor a project uses, installs, settings) live
// in hub.json next to it.

#include <atomic>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>
#include "Core/NativeDialog.h"

struct SDL_Window;

namespace Hub {

namespace fs = std::filesystem;

struct EditorInstall {
    std::string path;       // the editor executable
    std::string version;    // "0.0.1", empty if it could not be read
    bool        prerelease = true;
};

struct ProjectRow {
    std::string name;
    std::string path;       // project folder, UTF-8
    bool        exists = false;
    bool        favorite = false;
    std::string editor;     // chosen editor executable, empty = the default one
    std::time_t modified = 0;
    std::string projectName;   // the name inside project.sage (name is the display name when one was set)
    std::string commandLine;   // extra arguments handed to the editor when this project opens
    std::vector<std::string> tags;
    std::string platform;      // target platform chosen for this project, empty = the one the Hub runs on
};

struct Template {
    enum class Kind { Empty, Sample, Custom };
    Kind        kind = Kind::Empty;
    std::string name;
    std::string description;
    std::string folder;     // what gets copied (empty for the built-in empty project)
};

struct Settings {
    std::string projectsFolder;       // where "New project" starts; empty = the engine's default
    std::string defaultEditor;        // path of the install used when a project has no choice of its own
    bool        quitOnLaunch = false; // close the Hub once the editor has been started
    bool        setupDone = false;    // "Get set up" was finished or skipped
    bool        sidebarCollapsed = false;
};

// A native file / folder dialog. SDL calls back from another thread, so results are handed over through Take().
class PathPick {
public:
    void ShowFolder(SDL_Window* window, const std::string& start) { m_picker.ShowFolder(window, start); }
    void ShowFile(SDL_Window* window, const std::string& start)   { m_picker.ShowFile(window, start); }
    bool Take(std::string& out) { return m_picker.Take(out); }
    bool Busy() const { return false; }   // a new request always goes through (Core/NativeDialog.h)
private:
    Sage::NativeDialog::Picker m_picker;
};

class Store {
public:
    Settings                  settings;
    std::vector<EditorInstall> installs;
    std::vector<ProjectRow>   projects;

    void Load();
    void Save() const;

    // ---- editors ----
    void  DetectInstalls();                                   // looks next to the Hub and in the usual places
    bool  AddInstall(const std::string& picked, std::string* error);   // a file, a folder or a .app the user picked
    void  RemoveInstall(const std::string& path);
    const EditorInstall* FindInstall(const std::string& path) const;
    const EditorInstall* DefaultInstall() const;
    const EditorInstall* InstallFor(const ProjectRow& row) const;      // the project's own choice, else the default

    // ---- projects ----
    void RefreshProjects();
    bool AddProject(const std::string& folder, std::string* error);    // "Add project from disk"
    void RemoveProject(const std::string& path);                       // only from the list, never from disk
    void SetFavorite(const std::string& path, bool favorite);
    void SetProjectEditor(const std::string& path, const std::string& editorPath);
    void SetDisplayName(const std::string& path, const std::string& name);      // empty = use the project's own name
    void SetCommandLine(const std::string& path, const std::string& args);
    void SetTags(const std::string& path, const std::vector<std::string>& tags);
    void SetPlatform(const std::string& path, const std::string& platform);
    const ProjectRow* FindProject(const std::string& path) const;
    std::vector<std::string> AllTags() const;                                   // every tag in use, sorted
    static std::vector<std::string> SplitCommandLine(const std::string& line);  // quotes keep words together

    // ---- templates ----
    std::vector<Template> Templates() const;
    bool CreateTemplate(const std::string& projectFolder, const std::string& name, const std::string& description, std::string* error);
    bool RemoveTemplate(const std::string& name);

    // ---- making and opening ----
    static bool ValidateProjectName(const std::string& name, const std::string& parent, std::string* error);
    bool CreateProject(const Template& tmpl, const std::string& parent, const std::string& name, std::string* createdRoot, std::string* error);
    bool Launch(const std::string& projectFolder, std::string* error);

    std::string ProjectsFolder() const;     // settings, else the engine default
    static fs::path StoreFile();

private:
    struct Meta { bool favorite = false; std::string editor; std::time_t lastOpened = 0;
                  std::string displayName, commandLine, platform; std::vector<std::string> tags; };
    std::vector<std::pair<std::string, Meta>> m_meta;   // by project path
    Meta* MetaFor(const std::string& path, bool create);
    fs::path TemplatesDir() const;
};

// ---- small helpers the UI shares ----
std::string HostPlatformName();                 // "macOS", "Windows", "Linux"
std::string HostArchLabel();                    // "Silicon", "Intel", "x64", "ARM64"
std::string AgeString(std::time_t when);        // "now", "5 minutes ago", "3 days ago"
std::string ShortPath(const std::string& path); // replaces the home folder with ~
std::string LatestVersion();                    // the pre-release this Hub was built next to
void        ShowInFileManager(const std::string& path);

} // namespace Hub
