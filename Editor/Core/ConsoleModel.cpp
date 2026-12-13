#include "Core/ConsoleModel.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace Sage {

    namespace {

        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        const char* LevelWord(LogLevel l) { return l == LogLevel::Error ? "ERROR" : l == LogLevel::Warn ? "WARN " : "INFO "; }

        bool ReadInt(const std::string& s, size_t& at, int& value) {
            if (at >= s.size() || !std::isdigit(static_cast<unsigned char>(s[at]))) return false;
            long v = 0;
            while (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at]))) { v = v * 10 + (s[at] - '0'); if (v > 100000000) v = 100000000; ++at; }
            value = static_cast<int>(v);
            return true;
        }

    } // namespace

    // ---- locations ------------------------------------------------------------------------------------------------------
    bool ParseCompilerLocation(const std::string& text, SourceLocation& out) {
        // look for "(<line>[,<col>...]): " preceded by a file name with an extension
        for (size_t open = text.find('('); open != std::string::npos; open = text.find('(', open + 1)) {
            size_t at = open + 1;
            int line = 0, column = 0;
            if (!ReadInt(text, at, line)) continue;
            if (at < text.size() && text[at] == ',') { ++at; if (!ReadInt(text, at, column)) continue; }
            while (at < text.size() && (text[at] == ',' || std::isdigit(static_cast<unsigned char>(text[at])))) ++at;   // (3,7,3,12)
            if (at + 1 >= text.size() || text[at] != ')' || text[at + 1] != ':') continue;
            std::string file = text.substr(0, open);
            while (!file.empty() && file.back() == ' ') file.pop_back();
            const size_t start = file.find_first_not_of(' ');
            if (start == std::string::npos) continue;
            file = file.substr(start);
            const size_t slash = file.find_last_of("/\\");
            const size_t dot = file.find_last_of('.');
            if (dot == std::string::npos || (slash != std::string::npos && dot < slash) || dot + 1 >= file.size()) continue;
            out.file = file; out.line = line; out.column = column;
            return true;
        }
        return false;
    }

    bool ParseStackLocation(const std::string& detail, SourceLocation& out) {
        for (size_t at = detail.find(":line "); at != std::string::npos; at = detail.find(":line ", at + 1)) {
            size_t n = at + 6;
            int line = 0;
            if (!ReadInt(detail, n, line)) continue;
            const size_t lineStart = detail.rfind('\n', at);
            const size_t from = lineStart == std::string::npos ? 0 : lineStart + 1;
            const size_t in = detail.rfind(" in ", at);
            if (in == std::string::npos || in < from) continue;
            std::string file = detail.substr(in + 4, at - (in + 4));
            if (file.empty() || file.find("SageScriptCore") != std::string::npos) continue;   // the engine's own frames
            out.file = file; out.line = line; out.column = 0;
            return true;
        }
        return false;
    }

    // ---- session log file -------------------------------------------------------------------------------------------------
    bool SessionLog::Open(const std::filesystem::path& folder, int keep, size_t maxBytes) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (ec) return false;

        // keep the newest keep-1 older files (this session adds one)
        std::vector<fs::path> old;
        for (const auto& item : fs::directory_iterator(folder, ec)) {
            const std::string name = item.path().filename().string();
            if (name.rfind("sage-", 0) == 0 && (item.path().extension() == ".log" || item.path().extension() == ".old")) old.push_back(item.path());
        }
        std::sort(old.begin(), old.end());   // the names start with a timestamp
        std::vector<fs::path> logs;
        for (const auto& p : old) if (p.extension() == ".log") logs.push_back(p);
        while (static_cast<int>(logs.size()) > std::max(0, keep - 1)) {
            fs::remove(logs.front(), ec);
            fs::remove(fs::path(logs.front()).concat(".old"), ec);
            logs.erase(logs.begin());
        }
        for (const auto& p : old) if (p.extension() == ".old") {   // an .old whose .log is gone
            fs::path base = p; base.replace_extension();
            if (!fs::exists(base, ec)) fs::remove(p, ec);
        }

        const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        std::tm tm{};
