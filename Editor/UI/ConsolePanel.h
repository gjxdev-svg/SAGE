#pragma once

// Put this file in Editor/UI/ConsolePanel.h
//
// The Console panel. It shows everything: what scripts print (Print, PrintWarning, PrintError, Console.WriteLine),
// script crashes, C# build output and the engine's own messages (SAGE_LOG_* and SDL_Log).
//   red    = error: something is broken and needs fixing
//   yellow = warning: worth a look
//   gray   = message: nothing to do
// A message that keeps repeating (for example from Update) stays on one line with a counter.

#include "Core/Log.h"

#include <deque>
#include <mutex>
#include <string>

namespace Sage {

    // Thread-safe: Add() may be called from any thread.
    class ConsoleLog {
    public:
        ConsoleLog();
        ~ConsoleLog();
        ConsoleLog(const ConsoleLog&) = delete;
        ConsoleLog& operator=(const ConsoleLog&) = delete;

        // Starts collecting the engine's SDL_Log messages. Call early in main(): what is logged before the Console
        // exists is kept and shown once it does.
        static void CaptureEngineMessages();

        // `line` is a Log line ("[time] [LEVEL] [source] text") or plain text. "[script]" and "[build]" name the source.
        void Add(LogLevel level, const std::string& line);
        void Clear();
        void Draw();

    private:
        struct Entry {
            LogLevel    level = LogLevel::Info;
            std::string time, source, text;
            int         count = 1;        // how often it was logged in a row
            double      lastSeen = 0.0;   // seconds
        };

        std::mutex        m_mutex;
        std::deque<Entry> m_entries;
        bool              m_showInfo = true, m_showWarn = true, m_showError = true;
        bool              m_autoScroll = true;
        char              m_filter[96] = {};
    };

} // namespace Sage
