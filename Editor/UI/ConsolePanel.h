#pragma once

// Put this file in Editor/UI/ConsolePanel.h
//
// The Console panel: the one place that shows everything the engine has to say. Scripts (Print, PrintWarning,
// PrintError, Console.WriteLine, script crashes), C# build output, and the engine's own messages (SAGE_LOG_* and SDL_Log).
//   red = error: something is broken and needs fixing     yellow = warning: worth a look     gray = message
// A message that keeps repeating stays on one row with a counter. Click a row to select it (Ctrl+click for several,
// Shift+click for a range); double-click it (or click the place shown on the right) to jump to the code line, object or asset it is about.
// The data and the protection against floods live in Core/ConsoleModel (tested); this file is only the window.

#include "Core/ConsoleModel.h"
#include "Core/Log.h"

#include <filesystem>
#include <functional>
#include <set>
#include <string>

namespace Sage {

    class ConsoleLog {
    public:
        ConsoleLog();
        ~ConsoleLog();
        ConsoleLog(const ConsoleLog&) = delete;
        ConsoleLog& operator=(const ConsoleLog&) = delete;

        // Starts collecting the engine's SDL_Log messages. Call early in main(): what is logged before the Console
        // exists is kept and shown once it does.
        static void CaptureEngineMessages();

        // `line` is a Log line ("[time] [LEVEL] [source] text") or plain text ("[script] text", "Scripts: text").
        void Add(LogLevel level, const std::string& line);
        void Add(LogEntry entry);          // thread-safe, cheap
        void Clear();

        // Once per frame (even when the panel is closed): turns queued messages into rows, writes the log file.
        void Update();
        void Draw();

        // Folder for the session log file and the saved console settings (Logs/ next to the Assets folder).
        void SetStorageFolder(const std::filesystem::path& folder);

        ConsoleCounts Counts() const { return m_model.Counts(); }
        bool          Latest(LogLevel& level, std::string& text) const { return m_model.Latest(level, text); }

        // True once for every new error while "Pause on Error" is on (the game pauses itself when it sees this).
        bool TakePauseRequest();
        // The Play button was pressed: clears the console when "Clear on Play" is on.
        void OnPlayStarted();

        // Double-click on a row or click on its place. Fill in what you can open: a file (relative to Scripts/GameScripts or
        // absolute) at a line, an object by Guid text, an asset by name.
        std::function<void(const std::string& file, int line)>      onOpenFile;
        std::function<void(const std::string& objectGuid)>          onSelectObject;
        std::function<void(const std::string& assetName)>           onSelectAsset;
        // Free text for "Copy for bug report" (the JOB id and test step the user is on).
        std::string bugReportNote;

    private:
        void Activate(const ConsoleRow& row);
        void SaveSettings() const;
        void LoadSettings();

        ConsoleModel          m_model;
        ConsoleFilter         m_filter;
        char                  m_search[96] = {};
        bool                  m_autoScroll = true;
        bool                  m_timestamps = true;
        bool                  m_clearOnPlay = false;
        bool                  m_pauseOnError = false;
        std::set<uint64_t>    m_selected;
        uint64_t              m_anchor = 0;
        uint64_t              m_lastErrorSerial = 0;
        bool                  m_settingsDirty = false;
        std::filesystem::path m_storage;
        char                  m_note[160] = {};
    };

} // namespace Sage