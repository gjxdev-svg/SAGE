// Put this file in Editor/UI/ConsolePanel.cpp
#include "UI/ConsolePanel.h"

#include "imgui.h"

#include <nlohmann/json.hpp>

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <vector>

namespace Sage {

    namespace {

        // SDL_Log can be called before the Console exists and from any thread.
        struct Capture {
            std::mutex                mutex;
            bool                      installed = false;
            SDL_LogOutputFunction     previous = nullptr;
            void* previousData = nullptr;
            ConsoleLog* console = nullptr;
            std::vector<LogEntry>     early;
        };
        Capture& TheCapture() { static Capture c; return c; }

        double Seconds() {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        void SDLCALL OnSdlMessage(void*, int category, SDL_LogPriority priority, const char* message) {
            Capture& capture = TheCapture();
            if (capture.previous) capture.previous(capture.previousData, category, priority, message);   // the terminal, as before
            const LogLevel level = priority >= SDL_LOG_PRIORITY_ERROR ? LogLevel::Error
                : priority == SDL_LOG_PRIORITY_WARN ? LogLevel::Warn
                : Log::GuessLevel(message);
            LogEntry entry = Log::MakeEntry(level, message);
            std::lock_guard<std::mutex> lock(capture.mutex);
            if (capture.console) capture.console->Add(std::move(entry));
            else if (capture.early.size() < 500) capture.early.push_back(std::move(entry));
        }

        ImU32 LevelColor(LogLevel level) {
            if (level == LogLevel::Error) return IM_COL32(255, 108, 96, 255);
            if (level == LogLevel::Warn)  return IM_COL32(255, 207, 74, 255);
            return IM_COL32(172, 176, 184, 255);
        }

        std::string BaseName(const std::string& path) {
            const size_t slash = path.find_last_of("/\\");
            return slash == std::string::npos ? path : path.substr(slash + 1);
        }

        // "Player.cs:12", the object's name, or the asset's name
        std::string PlaceLabel(const LogEntry& e) {
            if (!e.file.empty()) return BaseName(e.file) + (e.line > 0 ? ":" + std::to_string(e.line) : "");
            if (!e.objectGuid.empty()) return e.objectName.empty() ? "object" : e.objectName;
            return e.assetName;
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
        m_model.hideEngineMessages = true;
        m_filter.engineMessages = false;   // the Console is about the game; the engine's startup chatter is one checkbox away
        CaptureEngineMessages();
        Capture& capture = TheCapture();
        std::lock_guard<std::mutex> lock(capture.mutex);
        capture.console = this;
        for (LogEntry& entry : capture.early) m_model.Add(std::move(entry));
        capture.early.clear();
    }

    ConsoleLog::~ConsoleLog() {
        Capture& capture = TheCapture();
        std::lock_guard<std::mutex> lock(capture.mutex);
        if (capture.console == this) capture.console = nullptr;
    }

    void ConsoleLog::Add(LogEntry entry) { m_model.Add(std::move(entry)); }

    void ConsoleLog::Add(LogLevel level, const std::string& line) {
        std::string clock;
        size_t at = 0;
        // "[12:34:56.789] [WARN ] text" as written by Sage::Log
        if (line.size() > 15 && line[0] == '[' && line[3] == ':' && line[6] == ':') {
            const size_t close = line.find("] [");
            const size_t second = close == std::string::npos ? close : line.find("] ", close + 3);
            if (second != std::string::npos) {
                clock = line.substr(1, close - 1);
                at = second + 2;
            }
        }
        LogEntry entry = Log::MakeEntry(level, line.substr(at));
        entry.clock = clock;
        m_model.Add(std::move(entry));
    }

    void ConsoleLog::Clear() { m_model.Clear(); m_selected.clear(); }

    void ConsoleLog::Update() { m_model.Flush(Seconds()); }

    bool ConsoleLog::TakePauseRequest() {
        const uint64_t serial = m_model.ErrorSerial();
        if (serial == m_lastErrorSerial) return false;
        m_lastErrorSerial = serial;
        return m_pauseOnError;
    }

    void ConsoleLog::OnPlayStarted() {
        if (m_clearOnPlay) Clear();
        m_lastErrorSerial = m_model.ErrorSerial();
    }

    // ---- settings -------------------------------------------------------------------------------------------------------
    void ConsoleLog::SetStorageFolder(const std::filesystem::path& folder) {
        m_storage = folder;
        if (!m_model.OpenSessionLog(folder))
            SAGE_LOG_WARN("[console] could not create the log file in %s", folder.string().c_str());
        LoadSettings();
    }

    void ConsoleLog::SaveSettings() const {
        if (m_storage.empty()) return;
        nlohmann::json doc;
        doc["format"] = "sage.console";
        doc["version"] = 1;
        doc["autoScroll"] = m_autoScroll;
        doc["timestamps"] = m_timestamps;
        doc["clearOnPlay"] = m_clearOnPlay;
        doc["pauseOnError"] = m_pauseOnError;
        doc["collapse"] = m_model.collapse;
        doc["showInfo"] = m_filter.info;
        doc["showWarn"] = m_filter.warn;
        doc["showError"] = m_filter.error;
        doc["showEngine"] = m_filter.engineMessages;
        doc["hiddenSources"] = std::vector<std::string>(m_filter.hiddenSources.begin(), m_filter.hiddenSources.end());
        const std::filesystem::path file = m_storage / "console_settings.json";
        const std::filesystem::path temp = m_storage / "console_settings.json.tmp";
        {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            if (!out) return;
            out << doc.dump(2);
        }
        std::error_code ec;
        std::filesystem::rename(temp, file, ec);   // temp file, then rename: a crash never leaves half a file
    }

    void ConsoleLog::LoadSettings() {
        std::ifstream in(m_storage / "console_settings.json", std::ios::binary);
        if (!in) return;
        const nlohmann::json doc = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/false);
        if (!doc.is_object() || doc.value("format", "") != "sage.console") {
            SAGE_LOG_WARN("[console] console_settings.json is not a console settings file, using defaults");
            return;
        }
        m_autoScroll = doc.value("autoScroll", m_autoScroll);
        m_timestamps = doc.value("timestamps", m_timestamps);
        m_clearOnPlay = doc.value("clearOnPlay", m_clearOnPlay);
        m_pauseOnError = doc.value("pauseOnError", m_pauseOnError);
        m_model.collapse = doc.value("collapse", m_model.collapse);
        m_filter.info = doc.value("showInfo", true);
        m_filter.warn = doc.value("showWarn", true);
        m_filter.error = doc.value("showError", true);
        m_filter.engineMessages = doc.value("showEngine", false);
        m_model.hideEngineMessages = !m_filter.engineMessages;
        m_filter.hiddenSources.clear();
        if (doc.contains("hiddenSources") && doc["hiddenSources"].is_array())
            for (const auto& s : doc["hiddenSources"]) if (s.is_string()) m_filter.hiddenSources.insert(s.get<std::string>());
    }

