#include "Core/Log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cctype>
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
        Log::EntrySink& EntrySinkRef() { static Log::EntrySink s; return s; }

        const char* LevelName(LogLevel l) {
            switch (l) {
            case LogLevel::Info:  return "INFO ";
            case LogLevel::Warn:  return "WARN ";
            case LogLevel::Error: return "ERROR";
            }
            return "?????";
        }

        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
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

    void Log::SetEntrySink(EntrySink sink) {
        std::lock_guard<std::mutex> lock(SinkMutex());
        EntrySinkRef() = std::move(sink);
    }

    std::string Log::Clock() { return Timestamp(); }

    LogLevel Log::GuessLevel(const std::string& raw) {
        const std::string text = Lower(raw);
        auto has = [&](const char* word) { return text.find(word) != std::string::npos; };
        if (has("warning") || has("ignored") || has("disabled") || has("skipped") || has("requested but")) return LogLevel::Warn;
        if (has("failed") || has("error") || has("could not") || has("cannot") || has("invalid") || has("not available"))
            return LogLevel::Error;
        return LogLevel::Info;
    }

    void Log::Split(const std::string& raw, std::string& source, std::string& text) {
        source = "engine";
        text = raw;

        auto alpha = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
        auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '-' || c == '/'; };
        auto alias = [](std::string name) {
            const size_t slash = name.find('/');
            if (slash != std::string::npos) name.resize(slash);   // "rhi/vulkan" -> "rhi"
            if (name == "scripts") return std::string("script");
            return name;
            };

        // "[source] text" and "[Vulkan ERROR] text"
        if (raw.size() > 3 && raw[0] == '[' && alpha(raw[1])) {
            const size_t close = raw.find(']');
            if (close != std::string::npos && close <= 25) {
                size_t end = 1;
                while (end < close && word(raw[end])) ++end;
                if (end > 1) {
                    source = alias(Lower(raw.substr(1, end - 1)));
                    size_t at = close + 1;
                    while (at < raw.size() && raw[at] == ' ') ++at;
                    text = raw.substr(at);
                    return;
                }
            }
        }

        // "Scripts: build failed", "RHI/Vulkan: no window": a short single word, a colon and a space
        const size_t colon = raw.find(": ");
        if (colon != std::string::npos && colon >= 3 && colon <= 24 && alpha(raw[0])) {
            bool single = true;
            for (size_t i = 0; i < colon; ++i) if (!word(raw[i])) { single = false; break; }
            if (single && colon + 2 < raw.size()) {
                source = alias(Lower(raw.substr(0, colon)));
                text = raw.substr(colon + 2);
            }
        }
    }

    LogEntry Log::MakeEntry(LogLevel level, const std::string& raw) {
        LogEntry entry;
        entry.level = level;
        std::string body;
        Split(raw, entry.source, body);
        while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) body.pop_back();
        const size_t nl = body.find('\n');
        if (nl == std::string::npos) {
            entry.text = body;
        }
        else {
            entry.text = body.substr(0, nl);
            entry.detail = body.substr(nl + 1);
            while (!entry.text.empty() && entry.text.back() == '\r') entry.text.pop_back();
        }
        return entry;
    }

    std::string Log::FormatLine(const LogEntry& entry) {
        std::string line = "[" + (entry.clock.empty() ? Timestamp() : entry.clock) + "] [" + LevelName(entry.level) + "] ";
        if (entry.source != "engine" && !entry.source.empty()) line += "[" + entry.source + "] ";
        line += entry.text;
        if (!entry.file.empty()) line += "  @ " + entry.file + (entry.line > 0 ? ":" + std::to_string(entry.line) : "");
        if (!entry.detail.empty()) line += "\n" + entry.detail;
        return line;
    }

    void Log::WriteEntry(LogEntry entry) {
        if (entry.clock.empty()) entry.clock = Timestamp();
        if (entry.source.empty()) entry.source = "engine";
        const std::string line = FormatLine(entry);

        std::lock_guard<std::mutex> lock(SinkMutex());
        if (SinkRef()) {
            SinkRef()(entry.level, line);   // the old line sink replaces stderr
        }
        else if (UseColor() && entry.level != LogLevel::Info) {
            std::fprintf(stderr, "%s%s\033[0m\n", LevelColor(entry.level), line.c_str());
        }
        else {
            std::fprintf(stderr, "%s\n", line.c_str());
        }
        if (EntrySinkRef()) EntrySinkRef()(entry);
    }

    void Log::Write(LogLevel level, const char* fmt, ...) {
        char message[1024];
        va_list args, again;
        va_start(args, fmt);
        va_copy(again, args);
        const int length = std::vsnprintf(message, sizeof(message), fmt, args);
        va_end(args);

        std::string text;
        if (length >= static_cast<int>(sizeof(message))) {   // long messages (a script's stack trace) are kept whole
            std::string whole(static_cast<size_t>(length) + 1, '\0');
            std::vsnprintf(whole.data(), whole.size(), fmt, again);
            whole.resize(static_cast<size_t>(length));
            text = std::move(whole);
        }
        else {
            text = message;
        }
        va_end(again);

        WriteEntry(MakeEntry(level, text));
    }

} // namespace Sage