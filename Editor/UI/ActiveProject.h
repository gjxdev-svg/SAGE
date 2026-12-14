#pragma once

// Put this file in Editor/UI/ActiveProject.h
//
// The project the editor has open, and everything that creates, finds or switches projects. A game maker never
// touches C++ or CMake: they make a project folder (File > New Project), write C# in its Scripts/ folder, and the
// editor builds and runs it. One engine build opens any number of projects.

#include "UI/EditorProject.h"

#include <SDL3/SDL.h>
#include "Core/BasePath.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#ifndef SAGE_ASSET_DIR
#define SAGE_ASSET_DIR ""
#endif
#ifndef SAGE_SCRIPT_DIR
#define SAGE_SCRIPT_DIR ""
#endif
#ifndef SAGE_CONTROLS_TARGETS
#define SAGE_CONTROLS_TARGETS ""
#endif
#ifndef SAGE_SCRIPTCORE_SRC
#define SAGE_SCRIPTCORE_SRC ""
#endif
#ifndef SAGE_DOTNET_ROOT
#define SAGE_DOTNET_ROOT ""
#endif
#ifndef SAGE_SCRIPT_TARGET_FRAMEWORK
#define SAGE_SCRIPT_TARGET_FRAMEWORK "net10.0"
#endif

namespace Sage::ProjectHost {

namespace fs = std::filesystem;

inline EditorProject g_project;      // the open project (root is empty only if nothing could be created)
inline std::string   g_exePath;      // argv[0], used to relaunch the editor on another project

// ---- engine-side locations ----------------------------------------------------------------------------------------
inline fs::path EngineAssetsDir() {
    std::error_code ec;
    if (const std::string dev = SAGE_ASSET_DIR; !dev.empty() && fs::is_directory(dev, ec)) return dev;
    if (const char* base = Sage::BasePath()) return fs::path(base) / "Assets";
    return "Assets";
}
// SageScriptCore.dll lives here: <exeDir>/Scripts in a download or an app bundle, else the folder this build was configured with.
// (SAGE_SCRIPT_DIR is a path on the machine that compiled the editor, so it only exists on that machine.)
inline fs::path EngineScriptDir() {
    std::error_code ec;
    if (const char* base = Sage::BasePath()) {
        const fs::path shipped = fs::path(base) / "Scripts";
        if (fs::exists(shipped / "SageScriptCore.dll", ec)) return shipped;
    }
    return fs::path(SAGE_SCRIPT_DIR);
}
// The C# source of the engine API (Api/*.cs): the Scripting panel lists it and the Blueprint palette is built from it.
inline fs::path ScriptCoreSourceDir() {
    std::error_code ec;
    if (const char* base = Sage::BasePath()) {
        const fs::path shipped = fs::path(base) / "ScriptCoreSource";
        if (fs::is_directory(shipped, ec)) return shipped;
    }
    return fs::path(SAGE_SCRIPTCORE_SRC);
}
inline fs::path ScriptCoreDll()      { return EngineScriptDir() / "SageScriptCore.dll"; }
// Sage.Controls.targets turns controls.input into the Actions class. Looked for next to the script core, at the path the
// build recorded, and in every folder above the editor ("<folder>/Scripts/Sage.Controls.targets"), so it is found
// wherever the engine was built.
inline fs::path ControlsTargets() {
    std::error_code ec;
    std::vector<fs::path> candidates = { EngineScriptDir() / "Sage.Controls.targets", fs::path(SAGE_CONTROLS_TARGETS) };
    if (const char* base = Sage::BasePath()) {
        fs::path dir = fs::path(base);
        for (int i = 0; i < 8 && !dir.empty(); ++i, dir = dir.parent_path()) {
            candidates.push_back(dir / "Sage.Controls.targets");
            candidates.push_back(dir / "Scripts" / "Sage.Controls.targets");
            if (dir == dir.parent_path()) break;
        }
    }
    for (const fs::path& c : candidates)
        if (!c.empty() && fs::exists(c, ec)) return fs::weakly_canonical(c, ec);
    return {};
}
inline fs::path DotnetRoot() {
    std::error_code ec;
    const char* exe =
#if defined(_WIN32)
        "dotnet.exe";
#else
        "dotnet";
#endif
    if (const char* base = Sage::BasePath()) {
        const fs::path shipped = fs::path(base) / "dotnet";
        if (fs::exists(shipped / exe, ec)) return shipped;
    }
    return fs::path(SAGE_DOTNET_ROOT);   // dev fallback
}

inline fs::path DefaultProjectsFolder() {
    if (const char* docs = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS)) return fs::path(PathFromUtf8(docs)) / "SAGE Projects";
    if (char* pref = SDL_GetPrefPath("SOL", "SAGE")) { fs::path p = fs::path(PathFromUtf8(pref)) / "Projects"; SDL_free(pref); return p; }
    return fs::path(".") / "SAGE Projects";
}

