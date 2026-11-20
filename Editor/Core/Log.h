#pragma once

#include <functional>
#include <string>

namespace Sage {

enum class LogLevel { Info, Warn, Error };

// Minimal thread-safe logger for the engine core (no SDL dependency, so tests can use it).
// Default sink: stderr with timestamp and level. Replace it to forward to a console panel or a file.
class Log {
public:
    using Sink = std::function<void(LogLevel level, const std::string& line)>;

    static void SetSink(Sink sink);
    static void Write(LogLevel level, const char* fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
        __attribute__((format(printf, 2, 3)))
#endif
        ;
};

} // namespace Sage

#define SAGE_LOG_INFO(...)  ::Sage::Log::Write(::Sage::LogLevel::Info,  __VA_ARGS__)
#define SAGE_LOG_WARN(...)  ::Sage::Log::Write(::Sage::LogLevel::Warn,  __VA_ARGS__)
#define SAGE_LOG_ERROR(...) ::Sage::Log::Write(::Sage::LogLevel::Error, __VA_ARGS__)