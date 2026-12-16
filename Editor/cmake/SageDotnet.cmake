# .NET hosting (nethost) + C# script projects, for Windows / macOS / Linux.
# Needs SAGE_ROOT and SAGE_INCLUDE_DIR (set in Editor/CMakeLists.txt before this is included).
#
# The .NET 11 SDK (which includes the runtime) is downloaded ONCE into <repo>/Library/Tools/dotnet
# (add that folder to .gitignore) and is copied next to the executable as <exeDir>/dotnet, so end users
# never have to install anything from Microsoft. The engine only ever uses that private copy.

set(SAGE_DOTNET_DIR "${SAGE_INCLUDE_DIR}/dotnet")

# ---- which .NET to bundle -------------------------------------------------------------------------------------------
set(SAGE_DOTNET_CHANNEL "11.0" CACHE STRING ".NET channel to bundle")
# .NET 11 is released (GA), so this is empty = latest released SDK of the channel.
# Only set to "preview" or "daily" if you deliberately want pre-release builds of a future channel.
set(SAGE_DOTNET_QUALITY "" CACHE STRING "dotnet-install quality: '' (released), 'preview' or 'daily'")
# Optional exact SDK version for reproducible builds, e.g. 11.0.100 (overrides the channel).
set(SAGE_DOTNET_VERSION "" CACHE STRING "Exact .NET SDK version to install (empty = latest of the channel)")
option(SAGE_BUNDLE_DOTNET_SDK "Copy the whole SDK next to the executable (editor). OFF = runtime only (exported games)" ON)

set(SAGE_DOTNET_ROOT "${SAGE_ROOT}/Library/Tools/dotnet")
set(SAGE_DOTNET "${SAGE_DOTNET_ROOT}/dotnet${CMAKE_EXECUTABLE_SUFFIX}")

# Runtime identifier of the machine we are building for.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|ARM64|aarch64)$")
    set(_arch arm64)
else()
    set(_arch x64)
endif()
if(WIN32)
    set(SAGE_DOTNET_RID "win-${_arch}")
    set(_nethost_file "libnethost.lib")
elseif(APPLE)
    set(SAGE_DOTNET_RID "osx-${_arch}")
    set(_nethost_file "libnethost.a")
else()
    set(SAGE_DOTNET_RID "linux-${_arch}")
    set(_nethost_file "libnethost.a")
endif()

set(SAGE_NETHOST "${SAGE_DOTNET_DIR}/lib/${SAGE_DOTNET_RID}/${_nethost_file}")

if(NOT EXISTS "${SAGE_NETHOST}")
    message(FATAL_ERROR "Missing ${SAGE_NETHOST}\nRun: cmake -P \"${SAGE_DOTNET_DIR}/get-nethost.cmake\"")
endif()
if(NOT EXISTS "${SAGE_DOTNET_DIR}/nethost.h")
    message(FATAL_ERROR "Missing nethost.h / hostfxr.h / coreclr_delegates.h in ${SAGE_DOTNET_DIR}")
endif()

# ---- download the SDK into Library/Tools/dotnet (only when missing) ----------------------------------------------------
# The installer script is fetched with retries. A failed download used to be ignored: the script file came out empty,
# running an empty script "succeeds" (exit code 0) and the configure step then failed with a confusing message (this is
# what turned the Debian 12 job red). Now a bad download is retried, then tried again with curl/wget, then reported as such.
function(sage_fetch_installer url dest)
    foreach(_try RANGE 1 4)
        file(REMOVE "${dest}")
        file(DOWNLOAD "${url}" "${dest}" STATUS _st TIMEOUT 60 TLS_VERIFY ON)
        list(GET _st 0 _code)
        if(_code EQUAL 0 AND EXISTS "${dest}")
            file(SIZE "${dest}" _size)
            if(_size GREATER 1000)
                return()
            endif()
        endif()
        message(STATUS "Downloading ${url} failed (attempt ${_try}/4: ${_st}), retrying")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 3)
    endforeach()
    find_program(_sage_curl curl)
    find_program(_sage_wget wget)
    if(_sage_curl)
        execute_process(COMMAND "${_sage_curl}" -fsSL --retry 4 --retry-delay 3 -o "${dest}" "${url}" RESULT_VARIABLE _rc)
    elseif(_sage_wget)
        execute_process(COMMAND "${_sage_wget}" -q -t 4 -O "${dest}" "${url}" RESULT_VARIABLE _rc)
    else()
        set(_rc 1)
    endif()
    if(_rc EQUAL 0 AND EXISTS "${dest}")
        file(SIZE "${dest}" _size)
        if(_size GREATER 1000)
            return()
        endif()
    endif()
    message(FATAL_ERROR "Could not download the .NET installer script from ${url}. Check your internet connection.")