// ---- creating a project -------------------------------------------------------------------------------------------
inline void WriteText(const fs::path& file, const std::string& text) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

// Makes <parent>/<name>/ with an empty scene's worth of folders and one sample C# script.
inline bool CreateProject(const fs::path& parent, const std::string& name, EditorProject& out, std::string* error = nullptr) {
    auto fail = [&](const std::string& m) { if (error) *error = m; return false; };

    std::string clean;
    for (char c : name) if (c != '/' && c != '\\' && c != ':' && c != '*' && c != '?' && c != '"' && c != '<' && c != '>' && c != '|') clean += c;
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.')) clean.pop_back();
    if (clean.empty()) return fail("Give the project a name");

    EditorProject project;
    project.name = clean;
    project.root = fs::absolute(parent / PathFromUtf8(clean)).lexically_normal();

    std::error_code ec;
    if (fs::exists(project.FilePath(), ec)) return fail("A project already exists in " + PathToUtf8(project.root));
    if (fs::exists(project.root, ec) && !fs::is_empty(project.root, ec)) return fail(PathToUtf8(project.root) + " already exists and is not empty");

    fs::create_directories(project.AssetsDir() / "Scenes", ec);
    fs::create_directories(project.ScriptsDir(), ec);
    if (ec) return fail("cannot create " + PathToUtf8(project.root) + ": " + ec.message());

    // The HUD font is the only asset the editor itself needs; copy it so Draw Text works from the first script.
    const fs::path font = EngineAssetsDir() / "Fonts" / "Roboto-Medium.ttf";
    if (fs::exists(font, ec)) {
        fs::create_directories(project.AssetsDir() / "Fonts", ec);
        fs::copy_file(font, project.AssetsDir() / "Fonts" / "Roboto-Medium.ttf", fs::copy_options::skip_existing, ec);
    }

    WriteText(project.ScriptsProject(),
        std::string("<Project Sdk=\"Microsoft.NET.Sdk\">\n"
        "\n"
        "  <!-- Where this machine keeps the engine (written by the editor; ignored by git). -->\n"
        "  <Import Project=\"Sage.user.props\" Condition=\"Exists('Sage.user.props')\" />\n"
        "\n"
        "  <PropertyGroup>\n"
        "    <TargetFramework>") + SAGE_SCRIPT_TARGET_FRAMEWORK + "</TargetFramework>\n"
        "    <LangVersion>latest</LangVersion>\n"
        "    <Nullable>enable</Nullable>\n"
        "    <ImplicitUsings>enable</ImplicitUsings>\n"
        "  </PropertyGroup>\n"
        "\n"
        "  <ItemGroup>\n"
        "    <Reference Include=\"SageScriptCore\">\n"
        "      <HintPath>$(SageScriptCoreDll)</HintPath>\n"
        "      <Private>false</Private>\n"
        "    </Reference>\n"
        "  </ItemGroup>\n"
        "\n"
        "  <!-- These let scripts call Print(), Move() ... and use Vector2 without writing any \"using\" lines. -->\n"
        "  <ItemGroup>\n"
        "    <Using Include=\"Sage\" />\n"
        "    <Using Include=\"Sage.UI\" />\n"
        "    <Using Include=\"Sage.Api\" Static=\"true\" />\n"
        "    <Using Include=\"System.Numerics\" />\n"
        "  </ItemGroup>\n"
        "\n"
        "  <Import Project=\"$(SageControlsTargets)\" Condition=\"'$(SageControlsTargets)' != '' And Exists('$(SageControlsTargets)')\" />\n"
        "\n"
        "</Project>\n");

    WriteText(project.ScriptsDir() / "controls.input",
        "# Input actions for this game. Edit them in the editor (Window > Input Actions) or right here.\n"
        "# In scripts: if (Actions.Jump.Pressed) ... ; float x = Actions.Move.Value;\n"
        "#\n"
        "#   Name = input, input                  Button: any one of the inputs\n"
        "#   Name (Axis) = -A, +D                 A value from -1 to 1\n"
        "#   Name (2D) = Up:W, Down:S, Left:A     A Vector2\n"
        "\n"
        "[Gameplay]\n"
        "\n"
        "# Move left and right.\n"
        "Move (Axis) = -A, +D, -Left, +Right, Pad:LeftStickX\n"
        "\n"
        "# Jump.\n"
        "Jump = Space, Pad:South\n");

    WriteText(project.ScriptsDir() / "Hello.cs",
        "/// <summary>Your first script. Add it to an object in the Inspector (Add Component > Script > Hello).</summary>\n"
        "public sealed class Hello : Script\n"
        "{\n"
        "    public float Speed { get; set; } = 2f;\n"
        "\n"
        "    void Start() => Print($\"Hello from SAGE, Speed = {Speed}\");\n"
        "\n"
        "    void Update() => ThisObject.Rotate(Speed * DeltaTime());\n"
        "}\n");

    WriteText(project.ScriptsDir() / "ExampleData.cs",
        "/// <summary>A data asset: data that lives in a file, not on an object.\n"
        "/// Make one in the Project panel: right-click > Create > Data Asset > ExampleData. Edit it in the Inspector,\n"
        "/// then use it from a script: public ExampleData? Data;   or   Assets.Load&lt;ExampleData&gt;(\"MyData\")</summary>\n"
        "public sealed class ExampleData : DataAsset\n"
        "{\n"
        "    public string Title = \"Example\";\n"
        "    public int Value = 1;\n"
        "}\n");

    if (!project.Save(error)) return false;
    out = std::move(project);
    return true;
}