    // ---- acting on a row --------------------------------------------------------------------------------------------------
    void ConsoleLog::Activate(const ConsoleRow& row) {
        const LogEntry& e = row.entry;
        if (!e.objectGuid.empty() && onSelectObject) onSelectObject(e.objectGuid);
        else if (!e.file.empty() && onOpenFile) onOpenFile(e.file, e.line);
        else if (!e.assetName.empty() && onSelectAsset) onSelectAsset(e.assetName);
    }

    // ---- window -----------------------------------------------------------------------------------------------------------
    void ConsoleLog::Draw() {
        // Nothing in here may log while rows are being visited: the model's lock is held.
        const ConsoleCounts counts = m_model.Counts();
        bool changed = false;

        if (ImGui::Button("Clear")) Clear();
        auto toggle = [&](const char* name, int count, LogLevel level, bool& on) {
            char label[64];
            std::snprintf(label, sizeof(label), "%s %d###%s", name, count, name);
            const ImVec4 color = ImGui::ColorConvertU32ToFloat4(LevelColor(level));
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, on ? color : ImVec4(color.x, color.y, color.z, 0.35f));
            ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(color.x, color.y, color.z, 0.16f) : ImVec4(1, 1, 1, 0.03f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color.x, color.y, color.z, 0.28f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(color.x, color.y, color.z, 0.40f));
            if (ImGui::Button(label)) { on = !on; changed = true; }
            ImGui::PopStyleColor(4);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s %s", on ? "Hide" : "Show", name);
            };
        toggle("Errors", counts.errors, LogLevel::Error, m_filter.error);
        toggle("Warnings", counts.warnings, LogLevel::Warn, m_filter.warn);
        toggle("Messages", counts.messages, LogLevel::Info, m_filter.info);

