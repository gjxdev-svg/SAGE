#pragma once

// Put this file in Editor/UI/ScriptBuild.h
//
// Builds Scripts/GameScripts/GameScripts.csproj with the .NET SDK that ships with the engine, on a background thread,
// into the folder the ScriptEngine watches (SAGE_SCRIPT_DIR). It does the same as the SageScripts CMake target, so the
// running game hot reloads the new DLL. (ScriptBuilder.h is for the future project-folder layout; this one is for the
// layout the engine uses today.)

#include "UI/EditorProject.h"   // PathToUtf8

#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Sage {

class ScriptBuild {
public:
    struct Result {
        bool        ok = false;
        int         exitCode = -1;
        double      seconds = 0.0;
        std::string output;   // everything `dotnet build` printed (stdout + stderr)
    };

    ScriptBuild() = default;
    ~ScriptBuild() { Join(); }

    ScriptBuild(const ScriptBuild&) = delete;
    ScriptBuild& operator=(const ScriptBuild&) = delete;

    // false if a build is already running or the SDK / project is missing (the reason goes to 'error').
    bool Start(const std::filesystem::path& dotnetRoot, const std::filesystem::path& csproj,
               const std::filesystem::path& outputDir, const std::string& configuration, std::string* error = nullptr) {
        auto fail = [&](const std::string& message) {
            if (error) *error = message;
            return false;
        };
        if (m_running.load()) return fail("a build is already running");

        std::error_code ec;
        const std::filesystem::path dotnetExe = dotnetRoot / (
#if defined(_WIN32)
            "dotnet.exe"
#else
            "dotnet"
#endif
        );
        if (dotnetRoot.empty() || !std::filesystem::exists(dotnetExe, ec))
            return fail("the bundled .NET SDK was not found (" + PathToUtf8(dotnetExe) + ")");
        if (!std::filesystem::exists(csproj, ec))
            return fail(PathToUtf8(csproj) + " does not exist");

        Join();
        m_running = true;

        std::vector<std::string> args = {
            PathToUtf8(dotnetExe), "build", PathToUtf8(csproj),
            "-c", configuration,
            "-o", PathToUtf8(outputDir),
            "--nologo", "-v:q",
            "-nodeReuse:false",
            "-p:UseSharedCompilation=false",
        };
        const std::string root = PathToUtf8(dotnetRoot);

        m_thread = std::thread([this, args = std::move(args), root] {
            const auto start = std::chrono::steady_clock::now();
            Result result;
            RunProcess(args, root, result);
            result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_result = std::move(result);
                m_hasResult = true;
            }
            m_running = false;
        });
        return true;
    }

    bool IsRunning() const { return m_running.load(); }

    // Returns true exactly once per finished build.
    bool TakeResult(Result& out) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_hasResult) return false;
        out = std::move(m_result);
        m_hasResult = false;
        return true;
    }

private:
    void Join() {
        if (m_thread.joinable()) m_thread.join();
    }

    // Runs a program and waits for it. SDL's process API handles quoting and Unicode paths on every platform.
    static void RunProcess(const std::vector<std::string>& args, const std::string& dotnetRoot, Result& result) {
        std::vector<const char*> argv;
        for (const std::string& a : args) argv.push_back(a.c_str());
        argv.push_back(nullptr);

        SDL_Environment* env = SDL_CreateEnvironment(true);
        if (env) {
            SDL_SetEnvironmentVariable(env, "DOTNET_ROOT", dotnetRoot.c_str(), true);
            SDL_SetEnvironmentVariable(env, "DOTNET_CLI_TELEMETRY_OPTOUT", "1", true);
            SDL_SetEnvironmentVariable(env, "DOTNET_NOLOGO", "1", true);
            SDL_SetEnvironmentVariable(env, "DOTNET_SKIP_FIRST_TIME_EXPERIENCE", "1", true);
        }

        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
        if (env) SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);

        SDL_Process* process = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);

        if (!process) {
            result.output = std::string("Could not start the .NET SDK: ") + SDL_GetError();
            if (env) SDL_DestroyEnvironment(env);
            return;
        }

        size_t size = 0;
        int exitCode = -1;
        void* data = SDL_ReadProcess(process, &size, &exitCode);   // blocks until the process ends
        if (data) {
            result.output.assign(static_cast<const char*>(data), size);
            SDL_free(data);
        }
        result.exitCode = exitCode;
        result.ok = (exitCode == 0);

        SDL_DestroyProcess(process);
        if (env) SDL_DestroyEnvironment(env);
    }

    std::thread       m_thread;
    std::atomic<bool> m_running{ false };
    std::mutex        m_mutex;
    Result            m_result;
    bool              m_hasResult = false;
};

} // namespace Sage
