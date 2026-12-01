// Put this file in Editor/UI/ConsolePanel.cpp
#include "UI/ConsolePanel.h"

#include "imgui.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <vector>

namespace Sage {

    namespace {

        constexpr size_t kMaxEntries = 2000;

        // SDL_Log can be called before the Console exists and from any thread.
        struct Capture {
            std::mutex                                      mutex;
            bool                                            installed = false;
            SDL_LogOutputFunction                           previous = nullptr;
            void*                                           previousData = nullptr;
            ConsoleLog*                                     console = nullptr;
            std::vector<std::pair<LogLevel, std::string>>   early;
        };
        Capture& TheCapture() { static Capture c; return c; }

        double Seconds() {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        std::string Clock() {
            const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
            std::tm tm{};
#if defined(_WIN32)
            localtime_s(&tm, &now);
#else
            localtime_r(&now, &tm);
#endif
            char text[16];
            std::snprintf(text, sizeof(text), "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
            return text;
        }

        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        // The engine writes most things with plain SDL_Log, errors included, so the words decide too.
        LogLevel LevelOfSdlMessage(SDL_LogPriority priority, const char* message) {
            if (priority >= SDL_LOG_PRIORITY_ERROR) return LogLevel::Error;
            if (priority == SDL_LOG_PRIORITY_WARN) return LogLevel::Warn;
            const std::string text = Lower(message);
            auto has = [&](const char* word) { return text.find(word) != std::string::npos; };
            if (has("warning") || has("ignored") || has("disabled") || has("skipped") || has("requested but")) return LogLevel::Warn;
            if (has("failed") || has("error") || has("could not") || has("cannot") || has("invalid") || has("not available"))
                return LogLevel::Error;
            return LogLevel::Info;
        }

        void SDLCALL OnSdlMessage(void*, int category, SDL_LogPriority priority, const char* message) {
            Capture& capture = TheCapture();
            if (capture.previous) capture.previous(capture.previousData, category, priority, message);   // the terminal, as before
            const LogLevel level = LevelOfSdlMessage(priority, message);
            std::lock_guard<std::mutex> lock(capture.mutex);
            if (capture.console) capture.console->Add(level, message);
            else if (capture.early.size() < 500) capture.early.emplace_back(level, message);
        }

        ImU32 LevelColor(LogLevel level) {
            if (level == LogLevel::Error) return IM_COL32(255, 108, 96, 255);
            if (level == LogLevel::Warn)  return IM_COL32(255, 207, 74, 255);
            return IM_COL32(172, 176, 184, 255);
        }

    } // namespace

    void ConsoleLog::CaptureEngineMessages() {
        Capture& capture = TheCapture();
        if (capture.installed) return;
        capture.installed = true;
        SDL_GetLogOutputFunction(&capture.previous, &capture.previousData);
        SDL_SetLogOutputFunction(OnSdlMessage, nullptr);
    }

    ConsoleLog::ConsoleLog() {
        CaptureEngineMessages();
        Capture& capture = TheCapture();
        std::lock_guard<std::mutex> lock(capture.mutex);
        capture.console = this;
        for (const auto& [level, text] : capture.early) Add(level, text);
        capture.early.clear();
    }

    ConsoleLog::~ConsoleLog() {
        Capture& capture = TheCapture();
        std::lock_guard<std::mutex> lock(capture.mutex);
        if (capture.console == this) capture.console = nullptr;
    }

    void ConsoleLog::Add(LogLevel level, const std::string& line) {
        Entry entry;
        entry.level = level;
        size_t at = 0;
        // "[12:34:56.789] [WARN ] text" as written by Sage::Log
        if (line.size() > 15 && line[0] == '[' && line[3] == ':' && line[6] == ':') {
            const size_t close = line.find("] [");
            const size_t second = close == std::string::npos ? close : line.find("] ", close + 3);
            if (second != std::string::npos) {
                entry.time = line.substr(1, 8);
                at = second + 2;
            }
        }
        if (entry.time.empty()) entry.time = Clock();
        entry.source = "engine";
        for (const char* source : { "script", "build" }) {
            const std::string tag = std::string("[") + source + "] ";
            if (line.compare(at, tag.size(), tag) == 0) {
                entry.source = source;
                at += tag.size();
                break;
            }
        }
        entry.text = line.substr(at);
        while (!entry.text.empty() && (entry.text.back() == '\n' || entry.text.back() == '\r')) entry.text.pop_back();
        entry.lastSeen = Seconds();

        std::lock_guard<std::mutex> lock(m_mutex);
        // A repeat of the last line, or of one of the few lines printed during the last second (two scripts printing every
        // frame take turns), only raises its counter.
        for (size_t back = 0; back < m_entries.size() && back < 8; ++back) {
            Entry& old = m_entries[m_entries.size() - 1 - back];
            if (old.level != entry.level || old.source != entry.source || old.text != entry.text) continue;
            if (back > 0 && entry.lastSeen - old.lastSeen > 1.0) continue;
            ++old.count;
            old.time = entry.time;
            old.lastSeen = entry.lastSeen;
            return;
        }
        m_entries.push_back(std::move(entry));
        while (m_entries.size() > kMaxEntries) m_entries.pop_front();
    }

    void ConsoleLog::Clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_entries.clear();
    }

