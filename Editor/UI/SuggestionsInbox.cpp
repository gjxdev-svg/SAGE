// Put this file in Editor/UI/SuggestionsInbox.cpp
#include "UI/SuggestionsInbox.h"

#include "Core/Log.h"

#include "imgui.h"
#include <nlohmann/json.hpp>

#include <chrono>
#include <ctime>
#include <fstream>

namespace Sage {

namespace {

const char* StatusId(SuggestionStatus s) {
    switch (s) {
        case SuggestionStatus::Planned:  return "planned";
        case SuggestionStatus::Done:     return "done";
        case SuggestionStatus::Rejected: return "rejected";
        default:                         return "new";
    }
}

const char* StatusLabel(SuggestionStatus s) {
    switch (s) {
        case SuggestionStatus::Planned:  return "Planned";
        case SuggestionStatus::Done:     return "Done";
        case SuggestionStatus::Rejected: return "Rejected";
        default:                         return "New";
    }
}

SuggestionStatus StatusFromId(const std::string& id) {
    if (id == "planned")  return SuggestionStatus::Planned;
    if (id == "done")     return SuggestionStatus::Done;
    if (id == "rejected") return SuggestionStatus::Rejected;
    return SuggestionStatus::New;
}

std::string NowUtc() {
    const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    return buf;
}

} // namespace

SuggestionsInbox::SuggestionsInbox(std::filesystem::path file) : m_file(std::move(file)) { Load(); }

// ---- storage ---------------------------------------------------------------------------------------------------
void SuggestionsInbox::Load() {
    std::error_code ec;
    if (!std::filesystem::exists(m_file, ec)) return;

    try {
        std::ifstream in(m_file, std::ios::binary);
        nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
        if (j.is_discarded() || !j.is_object()) {
            SAGE_LOG_WARN("Suggestions: %s is not valid JSON; it will not be overwritten", m_file.string().c_str());
            m_readOnly = true;
            return;
        }

        const int version = j.value("version", 0);
        if (version > kFileVersion) {
            SAGE_LOG_WARN("Suggestions: %s was written by a newer engine (format %d); opened read-only", m_file.string().c_str(), version);
            m_readOnly = true;
            return;
        }

        // (When kFileVersion grows, migrate older versions here.)
        for (const nlohmann::json& e : j.value("entries", nlohmann::json::array())) {
            Suggestion s;
            s.id          = e.value("id", 0u);
            s.title       = e.value("title", std::string());
            s.description = e.value("description", std::string());
            s.source      = e.value("source", std::string());
            s.created     = e.value("created", std::string());
            s.status      = StatusFromId(e.value("status", std::string("new")));
            if (s.id == 0) s.id = m_nextId;
            m_nextId = std::max(m_nextId, s.id + 1);
            m_entries.push_back(std::move(s));
        }
    } catch (const std::exception& ex) {
        SAGE_LOG_WARN("Suggestions: cannot read %s (%s); it will not be overwritten", m_file.string().c_str(), ex.what());
        m_entries.clear();
        m_readOnly = true;
    }
}

void SuggestionsInbox::Save() {
    if (m_readOnly) return;

    nlohmann::json entries = nlohmann::json::array();
    for (const Suggestion& s : m_entries) {
        entries.push_back({ { "id", s.id },           { "title", s.title },     { "description", s.description },
                            { "source", s.source },   { "created", s.created }, { "status", StatusId(s.status) } });
    }
    nlohmann::json j = { { "version", kFileVersion }, { "entries", entries } };

    std::error_code ec;
    std::filesystem::create_directories(m_file.parent_path(), ec);
    const std::filesystem::path tmp = m_file.string() + ".tmp";   // write to a temp file first so a crash cannot corrupt the inbox
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) { SAGE_LOG_WARN("Suggestions: cannot write %s", tmp.string().c_str()); return; }
        out << j.dump(2) << '\n';
    }
    std::filesystem::rename(tmp, m_file, ec);
    if (ec) SAGE_LOG_WARN("Suggestions: cannot replace %s (%s)", m_file.string().c_str(), ec.message().c_str());
}

// ---- entries ---------------------------------------------------------------------------------------------------
uint32_t SuggestionsInbox::Add(const std::string& title, const std::string& description, const std::string& source) {
    Suggestion s;
    s.id          = m_nextId++;
    s.title       = title;
    s.description = description;
    s.source      = source;
    s.created     = NowUtc();
    m_entries.push_back(std::move(s));
    Save();
    return m_entries.back().id;
}

bool SuggestionsInbox::AddIfMissing(const std::string& title, const std::string& description, const std::string& source) {
    for (const Suggestion& s : m_entries)
        if (s.title == title && s.source == source) return false;
    Add(title, description, source);
    return true;
}

int SuggestionsInbox::Count(SuggestionStatus status) const {
    int n = 0;
    for (const Suggestion& s : m_entries) n += (s.status == status) ? 1 : 0;
    return n;
}

// ---- panel -----------------------------------------------------------------------------------------------------
void SuggestionsInbox::DrawContents() {
    if (m_readOnly)
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "Read-only: the inbox file could not be loaded safely.");

    ImGui::TextDisabled("%d new   %d planned   %d done   %d rejected",
                        Count(SuggestionStatus::New), Count(SuggestionStatus::Planned),
                        Count(SuggestionStatus::Done), Count(SuggestionStatus::Rejected));
    ImGui::TextDisabled("%s", m_file.string().c_str());

    ImGui::SeparatorText("Log an idea");
    ImGui::InputText("Title", m_title, sizeof(m_title));
    ImGui::InputTextMultiline("Description", m_description, sizeof(m_description), ImVec2(-FLT_MIN, 60.0f));
    const bool canAdd = m_title[0] != '\0';
    if (!canAdd) ImGui::BeginDisabled();
    if (ImGui::Button("Add idea")) {
        Add(m_title, m_description, "Inbox panel");
        m_title[0] = '\0';
        m_description[0] = '\0';
    }
    if (!canAdd) ImGui::EndDisabled();

    ImGui::SeparatorText("Entries");
    ImGui::SetNextItemWidth(140.0f);
    ImGui::Combo("Show", &m_filter, "All\0New\0Planned\0Done\0Rejected\0");

    bool     changed  = false;
    uint32_t toDelete = 0;

    for (int i = static_cast<int>(m_entries.size()) - 1; i >= 0; --i) {   // newest first
        Suggestion& e = m_entries[static_cast<size_t>(i)];
        if (m_filter > 0 && static_cast<int>(e.status) != m_filter - 1) continue;

        ImGui::PushID(static_cast<int>(e.id));
        const std::string header = std::string("[") + StatusLabel(e.status) + "] " + e.title;
        if (ImGui::TreeNode("##entry", "%s", header.c_str())) {
            ImGui::TextDisabled("From: %s    Created: %s (UTC)", e.source.c_str(), e.created.c_str());
            if (!e.description.empty()) ImGui::TextWrapped("%s", e.description.c_str());

            int status = static_cast<int>(e.status);
            ImGui::SetNextItemWidth(140.0f);
            if (ImGui::Combo("Status", &status, "New\0Planned\0Done\0Rejected\0")) {
                e.status = static_cast<SuggestionStatus>(status);
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Delete")) toDelete = e.id;
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    if (toDelete != 0) {
        for (size_t k = 0; k < m_entries.size(); ++k) {
            if (m_entries[k].id == toDelete) { m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(k)); break; }
        }
        changed = true;
    }
    if (changed) Save();
}

} // namespace Sage
