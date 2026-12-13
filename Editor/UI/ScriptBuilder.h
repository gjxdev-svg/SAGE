#pragma once

// Put this file in Editor/UI/ScriptBuilder.h
//
// Builds the project's C# scripts (Scripts/GameScripts.csproj -> Library/Scripts/GameScripts.dll) with the .NET SDK
// that ships with the engine, on a background thread. The running ScriptEngine notices the new DLL and hot-reloads it.

#include "UI/EditorProject.h"

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace Sage {

class ScriptBuilder {
public:
    struct Result {
        bool        ok = false;
        int         exitCode = -1;
        double      seconds = 0.0;
        std::string output;      // everything `dotnet build` printed (stdout + stderr)
    };

    ScriptBuilder() = default;
    ~ScriptBuilder();

    ScriptBuilder(const ScriptBuilder&) = delete;
    ScriptBuilder& operator=(const ScriptBuilder&) = delete;

    // false if a build is already running or the project / SDK is missing (the reason is logged).
    bool Start(const EditorProject& project, const std::filesystem::path& dotnetRoot, const std::filesystem::path& scriptCoreDll);

    bool IsRunning() const { return m_running.load(); }

    // Returns true exactly once per finished build.
    bool TakeResult(Result& out);

private:
    void Join();

    std::thread       m_thread;
    std::atomic<bool> m_running{ false };
    std::mutex        m_mutex;
    Result            m_result;
    bool              m_hasResult = false;
};

} // namespace Sage