    void ConsoleLog::Draw() {
        // Nothing in here may log: m_mutex is held while the lines are drawn.
        int errors = 0, warnings = 0, messages = 0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (const Entry& e : m_entries) (e.level == LogLevel::Error ? errors : e.level == LogLevel::Warn ? warnings : messages) += e.count;
        }

        if (ImGui::Button("Clear")) Clear();
        auto toggle = [](const char* name, int count, LogLevel level, bool& on) {
            char label[64];
            std::snprintf(label, sizeof(label), "%s %d###%s", name, count, name);
            const ImVec4 color = ImGui::ColorConvertU32ToFloat4(LevelColor(level));
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, on ? color : ImVec4(color.x, color.y, color.z, 0.35f));
            ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(color.x, color.y, color.z, 0.16f) : ImVec4(1, 1, 1, 0.03f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color.x, color.y, color.z, 0.28f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(color.x, color.y, color.z, 0.40f));
            if (ImGui::Button(label)) on = !on;
            ImGui::PopStyleColor(4);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s %s", on ? "Hide" : "Show", name);
        };
        toggle("Errors", errors, LogLevel::Error, m_showError);
        toggle("Warnings", warnings, LogLevel::Warn, m_showWarn);
        toggle("Messages", messages, LogLevel::Info, m_showInfo);
        ImGui::SameLine();
        ImGui::Checkbox("Auto-scroll", &m_autoScroll);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(std::max(80.0f, std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 18.0f)));
        ImGui::InputTextWithHint("##consolefilter", "Search", m_filter, sizeof(m_filter));
        ImGui::Separator();

        const std::string needle = Lower(m_filter);
        if (ImGui::BeginChild("log")) {
            const bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f;
            std::string copy;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                ImDrawList* draw = ImGui::GetWindowDrawList();
                const float lineHeight = ImGui::GetTextLineHeight();
                const float unit = ImGui::CalcTextSize("0").x;
                const float timeAt = unit * 1.6f, sourceAt = timeAt + unit * 10.0f, textAt = sourceAt + unit * 8.0f;
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 1.0f));
                int id = 0;
                for (const Entry& e : m_entries) {
                    ++id;
                    if (e.level == LogLevel::Info && !m_showInfo) continue;
                    if (e.level == LogLevel::Warn && !m_showWarn) continue;
                    if (e.level == LogLevel::Error && !m_showError) continue;
                    if (!needle.empty() && Lower(e.source + " " + e.text).find(needle) == std::string::npos) continue;

                    char count[24] = "";
                    if (e.count > 1) std::snprintf(count, sizeof(count), "x%d", e.count);
                    const float countWidth = count[0] ? ImGui::CalcTextSize(count).x + unit * 2.0f : 0.0f;
                    // long messages wrap, so the whole text of an error can be read without scrolling sideways
                    const float width = std::max(ImGui::GetContentRegionAvail().x, textAt + unit * 30.0f);
                    const float wrap = width - textAt - countWidth - unit;
                    const float height = ImGui::CalcTextSize(e.text.c_str(), nullptr, false, wrap).y + 4.0f;

                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    ImGui::PushID(id);
                    ImGui::InvisibleButton("##row", ImVec2(width, height));
                    if (ImGui::IsItemVisible()) {
                        const ImVec2 q(p.x + width, p.y + height);
                        if (e.level == LogLevel::Error) draw->AddRectFilled(p, q, IM_COL32(255, 80, 70, 30));
                        if (e.level == LogLevel::Warn)  draw->AddRectFilled(p, q, IM_COL32(255, 200, 60, 18));
                        if (ImGui::IsItemHovered())     draw->AddRectFilled(p, q, IM_COL32(255, 255, 255, 14));
                        draw->AddRectFilled(p, ImVec2(p.x + 3.0f, q.y), LevelColor(e.level));
                        const float y = p.y + 2.0f;
                        draw->AddText(ImVec2(p.x + timeAt, y), IM_COL32(112, 116, 126, 255), e.time.c_str());
                        draw->AddText(ImVec2(p.x + sourceAt, y), IM_COL32(130, 136, 150, 255), e.source.c_str());
                        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + textAt, y), LevelColor(e.level),
                                      e.text.c_str(), nullptr, wrap);
                        if (count[0]) {
                            const ImVec2 size = ImGui::CalcTextSize(count);
                            const ImVec2 a(q.x - size.x - unit * 1.4f, p.y + 1.0f);
                            draw->AddRectFilled(a, ImVec2(q.x - unit * 0.3f, p.y + lineHeight + 3.0f), IM_COL32(62, 66, 78, 255), 6.0f);
                            draw->AddText(ImVec2(a.x + unit * 0.55f, y), IM_COL32(235, 235, 240, 255), count);
                        }
                    }
                    if (ImGui::BeginPopupContextItem("##copy")) {
                        if (ImGui::MenuItem("Copy message")) copy = e.text;
                        if (ImGui::MenuItem("Copy all")) {
                            for (const Entry& each : m_entries) copy += each.time + "  " + each.source + "  " + each.text + "\n";
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
                ImGui::PopStyleVar();
            }
            if (!copy.empty()) ImGui::SetClipboardText(copy.c_str());
            if (m_autoScroll && atBottom) ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

} // namespace Sage
