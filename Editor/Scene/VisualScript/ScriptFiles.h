#pragma once

// Put this file in Editor/Scene/VisualScript/ScriptFiles.h  (ScriptFiles.cpp next to it; replaces the old one)
//
// The files of a script. ONE script = ONE file:
//   <Scripts>/<Name>.cs                  the code (the graph is a view of it)
//   <Scripts>/Layout/<Name>.layout.json  where the nodes sit on the canvas (not code)
// New, rename, duplicate and delete live here so the Scripting panel and the unit tests use the same rules.
// No ImGui here.

#include <filesystem>
#include <string>
#include <vector>

namespace Sage {

    struct ScriptFiles {
        struct Result {
            bool                     ok = false;
            std::string              error;
            std::vector<std::string> changed;   // names of the files that were written, renamed or removed
        };

        // What a new script starts as ($SCRIPTNAME$ is replaced). `kind`: 0 empty (Start + Update), 1 with a small example
        // that uses a variable, a function with input and output, and an If.
        static std::string NewScriptText(const std::string& className, int kind = 0);

        static std::filesystem::path CodePath(const std::filesystem::path& scriptsDir, const std::string& name);
        static std::filesystem::path LayoutPath(const std::filesystem::path& scriptsDir, const std::string& name);

        // Why a name cannot be used for a new script ("" = fine).
        static std::string CheckNewName(const std::filesystem::path& scriptsDir, const std::string& name);

        static Result Create(const std::filesystem::path& scriptsDir, const std::string& name, int kind = 0);
        static Result Rename(const std::filesystem::path& scriptsDir, const std::string& from, const std::string& to);
        static Result Duplicate(const std::filesystem::path& scriptsDir, const std::string& from, const std::string& to);
        static Result Delete(const std::filesystem::path& scriptsDir, const std::string& name);
    };

} // namespace Sage
