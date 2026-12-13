#pragma once

#include <string>

namespace Sage {

    /// Attaches a C# script class to an entity. The ScriptEngine creates an instance of the class named
    /// `className` (a Script subclass in GameScripts.dll) when it sees this component.
    struct Script {
        std::string className;
        std::string fields;   // JSON object: the values of the script's public fields, e.g. {"Speed":3}. Empty = the defaults.
    };

} // namespace Sage