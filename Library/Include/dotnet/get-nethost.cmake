# Downloads the static libnethost for ALL supported platforms into Library/Include/dotnet/lib/<rid>/.
# Works on macOS, Windows and Linux (it only needs CMake and internet access):
#
#     cmake -P Library/Include/dotnet/get-nethost.cmake
#     cmake -DVER=11.0.0 -P Library/Include/dotnet/get-nethost.cmake     (pick another host pack version)
#
# Commit the resulting lib/ folder so every machine and CI job builds the same way.
cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED VER)
    set(VER "11.0.0")
endif()
get_filename_component(HERE "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)

foreach(rid IN ITEMS osx-arm64 osx-x64 linux-x64 linux-arm64 win-x64 win-arm64)
    set(url "https://api.nuget.org/v3-flatcontainer/microsoft.netcore.app.host.${rid}/${VER}/microsoft.netcore.app.host.${rid}.${VER}.nupkg")
    set(pkg "${HERE}/_dl/${rid}.nupkg")
    message(STATUS "[${rid}] downloading host pack ${VER}")
    file(DOWNLOAD "${url}" "${pkg}" STATUS status)
    list(GET status 0 code)
    if(NOT code EQUAL 0)
        message(WARNING "[${rid}] download failed: ${status}")
        continue()
    endif()

    file(ARCHIVE_EXTRACT INPUT "${pkg}" DESTINATION "${HERE}/_dl/${rid}")
    file(GLOB candidates "${HERE}/_dl/${rid}/runtimes/${rid}/native/libnethost.*")
    set(found FALSE)
    foreach(f IN LISTS candidates)
        if(f MATCHES "\\.(a|lib)$")          # the static library only
            file(MAKE_DIRECTORY "${HERE}/lib/${rid}")
            file(COPY "${f}" DESTINATION "${HERE}/lib/${rid}")
            message(STATUS "[${rid}] -> lib/${rid}/")
            set(found TRUE)
        endif()
    endforeach()
    if(NOT found)
        message(WARNING "[${rid}] no static libnethost in the pack (found: ${candidates})")
    endif()
endforeach()

file(REMOVE_RECURSE "${HERE}/_dl")
message(STATUS "Done. Commit Library/Include/dotnet/lib/")
