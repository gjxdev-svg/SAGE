#include "Core/Log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>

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

} // namespace

void Log::SetSink(Sink sink) {
    std::lock_guard<std::mutex> lock(SinkMutex());
    SinkRef() = std::move(sink);
}

void Log::Write(LogLevel level, const char* fmt, ...) {
    char message[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    const std::string line = "[" + Timestamp() + "] [" + LevelName(level) + "] " + message;

    std::lock_guard<std::mutex> lock(SinkMutex());
    if (SinkRef()) SinkRef()(level, line);
    else           std::fprintf(stderr, "%s\n", line.c_str());
}

} // namespace Sage