endfunction()

if(NOT EXISTS "${SAGE_DOTNET}")
    message(STATUS "Installing .NET SDK ${SAGE_DOTNET_CHANNEL} into ${SAGE_DOTNET_ROOT} (one time, needs internet)")

    if(WIN32)
        sage_fetch_installer("https://dot.net/v1/dotnet-install.ps1" "${CMAKE_BINARY_DIR}/dotnet-install.ps1")
        if(SAGE_DOTNET_VERSION)
            set(_args -Version ${SAGE_DOTNET_VERSION} -InstallDir "${SAGE_DOTNET_ROOT}" -NoPath)
        else()
            set(_args -Channel ${SAGE_DOTNET_CHANNEL} -InstallDir "${SAGE_DOTNET_ROOT}" -NoPath)
            if(SAGE_DOTNET_QUALITY)
                list(APPEND _args -Quality ${SAGE_DOTNET_QUALITY})
            endif()
        endif()
        execute_process(
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_BINARY_DIR}/dotnet-install.ps1" ${_args}
            RESULT_VARIABLE _rc)
    else()
        sage_fetch_installer("https://dot.net/v1/dotnet-install.sh" "${CMAKE_BINARY_DIR}/dotnet-install.sh")
        if(SAGE_DOTNET_VERSION)
            set(_args --version ${SAGE_DOTNET_VERSION} --install-dir "${SAGE_DOTNET_ROOT}" --no-path)
        else()
            set(_args --channel ${SAGE_DOTNET_CHANNEL} --install-dir "${SAGE_DOTNET_ROOT}" --no-path)
            if(SAGE_DOTNET_QUALITY)
                list(APPEND _args --quality ${SAGE_DOTNET_QUALITY})
            endif()
        endif()
        execute_process(
            COMMAND bash "${CMAKE_BINARY_DIR}/dotnet-install.sh" ${_args}
            RESULT_VARIABLE _rc)
    endif()

    if(NOT _rc EQUAL 0 OR NOT EXISTS "${SAGE_DOTNET}")
        # one more try: the installer can fail on a flaky connection halfway through the 200 MB download
        message(STATUS ".NET SDK install did not finish (exit code ${_rc}); trying once more")
        file(REMOVE_RECURSE "${SAGE_DOTNET_ROOT}")
        if(WIN32)
            execute_process(COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_BINARY_DIR}/dotnet-install.ps1" ${_args} RESULT_VARIABLE _rc)
        else()
            execute_process(COMMAND bash "${CMAKE_BINARY_DIR}/dotnet-install.sh" ${_args} RESULT_VARIABLE _rc)
        endif()
    endif()
    if(NOT _rc EQUAL 0 OR NOT EXISTS "${SAGE_DOTNET}")
        message(FATAL_ERROR ".NET SDK install failed (exit code ${_rc}). Check your internet connection, "
                            "or adjust SAGE_DOTNET_CHANNEL / SAGE_DOTNET_VERSION.")
    endif()
endif()
message(STATUS ".NET hosting: ${SAGE_DOTNET_RID}, ${SAGE_NETHOST}")
message(STATUS ".NET SDK + runtime root: ${SAGE_DOTNET_ROOT}")

