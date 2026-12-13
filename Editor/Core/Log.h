#pragma once

// Put this file in Editor/Core/Log.h
//
// The engine's logger. No SDL dependency, so tests can use it.
//
// A message is a LogEntry: level, source ("engine", "script", "build", "editor" ...), text, optional detail (a stack
// trace), optional place (file / line / object / asset). The Console panel shows entries; Log::Write(...) with the
// old printf style still works and fills the entry for you:
//   SAGE_LOG_INFO("[script] Hello");        -> source "script", text "Hello"
//   SAGE_LOG_ERROR("Scripts: build FAILED"); -> source "script", text "build FAILED"
//   SAGE_LOG_INFO("Something happened");     -> source "engine"
// Default output is stderr. SetEntrySink() receives every entry as well (the Console); SetSink() is the old line
// based sink, which replaces stderr.

#include <functional>
#include <string>

namespace Sage {

    enum class LogLevel { Info, Warn, Error };

    struct LogEntry {
        LogLevel    level = LogLevel::Info;
        std::string source = "engine";   // lower case, no spaces
        std::string text;                // the message (first line)
        std::string detail;              // more lines: a stack trace, build output ...
        std::string file;                // a source file the message is about (clickable); relative paths are in Scripts/GameScripts
        int         line = 0;            // 1-based, 0 = none
        int         column = 0;
        std::string objectGuid;          // 32 hex chars: clicking selects this object in the Hierarchy
        std::string objectName;          // shown instead of the guid
        std::string assetName;           // clicking selects this asset in the Project panel
        std::string clock;               // "HH:MM:SS.mmm" (filled in when empty)
    };

    class Log {
    public:
        using Sink = std::function<void(LogLevel level, const std::string& line)>;
        using EntrySink = std::function<void(const LogEntry& entry)>;

        static void SetSink(Sink sink);
        static void SetEntrySink(EntrySink sink);

        static void Write(LogLevel level, const char* fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
            __attribute__((format(printf, 2, 3)))
#endif
            ;

        // A finished entry (a script's exception with its trace, a build error with its file and line).
        static void WriteEntry(LogEntry entry);

        // ---- helpers (public so tests and the Console can use them) --------------------------------------------------------
        // "[script] text" or "Scripts: text" -> source + text. Anything else keeps source "engine".
        static void        Split(const std::string& raw, std::string& source, std::string& text);
        // Entry from a plain message: Split + first line / detail split.
        static LogEntry    MakeEntry(LogLevel level, const std::string& raw);
        // "[12:34:56.789] [WARN ] [source] text" (the [source] part is left out for "engine").
        static std::string FormatLine(const LogEntry& entry);
        static std::string Clock();      // "HH:MM:SS.mmm", local time
        // The engine writes many things with plain SDL_Log; the words decide the level.
        static LogLevel    GuessLevel(const std::string& text);
    };

} // namespace Sage

#define SAGE_LOG_INFO(...)  ::Sage::Log::Write(::Sage::LogLevel::Info,  __VA_ARGS__)
#define SAGE_LOG_WARN(...)  ::Sage::Log::Write(::Sage::LogLevel::Warn,  __VA_ARGS__)
#define SAGE_LOG_ERROR(...) ::Sage::Log::Write(::Sage::LogLevel::Error, __VA_ARGS__)