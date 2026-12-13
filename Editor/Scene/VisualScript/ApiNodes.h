#pragma once

// Put this file in Editor/Scene/VisualScript/ApiNodes.h  (ApiNodes.cpp next to it)
//
// Turns the engine's C# API into nodes. Every public method of Api / Entity (Scripts/SageScriptCore/Api/*.cs) that
// carries [Blueprint("Category")] becomes a node: its parameters are the inputs (with their C# defaults), a return value
// is the output, the /// <summary> is the help text. Add a function to the API, mark it [Blueprint], and it shows up in
// the palette next time the editor reads the folder: there is no second list to keep up to date.
//
//   Entity methods (other.Destroy(), player.Teleport(x, y)) get a "target" input; when it is left alone the call is written
//   the short way (Teleport(x, y)) if Api has the same function.
//   "params" parameters (Print("a", 1, true)) become inputs you can add to.

#include "Scene/VisualScript/ScriptGraph.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Sage {

    struct ApiNodes {
        // `sources`: the text of the API .cs files.
        static std::vector<NodeDesc> Scan(const std::vector<std::string>& sources);
        // Reads every .cs file under `folder`, scans it and installs the result with SetApiNodes. Returns how many nodes.
        static size_t LoadFolder(const std::filesystem::path& folder);
    };

} // namespace Sage
