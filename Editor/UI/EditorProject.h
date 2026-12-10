#pragma once

// Put this file in Editor/UI/EditorProject.h
//
// A game project is a folder that lives OUTSIDE the engine folder:
//
//     MyGame/
//       project.sage             name + start scene (JSON)
//       Assets/                  scenes, textures, levels, fonts ... (the AssetManager root while the project is open)
//       Scripts/GameScripts.csproj + *.cs     the game's C# scripts (references the engine's SageScriptCore.dll)
//       Library/Scripts/         compiled scripts (written by the editor, not committed)
//
// The engine only knows the project through this struct, so one engine build can open any number of games.

#include "UI/PlayerSettings.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Sage {

constexpr const char* kProjectFormat   = "sage.project";
constexpr const char* kProjectFileName = "project.sage";

// UTF-8 <-> std::filesystem::path (needed on Windows, where char* is not UTF-8 by default).
inline std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}
inline std::filesystem::path PathFromUtf8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

struct EditorProject {
    std::string           name = "Untitled";
    std::string           startScene = "Scenes/Main.scene";   // relative to Assets/
    std::string           previewMap;                         // optional text map (relative to Assets/) shown in the Scene view while editing
    PlayerSettings        player;                             // how the game runs and is presented (Window > Player Settings)
    std::filesystem::path root;                               // folder that contains project.sage

    std::filesystem::path FilePath() const         { return root / kProjectFileName; }
    std::filesystem::path AssetsDir() const        { return root / "Assets"; }
    std::filesystem::path ScriptsDir() const       { return root / "Scripts"; }
    std::filesystem::path ScriptsProject() const   { return ScriptsDir() / "GameScripts.csproj"; }
    std::filesystem::path ScriptsOutputDir() const { return root / "Library" / "Scripts"; }
    std::filesystem::path GameAssembly() const     { return ScriptsOutputDir() / "GameScripts.dll"; }
    std::filesystem::path StartScenePath() const   { return AssetsDir() / startScene; }

    bool HasScripts() const;

    // 'folderOrFile' is the project folder or the project.sage inside it.
    static bool Load(const std::filesystem::path& folderOrFile, EditorProject& out, std::string* error = nullptr);
    bool Save(std::string* error = nullptr) const;

    // Files that only make sense on THIS machine, regenerated every time the project is opened:
    //   Scripts/Sage.user.props   tells GameScripts.csproj where this engine's SageScriptCore.dll and Sage.Controls.targets are
    //   global.json               points the .NET SDK lookup at the engine's bundled SDK (so Visual Studio finds it)
    //   .gitignore                only if the project has none yet
    void WriteMachineFiles(const std::filesystem::path& scriptCoreDll, const std::filesystem::path& dotnetRoot,
                           const std::filesystem::path& controlsTargets = {}) const;
};

// Projects the editor has opened before (the seed of the hub's project registry). Stored as JSON in the user's
// preferences folder, newest first.
class ProjectRegistry {
public:
    struct Entry {
        std::string name;
        std::string path;   // UTF-8
    };

    explicit ProjectRegistry(std::filesystem::path file = DefaultFile());

    void Load();
    void Save() const;
    void Touch(const EditorProject& project);                 // adds or moves to the front
    void Remove(const std::string& path);                     // drops the entry (the project folder is left alone)
    const std::vector<Entry>& Entries() const { return m_entries; }
    std::filesystem::path MostRecentValid() const;            // empty if none of them still exists

    static std::filesystem::path DefaultFile();

private:
    std::filesystem::path m_file;
    std::vector<Entry>    m_entries;
};

} // namespace Sage