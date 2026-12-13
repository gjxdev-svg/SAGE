// Put this file in Editor/UI/ScriptBuilder.cpp
#include "UI/ScriptBuilder.h"

#include "Core/Log.h"

#include <SDL3/SDL.h>

#include <chrono>
#include <vector>

namespace Sage {

namespace fs = std::filesystem;

namespace {

// Runs a program and waits for it. SDL's process API handles quoting and Unicode paths on every platform.
void RunProcess(const std::vector<std::string>& args, const std::string& dotnetRoot, ScriptBuilder::Result& result) {
    std::vector<const char*> argv;
    for (const std::string& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);

    SDL_Environment* env = SDL_CreateEnvironment(true);   // a copy of this process' environment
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

} // namespace

ScriptBuilder::~ScriptBuilder() { Join(); }

void ScriptBuilder::Join() {
    if (m_thread.joinable()) m_thread.join();
}

bool ScriptBuilder::Start(const EditorProject& project, const fs::path& dotnetRoot, const fs::path& scriptCoreDll) {
    if (m_running.load()) return false;

    std::error_code ec;
    const fs::path dotnetExe = dotnetRoot / (
#if defined(_WIN32)
        "dotnet.exe"
#else
        "dotnet"
#endif
    );
    if (dotnetRoot.empty() || !fs::exists(dotnetExe, ec)) {
        SAGE_LOG_ERROR("Build scripts: the bundled .NET SDK was not found (%s)", PathToUtf8(dotnetExe).c_str());
        return false;
    }
    if (!project.HasScripts()) {
        SAGE_LOG_ERROR("Build scripts: %s does not exist", PathToUtf8(project.ScriptsProject()).c_str());
        return false;
    }

    Join();   // the previous thread has finished (m_running is false)
    m_running = true;

    std::vector<std::string> args = {
        PathToUtf8(dotnetExe),
        "build",
        PathToUtf8(project.ScriptsProject()),
        "-c", "Debug",
        "-o", PathToUtf8(project.ScriptsOutputDir()),
        "--nologo", "-v:q",
        "-nodeReuse:false",
        "-p:UseSharedCompilation=false",
        "-p:SageScriptCoreDll=" + PathToUtf8(scriptCoreDll),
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

bool ScriptBuilder::TakeResult(Result& out) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_hasResult) return false;
    out = std::move(m_result);
    m_hasResult = false;
    return true;
}

} // namespace Sage