        // Sources: untick one to hide everything from it ("engine", "script", "build", "editor" ...)
        ImGui::SameLine();
        const size_t hiddenCount = m_filter.hiddenSources.size();
        const std::string sourcesLabel = hiddenCount ? "Sources (" + std::to_string(hiddenCount) + " hidden)###sources" : "Sources###sources";
        if (ImGui::Button(sourcesLabel.c_str())) ImGui::OpenPopup("console_sources");
        if (ImGui::BeginPopup("console_sources")) {
            std::vector<std::string> sources = m_model.Sources();
            for (const std::string& hidden : m_filter.hiddenSources)
                if (std::find(sources.begin(), sources.end(), hidden) == sources.end()) sources.push_back(hidden);
            std::sort(sources.begin(), sources.end());
            for (const std::string& source : sources) {
                bool shown = !m_filter.hiddenSources.count(source);
                if (ImGui::Checkbox(source.c_str(), &shown)) {
                    if (shown) m_filter.hiddenSources.erase(source); else m_filter.hiddenSources.insert(source);
                    changed = true;
                }
            }
            if (!m_filter.hiddenSources.empty() && ImGui::Button("Show all")) { m_filter.hiddenSources.clear(); changed = true; }
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Options")) ImGui::OpenPopup("console_options");
        if (ImGui::BeginPopup("console_options")) {
            changed |= ImGui::Checkbox("Collapse repeated messages", &m_model.collapse);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Identical messages in a row share one line with a counter.\nApplies to messages that arrive after you change it.");
            changed |= ImGui::Checkbox("Show engine messages", &m_filter.engineMessages);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Startup and housekeeping lines (renderer, audio, script host, build progress).\nWarnings and errors are always shown.");
            changed |= ImGui::Checkbox("Timestamps", &m_timestamps);
            changed |= ImGui::Checkbox("Auto-scroll", &m_autoScroll);
            changed |= ImGui::Checkbox("Clear on Play", &m_clearOnPlay);
            changed |= ImGui::Checkbox("Pause on Error", &m_pauseOnError);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("While playing, the game pauses when an error is logged.");
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Copy")) ImGui::OpenPopup("console_copy");
        std::string copy;
        if (ImGui::BeginPopup("console_copy")) {
            if (ImGui::MenuItem("Copy selected", nullptr, false, !m_selected.empty())) {
                m_model.Visit([&](const ConsoleRow& r) { if (m_selected.count(r.id)) copy += ConsoleModel::FormatRow(r, true, true) + "\n"; });
            }
            if (ImGui::MenuItem("Copy all shown")) {
                m_model.Visit([&](const ConsoleRow& r) { if (ConsoleModel::Matches(r, m_filter)) copy += ConsoleModel::FormatRow(r, true, false) + "\n"; });
            }
            ImGui::Separator();
            ImGui::TextDisabled("Copy for bug report");
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
            ImGui::InputTextWithHint("##bugnote", "JOB id and test step (optional)", m_note, sizeof(m_note));
            if (ImGui::Button("Copy recent errors")) {
                copy = m_model.BugReport(m_note[0] ? m_note : bugReportNote);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::SetNextItemWidth(std::max(80.0f, std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 16.0f)));
        ImGui::InputTextWithHint("##consolefilter", "Search", m_search, sizeof(m_search));
        m_filter.search = m_search;
        ImGui::Separator();

        m_model.hideEngineMessages = !m_filter.engineMessages;
        if (changed) m_settingsDirty = true;

        // the detail pane: the full text, the stack trace and the place of the one selected row
        ConsoleRow detailRow;
        const bool showDetail = m_selected.size() == 1 && m_model.Find(*m_selected.begin(), detailRow);
        const float detailHeight = showDetail ? std::min(ImGui::GetContentRegionAvail().y * 0.45f, ImGui::GetFontSize() * 11.0f) : 0.0f;

        ConsoleRow toActivate;
        bool activate = false;
        uint64_t shiftClicked = 0;
        std::vector<uint64_t> visibleIds;

        if (ImGui::BeginChild("log", ImVec2(0.0f, showDetail ? -(detailHeight + ImGui::GetStyle().ItemSpacing.y) : 0.0f))) {
            const bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f;
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const float lineHeight = ImGui::GetTextLineHeight();
            const float unit = ImGui::CalcTextSize("0").x;
            // columns: [bar] time  source  message. The source column fits the longest source name, so nothing runs into the text.
            float sourceWidth = unit * 6.0f;
            for (const std::string& source : m_model.Sources()) sourceWidth = std::max(sourceWidth, ImGui::CalcTextSize(source.c_str()).x);
            const float rowPad = std::max(3.0f, lineHeight * 0.22f);
            const float timeAt = unit * 2.4f;
            const float sourceAt = timeAt + (m_timestamps ? ImGui::CalcTextSize("00:00:00").x + unit * 2.0f : 0.0f);
            const float textAt = sourceAt + sourceWidth + unit * 2.0f;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 2.0f));
            const ImGuiIO& io = ImGui::GetIO();

            m_model.Visit([&](const ConsoleRow& row) {
                if (!ConsoleModel::Matches(row, m_filter)) return;
                const LogEntry& e = row.entry;
                visibleIds.push_back(row.id);

                char count[24] = "";
                if (row.count > 1) std::snprintf(count, sizeof(count), "x%d", row.count);
                const float countWidth = count[0] ? ImGui::CalcTextSize(count).x + unit * 2.0f : 0.0f;
                const std::string place = PlaceLabel(e);
                const float placeWidth = place.empty() ? 0.0f : ImGui::CalcTextSize(place.c_str()).x + unit * 2.0f;
                const float width = std::max(ImGui::GetContentRegionAvail().x, textAt + unit * 30.0f);
                const float wrap = width - textAt - countWidth - placeWidth - unit;
                // long messages wrap, so the whole text of an error can be read without scrolling sideways
                const float height = ImGui::CalcTextSize(e.text.c_str(), nullptr, false, wrap).y + rowPad * 2.0f;

                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::PushID(static_cast<int>(row.id & 0x7fffffff));
                ImGui::InvisibleButton("##row", ImVec2(width, height));
                const bool hovered = ImGui::IsItemHovered();
                const ImVec2 q(p.x + width, p.y + height);
                const ImVec2 placeA(q.x - countWidth - placeWidth, p.y), placeB(q.x - countWidth, q.y);
                const bool onPlace = placeWidth > 0.0f && ImGui::IsMouseHoveringRect(placeA, placeB);

                if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    const bool isRight = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
                    if (isRight && m_selected.count(row.id)) {
                        // keep the selection the menu will act on
                    }
                    else if (io.KeyShift && m_anchor) shiftClicked = row.id;
                    else if (io.KeyCtrl) { if (!m_selected.erase(row.id)) m_selected.insert(row.id); m_anchor = row.id; }
                    else { m_selected = { row.id }; m_anchor = row.id; }
                    if (onPlace && !isRight && !io.KeyCtrl && !io.KeyShift && row.HasLocation()) { toActivate = row; activate = true; }
                }
                if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && row.HasLocation()) { toActivate = row; activate = true; }

                if (ImGui::IsItemVisible()) {
                    if (e.level == LogLevel::Error) draw->AddRectFilled(p, q, IM_COL32(255, 80, 70, 30));
                    if (e.level == LogLevel::Warn)  draw->AddRectFilled(p, q, IM_COL32(255, 200, 60, 18));
                    if (m_selected.count(row.id))   draw->AddRectFilled(p, q, IM_COL32(70, 120, 220, 70));
                    else if (hovered)               draw->AddRectFilled(p, q, IM_COL32(255, 255, 255, 14));
                    draw->AddRectFilled(p, ImVec2(p.x + 3.0f, q.y), LevelColor(e.level));
                    const float y = p.y + rowPad;
                    if (m_timestamps) draw->AddText(ImVec2(p.x + timeAt, y), IM_COL32(112, 116, 126, 255), e.clock.substr(0, 8).c_str());
                    draw->AddText(ImVec2(p.x + sourceAt, y), IM_COL32(130, 136, 150, 255), e.source.c_str());
                    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + textAt, y), LevelColor(e.level),
                        e.text.c_str(), nullptr, wrap);
                    if (placeWidth > 0.0f) {
                        const ImU32 link = onPlace ? IM_COL32(150, 195, 255, 255) : IM_COL32(104, 150, 220, 255);
                        const ImVec2 at(placeA.x + unit * 0.5f, y);
                        draw->AddText(at, link, place.c_str());
                        if (onPlace) draw->AddLine(ImVec2(at.x, at.y + lineHeight), ImVec2(at.x + placeWidth - unit * 2.0f, at.y + lineHeight), link);
                    }
                    if (count[0]) {
                        const ImVec2 size = ImGui::CalcTextSize(count);
                        const ImVec2 a(q.x - size.x - unit * 1.4f, p.y + rowPad - 1.0f);
                        draw->AddRectFilled(a, ImVec2(q.x - unit * 0.3f, p.y + rowPad + lineHeight + 1.0f), IM_COL32(62, 66, 78, 255), 6.0f);
                        draw->AddText(ImVec2(a.x + unit * 0.55f, y), IM_COL32(235, 235, 240, 255), count);
                    }
                }
                if (ImGui::BeginPopupContextItem("##rowmenu")) {
                    if (ImGui::MenuItem("Copy message")) copy = ConsoleModel::FormatRow(row, true, false);
                    if (ImGui::MenuItem("Copy with details")) copy = ConsoleModel::FormatRow(row, true, true);
                    if (ImGui::MenuItem("Copy selected", nullptr, false, m_selected.size() > 1)) {
                        // collected after the loop, the rows are being visited
                        copy = "\n";
                    }
                    if (row.HasLocation() && ImGui::MenuItem("Go to")) { toActivate = row; activate = true; }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
                });
            ImGui::PopStyleVar();
            if (m_autoScroll && atBottom) ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();

