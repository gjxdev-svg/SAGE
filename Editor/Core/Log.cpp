#include "Core/Log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace Sage {

    namespace {

        std::mutex& SinkMutex() { static std::mutex m; return m; }
        Log::Sink& SinkRef() { static Log::Sink s; return s; }

        const char* LevelName(LogLevel l) {
            switch (l) {
            case LogLevel::Info:  return "INFO ";
            case LogLevel::Warn:  return "WARN ";
            case LogLevel::Error: return "ERROR";
            }
            return "?????";
        }

        std::string Timestamp() {
            using namespace std::chrono;
            const auto now = system_clock::now();
            const std::time_t t = system_clock::to_time_t(now);
            const int ms = static_cast<int>(duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000);
            std::tm tm{};
#if defined(_WIN32)
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03d", tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
            return buf;
        }

        // Colour only when stderr is a real terminal (so redirected log files stay clean) and NO_COLOR is not set.
        bool UseColor() {
            static const bool use = [] {
                if (std::getenv("NO_COLOR")) return false;
#if defined(_WIN32)
                if (!_isatty(_fileno(stderr))) return false;
                HANDLE h = ::GetStdHandle(STD_ERROR_HANDLE);
                DWORD mode = 0;
                return ::GetConsoleMode(h, &mode) && ::SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
                return isatty(fileno(stderr)) != 0;
#endif
                }();
            return use;
        }

        const char* LevelColor(LogLevel l) {
            if (l == LogLevel::Warn)  return "\033[33m";   // yellow
            if (l == LogLevel::Error) return "\033[31m";   // red
            return "";
        }

    } // namespace

    void Log::SetSink(Sink sink) {
        std::lock_guard<std::mutex> lock(SinkMutex());
        SinkRef() = std::move(sink);
    }

    void Log::Write(LogLevel level, const char* fmt, ...) {
        char message[1024];
        va_list args, again;
        va_start(args, fmt);
        va_copy(again, args);
        const int length = std::vsnprintf(message, sizeof(message), fmt, args);
        va_end(args);

        std::string line = "[" + Timestamp() + "] [" + LevelName(level) + "] ";
        if (length >= static_cast<int>(sizeof(message))) {   // long messages (a script's stack trace) are kept whole
            std::string whole(static_cast<size_t>(length) + 1, '\0');
            std::vsnprintf(whole.data(), whole.size(), fmt, again);
            whole.resize(static_cast<size_t>(length));
            line += whole;
        }
        else {
            line += message;
        }
        va_end(again);

        std::lock_guard<std::mutex> lock(SinkMutex());
        if (SinkRef()) SinkRef()(level, line);
        else if (UseColor() && level != LogLevel::Info)
            std::fprintf(stderr, "%s%s\033[0m\n", LevelColor(level), line.c_str());
        else           std::fprintf(stderr, "%s\n", line.c_str());
    }

} // namespace Sage