file(GLOB_RECURSE SAGE_SCRIPTING_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Scripting/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scripting/*.h")

# copy_directory_if_different needs CMake 3.26; older versions copy everything on every build.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.26)
    set(_sage_copy_dir copy_directory_if_different)
else()
    set(_sage_copy_dir copy_directory)
endif()

# Call after add_executable(<target> ...).
# sage_link_dotnet(<target> [RUNTIME_ONLY]): RUNTIME_ONLY ships just the .NET runtime (the exported game's player)
function(sage_link_dotnet target)
    target_include_directories(${target} PRIVATE "${SAGE_DOTNET_DIR}")
    target_link_libraries(${target} PRIVATE "${SAGE_NETHOST}" ${CMAKE_DL_LIBS})
    if(WIN32)
        target_compile_definitions(${target} PRIVATE NETHOST_USE_AS_STATIC)
    endif()

    # New projects must target the same .NET as SageScriptCore (a game built for an older one cannot reference it:
    # error CS1705). Read it from SageScriptCore.csproj so there is only one place to change.
    file(READ "${SAGE_ROOT}/Scripts/SageScriptCore/SageScriptCore.csproj" _core_csproj)
    string(REGEX MATCH "<TargetFramework>([^<]+)</TargetFramework>" _ "${_core_csproj}")
    set(_core_tfm "${CMAKE_MATCH_1}")
    if(NOT _core_tfm)
        message(FATAL_ERROR "Could not read <TargetFramework> from SageScriptCore.csproj")
    endif()

    target_compile_definitions(${target} PRIVATE
        SAGE_SCRIPT_TARGET_FRAMEWORK="${_core_tfm}"
        SAGE_SCRIPT_DIR="${CMAKE_CURRENT_BINARY_DIR}/Scripts"
        SAGE_SCRIPTCORE_SRC="${SAGE_ROOT}/Scripts/SageScriptCore"
        SAGE_CONTROLS_TARGETS="${SAGE_ROOT}/Scripts/Sage.Controls.targets"   # found even when the app runs from /Applications
        SAGE_DOTNET_ROOT="${SAGE_DOTNET_ROOT}")   # dev fallback; the shipped layout is <exeDir>/dotnet

    # Builds SageScriptCore + GameScripts into <build>/Scripts with the BUNDLED SDK (never the system one).
    # Re-run it to hot reload the scripts while the game runs.
    if(NOT TARGET SageScripts)
    add_custom_target(SageScripts
        COMMAND ${CMAKE_COMMAND} -E env
                DOTNET_ROOT=${SAGE_DOTNET_ROOT}
                DOTNET_CLI_TELEMETRY_OPTOUT=1
                DOTNET_NOLOGO=1
                DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1
                "${SAGE_DOTNET}" build "${SAGE_ROOT}/Scripts/SageScriptCore/SageScriptCore.csproj"
                -c $<CONFIG> -o "${CMAKE_CURRENT_BINARY_DIR}/Scripts" --nologo -v:q
        COMMENT "dotnet build SageScriptCore (bundled .NET ${SAGE_DOTNET_CHANNEL})"
        VERBATIM)
    endif()
    add_dependencies(${target} SageScripts)

    # Ship .NET next to the executable: <exeDir>/dotnet
    if(SAGE_BUNDLE_DOTNET_SDK AND NOT "${ARGV1}" STREQUAL "RUNTIME_ONLY")
        # Editor: the whole install (dotnet executable, host/, shared/, sdk/, packs/ ...) so scripts can be compiled.
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E ${_sage_copy_dir} "${SAGE_DOTNET_ROOT}" "$<TARGET_FILE_DIR:${target}>/dotnet"
            COMMENT "Copying .NET SDK + runtime next to the executable"
            VERBATIM)
    else()
        # Exported game: runtime only. Every player lands in the same folder, so the runtime is copied ONCE by its own
        # target. As a POST_BUILD step of each player, SagePlayer and SagePlayerDev linked at the same time under
        # "--parallel" and both wrote build/dotnet/shared at once ("Error copying directory ... dotnet/shared").
        if(NOT TARGET SageDotnetRuntime)
            add_custom_target(SageDotnetRuntime
                COMMAND ${CMAKE_COMMAND} -E ${_sage_copy_dir} "${SAGE_DOTNET_ROOT}/host"   "$<TARGET_FILE_DIR:${target}>/dotnet/host"
                COMMAND ${CMAKE_COMMAND} -E ${_sage_copy_dir} "${SAGE_DOTNET_ROOT}/shared" "$<TARGET_FILE_DIR:${target}>/dotnet/shared"
                COMMENT "Copying .NET runtime next to the executables"
                VERBATIM)
        endif()
        add_dependencies(${target} SageDotnetRuntime)
    endif()
endfunction()