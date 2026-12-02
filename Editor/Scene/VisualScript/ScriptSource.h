#pragma once

// Put this file in Editor/Scene/VisualScript/ScriptSource.h  (ScriptSource.cpp next to it)
//
// ONE script = ONE file: <Name>.cs. The visual graph is not a second script, it is a view of the C# in that file.
//
//   Read():   .cs text -> graph.   Every statement in Start / Update / FixedUpdate / Draw / End becomes a node.
//             A call that matches a node (Move(1, 0);  if (Pressed("Space")) { ... }) becomes that node, with its values.
//             Anything else you typed (health -= 1;  a for loop, a comment) becomes a "Code" node that holds your exact text.
//   Write():  graph + the current .cs text -> new .cs text. Only the inside of the event methods is rewritten. Fields,
//             properties, your own methods, usings and comments outside those methods are left byte for byte as they are.
//
// Where nodes sit on the canvas (and links the code cannot show, like one value feeding several inputs) is stored in a
// small SEPARATE file next to the scripts (Layout/<Name>.layout.json), so the .cs holds only your code. The layout also holds
// a fingerprint of each event method as it was last written. If a method still matches its fingerprint, the graph comes back
// exactly (positions, fan-out). If you changed that method in the code editor, it is read again from the code and the other
// methods keep their layout. Older files that still end with a "// #sage-graph ..." line are read as before and lose that
// line the next time they are written.
//
// The methods you write in the class (int Add(int a, int b), void Explode()) become nodes of their own, category
// "My Functions": parameters are input pins, a return value is a value node. See ScriptGraph.h SetUserNodeDescs().
//
// No ImGui here: the unit tests use it.

#include "Scene/VisualScript/ScriptGraph.h"

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

    struct ScriptSource {
        struct ReadResult {
            ScriptGraph              graph;
            bool                     foundClass = false;     // false: no class of that name in the text
            std::vector<std::string> warnings;
        };

        struct WriteResult {
            bool                     ok = false;
            std::string              error;                  // when !ok (nothing should be saved)
            std::string              text;                   // the whole new .cs (no layout line unless LayoutStorage::Embedded)
            std::string              layout;                 // the layout as JSON text: save it as Layout/<Name>.layout.json
            std::unordered_map<int, std::vector<int>> nodeLines;   // node id -> 0-based line numbers in 'text'
            std::vector<Diagnostic>  diagnostics;            // problems in the graph (unconnected nodes, loops ...)
            bool                     HasErrors() const;
        };

        enum class LayoutStorage { Separate, Embedded };   // Embedded: the old "// #sage-graph" line at the end of the .cs

        // 'className' is the class to look for (the file name). Always returns a graph (empty when nothing was found).
        // 'layoutJson' is the content of Layout/<Name>.layout.json ("" = none; a "// #sage-graph" line in the text is the fallback).
        static ReadResult  Read(const std::string& csText, const std::string& className, const std::string& layoutJson = "");
        static WriteResult Write(const std::string& csText, const ScriptGraph& graph, LayoutStorage storage = LayoutStorage::Separate);

        // Does the text still end with an old "// #sage-graph" line?
        static bool        HasEmbeddedLayout(const std::string& csText);

        // Does the text declare a class that derives from Script (and is not a ScriptableObject)?
        static bool        DerivesFromScript(const std::string& csText);
        // The first class declared in the text that derives from Script ("" = none).
        static std::string FirstScriptClass(const std::string& csText);

        // Puts lines at the start of event methods ("Start" -> lines, indented for a method at the left edge, 8 spaces),
        // adding a method that is missing. Used to merge an old blueprint half into the .cs.
        static std::string PrependToMethods(const std::string& csText, const std::string& className,
            const std::map<std::string, std::vector<std::string>>& linesPerMethod);

        // The comment line at the end of the file that holds the layout (exposed for tests).
        static const char* TrailerPrefix();
    };

} // namespace Sage