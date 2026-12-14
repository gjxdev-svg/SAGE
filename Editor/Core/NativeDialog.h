#pragma once
// The system file / folder dialogs (SDL), used by the editor and the Hub.
//
// SDL shows these dialogs on another thread and calls back when the user is done. Two things made the old per-panel code
// unreliable on Windows:
//   * the picker stayed "busy" until SDL called back, so a dialog that closed without calling back (or a start folder that
//     could not be opened) left Browse dead until the program was restarted. A new request now always goes through; an
//     older dialog that answers late cannot disturb it (each request has its own state).
//   * the start folder was whatever string the panel had, so a folder that no longer exists opened "somewhere": usually
//     Downloads. Now the start is the panel's folder if it exists, else the folder of the last successful pick (kept
//     between runs in the per-user folder), else the system default.
// SDL does not say where a dialog was when it was cancelled, so only a finished pick is remembered.

#include <SDL3/SDL.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>

namespace Sage::NativeDialog {

namespace fs = std::filesystem;

inline fs::path LastFolderFile() {
    fs::path file;
    if (char* pref = SDL_GetPrefPath("Rogueflame", "SAGE")) { file = fs::path(reinterpret_cast<const char8_t*>(pref)) / "last_dialog_folder.txt"; SDL_free(pref); }
    return file;
}

inline std::mutex& LastFolderMutex() { static std::mutex m; return m; }

inline std::string LastFolder() {
    std::lock_guard<std::mutex> lock(LastFolderMutex());
    const fs::path file = LastFolderFile();
    if (file.empty()) return {};
    std::ifstream in(file, std::ios::binary);
    std::string line;
    if (!in || !std::getline(in, line)) return {};
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    std::error_code ec;
    return (!line.empty() && fs::is_directory(fs::path(reinterpret_cast<const char8_t*>(line.c_str())), ec)) ? line : std::string();
}

// A finished pick: a folder is remembered as itself, a file as the folder it is in.
inline void RememberPick(const std::string& picked, bool folder) {
    if (picked.empty()) return;
    std::error_code ec;
    fs::path p(reinterpret_cast<const char8_t*>(picked.c_str()));
    if (!folder) p = p.parent_path();
    if (p.empty() || !fs::is_directory(p, ec)) return;
    std::lock_guard<std::mutex> lock(LastFolderMutex());
    const fs::path file = LastFolderFile();
    if (file.empty()) return;
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    const std::u8string u8 = p.u8string();
    out.write(reinterpret_cast<const char*>(u8.data()), static_cast<std::streamsize>(u8.size()));
    out << '\n';
}

// Where a dialog should open: 'preferred' (a folder, or a file whose folder is used) if it exists, else the last pick.
inline std::string StartFolder(const std::string& preferred) {
    std::error_code ec;
    if (!preferred.empty()) {
        fs::path p(reinterpret_cast<const char8_t*>(preferred.c_str()));
        if (fs::is_directory(p, ec)) return preferred;
        if (!p.parent_path().empty() && fs::is_directory(p.parent_path(), ec)) {
            const std::u8string u8 = p.parent_path().u8string();
            return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
        }
    }
    return LastFolder();
}

// One picker: Show...() starts a dialog, Take() hands over the chosen path once, on the frame after the user picked.
class Picker {
public:
    void ShowFolder(SDL_Window* window, const std::string& preferredStart) { Show(window, preferredStart, true, nullptr, 0); }
    // 'filters' must stay valid for the life of the program (a static array)
    void ShowFile(SDL_Window* window, const std::string& preferredStart, const SDL_DialogFileFilter* filters = nullptr, int filterCount = 0) {
        Show(window, preferredStart, false, filters, filterCount);
    }
    bool Take(std::string& out) {
        std::lock_guard<std::mutex> lock(m_state->mutex);
        if (!m_state->ready) return false;
        m_state->ready = false;
        out = m_state->path;
        return true;
    }

private:
    struct State {
        std::mutex  mutex;
        std::string path;
        std::string start;   // SDL may read it while the dialog is open: it lives as long as the request
        bool        folder = false;
        bool        ready = false;
    };
    using Request = std::shared_ptr<State>;

    static void Callback(void* user, const char* const* list, int) {
        std::unique_ptr<Request> request(static_cast<Request*>(user));   // this request's own handle: freed here, whatever happened
        State& s = **request;
        if (list && list[0]) {
            RememberPick(list[0], s.folder);
            std::lock_guard<std::mutex> lock(s.mutex);
            s.path = list[0];
            s.ready = true;
        }
    }

    void Show(SDL_Window* window, const std::string& preferredStart, bool folder, const SDL_DialogFileFilter* filters, int filterCount) {
        // a second click within a moment is the same click; after that a new dialog is always allowed
        const auto now = std::chrono::steady_clock::now();
        if (now - m_lastShown < std::chrono::milliseconds(400)) return;
        m_lastShown = now;
        auto state = std::make_shared<State>();
        state->folder = folder;
        state->start = StartFolder(preferredStart);
        // results go to the picker's current state; a dialog that answers late writes into its own, discarded one
        m_state = state;
        auto* request = new Request(state);
        const char* start = state->start.empty() ? nullptr : state->start.c_str();
        if (folder) SDL_ShowOpenFolderDialog(&Picker::Callback, request, window, start, false);
        else        SDL_ShowOpenFileDialog(&Picker::Callback, request, window, filters, filterCount, start, false);
    }

    std::shared_ptr<State> m_state = std::make_shared<State>();
    std::chrono::steady_clock::time_point m_lastShown{};
};

} // namespace Sage::NativeDialog
