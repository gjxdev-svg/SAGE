#pragma once

// Put this file in Editor/Scene/VisualScript/ScriptSource.h  (ScriptSource.cpp next to it; replaces the old one)
//
// ONE script = ONE file: <Name>.cs. The node graph is a view of that file, not a second script.
//
//   Read():   .cs text -> graph. Every method of the class becomes a hat (Start / Update / ... or your own function with
//             its parameters and return type), every statement a node, every expression a tree of value nodes. Fields
//             become the graph's variables. What the nodes cannot say (a try block, a lambda, a local function) becomes
//             a "Code" / "Expression" node that holds your exact text.
//   Write():  graph + the current .cs text -> new .cs text. Only members that changed are rewritten, and inside a
//             changed method every statement that did not change keeps its exact text, comments and blank lines.
//             Usings, the class header, properties, constructors, nested types and everything else stay byte for byte.
//
// Where nodes sit on the canvas is not code, so it is kept in a small file next to the scripts (Layout/<Name>.layout.json).
// It is only used while the method it belongs to is still exactly as it was when the layout was written; a method you
// changed in the code editor is arranged again, the others keep their places.
//
// No ImGui here: SageCore and the unit tests use it.

#include "Scene/VisualScript/ScriptGraph.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

    struct ScriptSource {
        struct ReadResult {
            ScriptGraph              graph;
            bool                     foundClass = false;     // false: no class of that name in the text
            std::vector<std::string> warnings;
            std::unordered_map<int, std::vector<int>> nodeLines;   // node id -> 0-based line numbers in the text it was read from
        };

        struct WriteResult {
            bool                     ok = false;
            std::string              error;                  // when !ok: nothing should be saved
            std::string              text;                   // the whole new .cs
            std::string              layout;                 // JSON text for Layout/<Name>.layout.json
            std::unordered_map<int, std::vector<int>> nodeLines;   // node id -> 0-based line numbers in `text`
            std::vector<Diagnostic>  diagnostics;
            bool HasErrors() const;
        };

        // `className`: the class to look for (the file name); "" = the first class that has a base type.
        static ReadResult  Read(const std::string& csText, const std::string& className, const std::string& layoutJson = "");
        static WriteResult Write(const std::string& csText, const ScriptGraph& graph);

        // The layout of `graph` for the code in `csText` (what Write() returns in `layout`).
        static std::string MakeLayout(const ScriptGraph& graph, const std::string& csText);

        // Does the text declare a class that derives from Script?
        static bool        DerivesFromScript(const std::string& csText);
        // The first class declared in the text that derives from Script ("" = none).
        static std::string FirstScriptClass(const std::string& csText);
    };

} // namespace Sage