        if (shiftClicked) {
            auto a = std::find(visibleIds.begin(), visibleIds.end(), m_anchor);
            auto b = std::find(visibleIds.begin(), visibleIds.end(), shiftClicked);
            if (a != visibleIds.end() && b != visibleIds.end()) {
                if (a > b) std::swap(a, b);
                m_selected.clear();
                for (auto it = a; it <= b; ++it) m_selected.insert(*it);
            }
        }
        if (copy == "\n") {   // "Copy selected" from a row's menu
            copy.clear();
            m_model.Visit([&](const ConsoleRow& r) { if (m_selected.count(r.id)) copy += ConsoleModel::FormatRow(r, true, true) + "\n"; });
        }

        if (showDetail) {
            const LogEntry& e = detailRow.entry;
            if (ImGui::BeginChild("detail", ImVec2(0.0f, detailHeight))) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(LevelColor(e.level)));
                ImGui::TextWrapped("%s", e.text.c_str());
                ImGui::PopStyleColor();
                const std::string place = PlaceLabel(e);
                ImGui::TextDisabled("%s  %s%s%s", e.clock.c_str(), e.source.c_str(), place.empty() ? "" : "  @ ", place.c_str());
                if (detailRow.HasLocation()) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Go to")) { toActivate = detailRow; activate = true; }
                }
                if (!e.detail.empty()) {
                    std::string buffer = e.detail;   // read-only, but selectable and copyable
                    ImGui::InputTextMultiline("##detailtext", buffer.data(), buffer.size() + 1, ImVec2(-1.0f, -1.0f), ImGuiInputTextFlags_ReadOnly);
                }
            }
            ImGui::EndChild();
        }

        if (!copy.empty()) ImGui::SetClipboardText(copy.c_str());
        if (activate) Activate(toActivate);   // after the rows were visited: opening things may log
        if (m_settingsDirty) { m_settingsDirty = false; SaveSettings(); }
    }

} // namespace Sage