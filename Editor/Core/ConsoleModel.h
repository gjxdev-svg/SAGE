#pragma once

// Put this file in Editor/Core/ConsoleModel.h
//
// The data behind the Console panel. No ImGui here, so the unit tests can run it.
//
//   Add()    any thread, very cheap: the message waits in a queue.
//   Flush()  once per frame on the main thread: queued messages become rows. This is where the protection lives:
//              - at most kMaxPerFrame messages per frame (errors always get through), the rest become one
//                "N more messages hidden" row;
//              - identical messages in a row are collapsed into one row with a counter (when Collapse is on);
//              - at most `maxRows` rows are stored, the oldest go first.
//            Rows are also written to the session log file.
//   Counts() errors / warnings / messages in the stored rows (what the status bar shows).

#include "Core/Log.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include <deque>
#include <filesystem>
#include <fstream>

namespace Sage {

struct SourceLocation {
    std::string file;
    int line = 0, column = 0;
};

// "Player.cs(3,7): error CS0103: ..."  (MSBuild)  ->  file "Player.cs", line 3, column 7
bool ParseCompilerLocation(const std::string& text, SourceLocation& out);
// "   at Player.Update() in C:\x\Player.cs:line 12"  (.NET stack trace)  ->  the first frame that has a file
bool ParseStackLocation(const std::string& detail, SourceLocation& out);

struct ConsoleRow {
    LogEntry    entry;
    int         count = 1;        // how often it was logged in a row
    int         hidden = 0;       // flood rows only: how many messages were dropped
    bool        flood = false;
    uint64_t    id = 0;           // unique, never reused (selection uses it)
    double      lastSeen = 0.0;   // seconds, steady clock
    bool        HasLocation() const { return !entry.file.empty() || !entry.objectGuid.empty() || !entry.assetName.empty(); }
};

struct ConsoleFilter {
    bool                  info = true, warn = true, error = true;
    // The engine's own startup and housekeeping messages (renderer, audio, script host, build progress). Warnings and errors
    // are always shown; the Console panel turns this off by default so the log is about the game.
    bool                  engineMessages = true;
    std::set<std::string> hiddenSources;
    std::string           search;       // case-insensitive, matches source + text + detail
};

struct ConsoleCounts { int errors = 0, warnings = 0, messages = 0; };

// One small log file per editor session: <folder>/sage-YYYYMMDD-HHMMSS.log. The newest `keep` files stay. A file that
// grows past `maxBytes` is moved to <name>.old (replacing an older .old) and a fresh one is started.
class SessionLog {
public:
    bool Open(const std::filesystem::path& folder, int keep = 5, size_t maxBytes = 1024 * 1024);
    void Append(const std::string& text);   // buffered
    void Flush();
    const std::filesystem::path& Path() const { return m_path; }
    bool IsOpen() const { return m_open; }
private:
    void Rotate();
    std::filesystem::path m_path;
    std::ofstream         m_file;
    size_t                m_bytes = 0, m_maxBytes = 0;
    bool                  m_open = false;
};

class ConsoleModel {
public:
    static constexpr int kMaxPerFrame = 400;
    static constexpr size_t kMaxPending = 20000;

    explicit ConsoleModel(size_t maxRows = 5000) : m_maxRows(maxRows) {}

    void Add(LogEntry entry);                // any thread
    void Flush(double nowSeconds);           // main thread, once per frame
    void Clear();

    ConsoleCounts            Counts() const;
    // Counts() and Latest() leave out the engine's own information messages while this is set (the Console panel mirrors its checkbox here).
    std::atomic<bool>        hideEngineMessages{ false };
    std::vector<std::string> Sources() const;
    size_t                   Size() const;
    // Newest row's level / text (the status bar shows it).
    bool                     Latest(LogLevel& level, std::string& text) const;
    // Counts up by one for every error that was logged (also when it was collapsed into an older row).
    uint64_t                 ErrorSerial() const;

    // Rows are visited under the lock: the callback must not log.
    void Visit(const std::function<void(const ConsoleRow&)>& each) const;
    bool Find(uint64_t id, ConsoleRow& out) const;

    static bool        Matches(const ConsoleRow& row, const ConsoleFilter& filter);
    // An information message the engine wrote about itself (not a game script's Print).
    static bool        IsEngineMessage(const LogEntry& entry);
    static std::string FormatRow(const ConsoleRow& row, bool withTime, bool withDetail);
    // The last errors and warnings plus the counts: what the user pastes into a bug report.
    std::string        BugReport(const std::string& note, size_t maxEntries = 20) const;

    // Settings the panel exposes
    bool collapse = true;                     // applies to messages that arrive after it is changed

    // Session log file
    bool OpenSessionLog(const std::filesystem::path& folder);
    std::filesystem::path SessionLogPath() const { return m_sessionLog ? m_sessionLog->Path() : std::filesystem::path{}; }

private:
    static void Enrich(LogEntry& entry);
    void Push(ConsoleRow row);
    std::string LogLine(const ConsoleRow& row) const;

    mutable std::mutex      m_pendingMutex;
    std::vector<LogEntry>   m_pending;
    size_t                  m_droppedPending = 0;

    mutable std::mutex      m_mutex;          // rows, counts
    std::deque<ConsoleRow>  m_rows;
    ConsoleCounts           m_counts;
    uint64_t                m_nextId = 1;
    uint64_t                m_errorSerial = 0;
    size_t                  m_maxRows;
    std::unique_ptr<SessionLog> m_sessionLog;
};

} // namespace Sage
