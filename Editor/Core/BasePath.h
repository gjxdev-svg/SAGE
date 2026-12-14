#pragma once
// Where the engine's own files (Shaders, Assets, dotnet, SageScriptCore.dll, Game) live.
//
// Normally that is the folder of the program, exactly what SDL_GetBasePath() returns (the editor, and a macOS app, whose
// data is in Contents/Resources). An exported Windows or Linux game keeps the folder tidy instead: the player sits next to
// a single "SAGE_Data" folder that holds everything else, so a player sees just <Game>.exe and SAGE_Data. If that folder
// is there, it is the base.
#include <SDL3/SDL.h>
#include <filesystem>
#include <string>

namespace Sage {

inline constexpr const char* kExportDataFolder = "SAGE_Data";

// Same contract as SDL_GetBasePath(): a path with a trailing separator, or nullptr when SDL cannot tell.
inline const char* BasePath() {
    static const std::string path = [] {
        const char* exe = SDL_GetBasePath();
        if (!exe) return std::string();
        std::error_code ec;
        const std::filesystem::path data = std::filesystem::path(exe) / kExportDataFolder;
        if (std::filesystem::is_directory(data, ec)) return (data / "").string();
        return std::string(exe);
    }();
    return path.empty() ? nullptr : path.c_str();
}

} // namespace Sage
