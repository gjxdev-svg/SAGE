#pragma once

// Put this file in Editor/Scene/VisualScript/ScriptFiles.h  (ScriptFiles.cpp next to it)
//
// A script is ONE class in TWO files:
//   <Scripts>/<Name>.cs                  the code half, written by hand ("public sealed partial class Name : Script")
//   <Scripts>/Blueprints/<Name>.g.cs     the blueprint half, generated; it defines Blueprint_Start, Blueprint_Update ...
//   <Scripts>/Blueprints/<Name>.blueprint  the graph the generated half comes from
// Whichever panel creates a script (Script Editor or Visual Scripting) uses these helpers, so both halves always exist.
// No ImGui here: the unit tests use it.

#include <filesystem>
#include <string>
#include <vector>

namespace Sage {

    struct ScriptFiles {
        struct Result {
            bool                     ok = false;
            std::string              error;
            std::vector<std::string> created;   // project-relative names of the files that were written
        };

        // The new-script template (the user can edit it in preferences later; $SCRIPTNAME$ is replaced).
        static const char* DefaultScriptTemplate();
        static std::string  ApplyTemplate(const std::string& templateText, const std::string& className);

        static std::filesystem::path HandPath(const std::filesystem::path& scriptsDir, const std::string& name);
        static std::filesystem::path BlueprintPath(const std::filesystem::path& scriptsDir, const std::string& name);
        // <Scripts>/Layout/<Name>.layout.json: where the nodes sit on the canvas (kept out of the .cs).
        static std::filesystem::path LayoutPath(const std::filesystem::path& scriptsDir, const std::string& name);
        static std::filesystem::path GeneratedPath(const std::filesystem::path& scriptsDir, const std::string& name);

        // Why a name cannot be used for a new script ("" = fine).
        static std::string  CheckNewName(const std::filesystem::path& scriptsDir, const std::string& name);

        // A new script: just <n>.cs. Nothing is overwritten.
        static Result Create(const std::filesystem::path& scriptsDir, const std::string& name, bool jumpExample = false,
            const std::string& templateText = "");

        // Old three-file script -> one .cs. The blueprint's code runs first in each event, as it did when the two halves
        // were combined. ok = false and no error: nothing to migrate.
        static Result MigrateLegacy(const std::filesystem::path& scriptsDir, const std::string& name);

        // A blueprint that has no code half yet (made by an older editor): writes <Name>.cs. true when it was written.
        static bool   EnsureCodeHalf(const std::filesystem::path& scriptsDir, const std::string& name, const std::string& templateText = "");
    };

} // namespace Sage