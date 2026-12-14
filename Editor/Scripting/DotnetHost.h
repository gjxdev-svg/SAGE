#pragma once

// Put this file in Editor/Scripting/DotnetHost.h
//
// Finds the .NET runtime that ships WITH the engine (<exeDir>/dotnet, copied there by SageDotnet.cmake) and asks
// nethost for that runtime's hostfxr, so the machine's own .NET install is never used or required.
//
// In ScriptEngine.cpp replace your current get_hostfxr_path(...) call with:
//
//     std::filesystem::path hostfxrPath;
//     if (!Sage::Dotnet::GetHostfxrPath(hostfxrPath)) return false;
//     // load hostfxrPath with dlopen / LoadLibrary exactly as you do today
//
// Everything after that (hostfxr_initialize_for_runtime_config with SageScriptCore.runtimeconfig.json,
// get_runtime_delegate, load_assembly_and_get_function_pointer) stays unchanged: hostfxr works out the framework
// location from its own path (dotnet/host/fxr/<version>/), so Microsoft.NETCore.App resolves to dotnet/shared/.

#include "Core/Log.h"

#include <SDL3/SDL.h>
#include "Core/BasePath.h"
#include <nethost.h>

#include <filesystem>
#include <string>
#include <vector>

namespace Sage::Dotnet {

// Shipped layout first, then the dev-tree copy that CMake downloaded. Empty path = not found.
inline std::filesystem::path BundledRoot() {
    namespace fs = std::filesystem;
    std::error_code ec;

    if (const char* base = Sage::BasePath()) {
        const fs::path shipped = fs::path(base) / "dotnet";
        if (fs::exists(shipped / "host" / "fxr", ec)) return shipped;
    }
#ifdef SAGE_DOTNET_ROOT
    {
        const fs::path dev = fs::path(SAGE_DOTNET_ROOT);
        if (fs::exists(dev / "host" / "fxr", ec)) return dev;
    }
#endif
    return {};
}

// Returns the full path of the bundled hostfxr library.
inline bool GetHostfxrPath(std::filesystem::path& out) {
    const std::filesystem::path root = BundledRoot();
    if (root.empty()) {
        SAGE_LOG_ERROR("Bundled .NET runtime not found (expected <exe>/dotnet). Re-run the CMake build so it is copied.");
        return false;
    }

    const std::basic_string<char_t> rootNative = root.native();   // char on macOS/Linux, wchar_t on Windows

    get_hostfxr_parameters params{};
    params.size = sizeof(get_hostfxr_parameters);
    params.dotnet_root = rootNative.c_str();   // search ONLY here, ignore system installs and DOTNET_ROOT

    std::vector<char_t> buffer(1024);
    size_t size = buffer.size();
    int rc = get_hostfxr_path(buffer.data(), &size, &params);
    if (rc != 0 && size > buffer.size()) {      // HostApiBufferTooSmall: size now holds the needed length
        buffer.resize(size);
        rc = get_hostfxr_path(buffer.data(), &size, &params);
    }
    if (rc != 0) {
        SAGE_LOG_ERROR("get_hostfxr_path failed (0x%x) for .NET root %s", static_cast<unsigned>(rc), root.string().c_str());
        return false;
    }

    out = std::filesystem::path(buffer.data());
    return true;
}

} // namespace Sage::Dotnet