#if defined(_WIN32)
        localtime_s(&tm, &now);
#else
        localtime_r(&now, &tm);
#endif
        char name[64];
        std::snprintf(name, sizeof(name), "sage-%04d%02d%02d-%02d%02d%02d.log", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        m_path = folder / name;
        m_maxBytes = maxBytes;
        m_bytes = 0;
        m_file.open(m_path, std::ios::binary | std::ios::trunc);
        m_open = m_file.is_open();
        return m_open;
    }

    void SessionLog::Append(const std::string& text) {
        if (!m_open) return;
        m_file << text << '\n';
        m_bytes += text.size() + 1;
        if (m_bytes > m_maxBytes) Rotate();
    }

    void SessionLog::Flush() { if (m_open) m_file.flush(); }

    void SessionLog::Rotate() {
        namespace fs = std::filesystem;
        m_file.close();
        std::error_code ec;
        const fs::path older = fs::path(m_path).concat(".old");
        fs::remove(older, ec);
        fs::rename(m_path, older, ec);
        m_file.open(m_path, std::ios::binary | std::ios::trunc);
        m_open = m_file.is_open();
        m_bytes = 0;
        if (m_open) { m_file << "(log continued: the earlier part is in " << older.filename().string() << ")\n"; }
    }

    // ---- model ----------------------------------------------------------------------------------------------------------
    void ConsoleModel::Enrich(LogEntry& e) {
        if (e.source.empty()) e.source = "engine";
        if (e.clock.empty()) e.clock = Log::Clock();
        // a multi-line message: the first line is the message, the rest is the detail
        const size_t nl = e.text.find('\n');
        if (nl != std::string::npos) {
            std::string rest = e.text.substr(nl + 1);
            e.text.resize(nl);
            if (!e.text.empty() && e.text.back() == '\r') e.text.pop_back();
            e.detail = e.detail.empty() ? rest : rest + "\n" + e.detail;
        }
        while (!e.text.empty() && (e.text.back() == '\n' || e.text.back() == '\r')) e.text.pop_back();
        while (!e.detail.empty() && (e.detail.back() == '\n' || e.detail.back() == '\r')) e.detail.pop_back();
        if (e.file.empty()) {
            SourceLocation loc;
            if (ParseCompilerLocation(e.text, loc) || (!e.detail.empty() && ParseStackLocation(e.detail, loc))) {
                e.file = loc.file; e.line = loc.line; e.column = loc.column;
            }
        }
    }

    void ConsoleModel::Add(LogEntry entry) {
        Enrich(entry);
        std::lock_guard<std::mutex> lock(m_pendingMutex);
        if (m_pending.size() >= kMaxPending) { ++m_droppedPending; return; }
        m_pending.push_back(std::move(entry));
    }

    std::string ConsoleModel::LogLine(const ConsoleRow& row) const {
        return Log::FormatLine(row.entry);
    }

    void ConsoleModel::Push(ConsoleRow row) {
        row.id = m_nextId++;
        (row.entry.level == LogLevel::Error ? m_counts.errors : row.entry.level == LogLevel::Warn ? m_counts.warnings : m_counts.messages) += row.count;
        m_rows.push_back(std::move(row));
        while (m_rows.size() > m_maxRows) {
            const ConsoleRow& old = m_rows.front();
            (old.entry.level == LogLevel::Error ? m_counts.errors : old.entry.level == LogLevel::Warn ? m_counts.warnings : m_counts.messages) -= old.count;
            m_rows.pop_front();
        }
    }

    void ConsoleModel::Flush(double now) {
        std::vector<LogEntry> batch;
        size_t dropped = 0;
        {
            std::lock_guard<std::mutex> lock(m_pendingMutex);
            batch.swap(m_pending);
            dropped = m_droppedPending;
            m_droppedPending = 0;
        }
        if (batch.empty() && dropped == 0) { if (m_sessionLog) m_sessionLog->Flush(); return; }

        std::lock_guard<std::mutex> lock(m_mutex);
        int accepted = 0;
        size_t hidden = dropped;
        for (LogEntry& e : batch) {
            const bool isError = e.level == LogLevel::Error;
            if (accepted >= kMaxPerFrame && !(isError && accepted < kMaxPerFrame * 2)) { ++hidden; continue; }
            ++accepted;
            if (isError) ++m_errorSerial;

            bool merged = false;
            if (collapse) {
                // a repeat of the last row, or of one of the few rows written during the last second (two scripts that
                // print every frame take turns), only raises its counter
                for (size_t back = 0; back < m_rows.size() && back < 8; ++back) {
                    ConsoleRow& old = m_rows[m_rows.size() - 1 - back];
                    if (old.flood || old.entry.level != e.level || old.entry.source != e.source || old.entry.text != e.text ||
                        old.entry.file != e.file || old.entry.line != e.line || old.entry.objectGuid != e.objectGuid) continue;
                    if (back > 0 && now - old.lastSeen > 1.0) continue;
                    ++old.count;
                    (old.entry.level == LogLevel::Error ? m_counts.errors : old.entry.level == LogLevel::Warn ? m_counts.warnings : m_counts.messages) += 1;
                    old.entry.clock = e.clock;
                    old.lastSeen = now;
                    merged = true;
                    if (m_sessionLog && (old.count == 10 || old.count == 100 || old.count == 1000 || old.count % 10000 == 0))
                        m_sessionLog->Append("[" + e.clock + "] (the line above repeated " + std::to_string(old.count) + " times so far)");
                    break;
                }
            }
            if (merged) continue;

            ConsoleRow row;
            row.entry = std::move(e);
            row.lastSeen = now;
            if (m_sessionLog) m_sessionLog->Append(LogLine(row));
            Push(std::move(row));
        }

        if (hidden > 0) {
            if (!m_rows.empty() && m_rows.back().flood) {
                ConsoleRow& row = m_rows.back();
                row.hidden += static_cast<int>(hidden);
                row.entry.text = std::to_string(row.hidden) + " more messages hidden (too many per frame)";
            }
            else {
                ConsoleRow row;
                row.flood = true;
                row.hidden = static_cast<int>(hidden);
                row.entry.level = LogLevel::Warn;
                row.entry.source = "console";
                row.entry.clock = Log::Clock();
                row.entry.text = std::to_string(hidden) + " more messages hidden (too many per frame)";
                row.lastSeen = now;
                if (m_sessionLog) m_sessionLog->Append(LogLine(row));
                Push(std::move(row));
            }
        }
        if (m_sessionLog) m_sessionLog->Flush();
    }

    void ConsoleModel::Clear() {
        { std::lock_guard<std::mutex> lock(m_pendingMutex); m_pending.clear(); m_droppedPending = 0; }
        std::lock_guard<std::mutex> lock(m_mutex);
        m_rows.clear();
        m_counts = ConsoleCounts{};
    }

    ConsoleCounts ConsoleModel::Counts() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        ConsoleCounts c = m_counts;
        if (hideEngineMessages)
            for (const ConsoleRow& r : m_rows) if (IsEngineMessage(r.entry)) c.messages -= r.count;
        return c;
    }
    size_t ConsoleModel::Size() const { std::lock_guard<std::mutex> lock(m_mutex); return m_rows.size(); }
    uint64_t ConsoleModel::ErrorSerial() const { std::lock_guard<std::mutex> lock(m_mutex); return m_errorSerial; }

    std::vector<std::string> ConsoleModel::Sources() const {
        std::set<std::string> set;
        { std::lock_guard<std::mutex> lock(m_mutex); for (const ConsoleRow& r : m_rows) set.insert(r.entry.source); }
        return { set.begin(), set.end() };
    }

    bool ConsoleModel::Latest(LogLevel& level, std::string& text) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto it = m_rows.rbegin(); it != m_rows.rend(); ++it) {
            if (hideEngineMessages && IsEngineMessage(it->entry)) continue;   // the status bar shows the latest thing about the game
            level = it->entry.level;
            text = it->entry.text;
            return true;
        }
        return false;
    }

    void ConsoleModel::Visit(const std::function<void(const ConsoleRow&)>& each) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const ConsoleRow& r : m_rows) each(r);
    }

    bool ConsoleModel::Find(uint64_t id, ConsoleRow& out) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const ConsoleRow& r : m_rows) if (r.id == id) { out = r; return true; }
        return false;
    }

    bool ConsoleModel::IsEngineMessage(const LogEntry& e) {
        if (e.level != LogLevel::Info) return false;
        static const char* const sources[] = { "engine", "rhi", "font", "audio", "scripting", "build", "editor", "console", "asset", "assets", "window", "input", "physics" };
        for (const char* s : sources) if (e.source == s) return true;
        // the script host reports through Print, so the game's own "script" source is told apart by the message
        return e.source == "script" && e.text.rfind("Scripts loaded:", 0) == 0;
    }

    bool ConsoleModel::Matches(const ConsoleRow& row, const ConsoleFilter& f) {
        const LogLevel l = row.entry.level;
        if (!f.engineMessages && IsEngineMessage(row.entry)) return false;
        if ((l == LogLevel::Info && !f.info) || (l == LogLevel::Warn && !f.warn) || (l == LogLevel::Error && !f.error)) return false;
        if (f.hiddenSources.count(row.entry.source)) return false;
        if (!f.search.empty()) {
            const std::string hay = Lower(row.entry.source + " " + row.entry.text + " " + row.entry.detail + " " + row.entry.file);
            if (hay.find(Lower(f.search)) == std::string::npos) return false;
        }
        return true;
    }

    std::string ConsoleModel::FormatRow(const ConsoleRow& row, bool withTime, bool withDetail) {
        std::string s;
        if (withTime) s += row.entry.clock + "  ";
        s += LevelWord(row.entry.level);
        s += "  [" + row.entry.source + "]  " + row.entry.text;
        if (row.count > 1) s += "  (x" + std::to_string(row.count) + ")";
        if (!row.entry.file.empty()) s += "  @ " + row.entry.file + (row.entry.line ? ":" + std::to_string(row.entry.line) : "");
        if (!row.entry.objectName.empty()) s += "  object: " + row.entry.objectName;
        if (withDetail && !row.entry.detail.empty()) s += "\n" + row.entry.detail;
        return s;
    }

    std::string ConsoleModel::BugReport(const std::string& note, size_t maxEntries) const {
        std::vector<ConsoleRow> picked;
        ConsoleCounts counts;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            counts = m_counts;
            for (auto it = m_rows.rbegin(); it != m_rows.rend() && picked.size() < maxEntries; ++it)
                if (it->entry.level != LogLevel::Info) picked.push_back(*it);
        }
        std::reverse(picked.begin(), picked.end());
        std::string s = "SAGE bug report\n";
        if (!note.empty()) s += "Step / what I was doing: " + note + "\n";
        s += "Console: " + std::to_string(counts.errors) + " errors, " + std::to_string(counts.warnings) + " warnings, " +
             std::to_string(counts.messages) + " messages\n";
        if (m_sessionLog && !m_sessionLog->Path().empty()) s += "Full log file: " + m_sessionLog->Path().string() + "\n";
        s += picked.empty() ? "(no errors or warnings)\n" : "\nRecent errors and warnings:\n";
        for (const ConsoleRow& r : picked) s += FormatRow(r, true, true) + "\n";
        return s;
    }

    bool ConsoleModel::OpenSessionLog(const std::filesystem::path& folder) {
        auto log = std::make_unique<SessionLog>();
        if (!log->Open(folder)) return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const ConsoleRow& r : m_rows) log->Append(LogLine(r));   // what was logged before the file existed
        log->Flush();
        m_sessionLog = std::move(log);
        return true;
    }

} // namespace Sage