// ---- opening ------------------------------------------------------------------------------------------------------
// Picks the project to open at startup: --project <folder>, else the most recent one, else a brand new "My Game".
inline bool ResolveStartupProject(int argc, char** argv, EditorProject& out, std::string* error = nullptr) {
    std::string wanted;
    for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--project") wanted = argv[i + 1];

    ProjectRegistry registry;
    registry.Load();

    std::string problem;
    if (!wanted.empty()) {
        if (EditorProject::Load(PathFromUtf8(wanted), out, &problem)) { registry.Touch(out); registry.Save(); return true; }
        if (error) *error = problem;   // fall through: the editor still opens, on another project
    }
    else if (const fs::path last = registry.MostRecentValid(); !last.empty()) {
        if (EditorProject::Load(last, out, &problem)) { registry.Touch(out); registry.Save(); return true; }
    }

    // First run (or nothing left): make a project so the editor always has somewhere to work.
    std::string created;
    for (const fs::path& parent : { DefaultProjectsFolder() }) {
        for (int n = 0; n < 100; ++n) {
            const std::string name = n == 0 ? "My Game" : "My Game " + std::to_string(n + 1);
            if (CreateProject(parent, name, out, &created)) { registry.Touch(out); registry.Save(); return true; }
        }
    }
    if (error) *error = created;
    return false;
}

// Starts a second copy of the editor on 'projectRoot'. The caller then quits this one.
inline bool Relaunch(const fs::path& projectRoot) {
    if (g_exePath.empty()) return false;
    const std::string exe = PathToUtf8(fs::absolute(PathFromUtf8(g_exePath)));
    const std::string project = PathToUtf8(projectRoot);
    const char* args[] = { exe.c_str(), "--project", project.c_str(), nullptr };
    SDL_Process* process = SDL_CreateProcess(args, false);
    if (!process) return false;
    SDL_DestroyProcess(process);
    return true;
}

// ---- the folder picker (async: SDL calls back from the dialog) ----------------------------------------------------
struct FolderPick {
    std::mutex  mutex;
    std::string path;               // UTF-8, filled when the user picked something
    std::atomic<bool> ready{ false };
    std::atomic<bool> open{ false };

    static void Callback(void* user, const char* const* list, int) {
        auto* self = static_cast<FolderPick*>(user);
        if (list && list[0]) {
            std::lock_guard<std::mutex> lock(self->mutex);
            self->path = list[0];
            self->ready = true;
        }
        self->open = false;
    }
    void Show(SDL_Window* window, const fs::path& start) {
        if (open.exchange(true)) return;
        const std::string s = PathToUtf8(start);
        SDL_ShowOpenFolderDialog(&FolderPick::Callback, this, window, s.c_str(), false);
    }
    bool Take(std::string& out) {
        if (!ready.exchange(false)) return false;
        std::lock_guard<std::mutex> lock(mutex);
        out = path;
        return true;
    }
};

} // namespace Sage::ProjectHost
