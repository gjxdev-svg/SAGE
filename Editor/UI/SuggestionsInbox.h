#pragma once

// Put this file in Editor/UI/SuggestionsInbox.h
//
// The suggestions inbox from the project plan: missing tools and ideas are recorded as entries
// (title, description, source, timestamp, status) in a JSON file that is tracked in Git.

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Sage {

enum class SuggestionStatus { New = 0, Planned = 1, Done = 2, Rejected = 3 };

struct Suggestion {
    uint32_t         id = 0;
    std::string      title;
    std::string      description;
    std::string      source;     // where in the editor it came from
    std::string      created;    // UTC, "YYYY-MM-DD HH:MM"
    SuggestionStatus status = SuggestionStatus::New;
};

class SuggestionsInbox {
public:
    static constexpr int kFileVersion = 1;   // bump it and add a migration step whenever the JSON layout changes

    explicit SuggestionsInbox(std::filesystem::path file);

    uint32_t Add(const std::string& title, const std::string& description, const std::string& source);

    // Adds the entry only when none with the same title and source exists yet (any status). Returns true if added.
    bool AddIfMissing(const std::string& title, const std::string& description, const std::string& source);

    int Count(SuggestionStatus status) const;
    const std::vector<Suggestion>& Entries() const { return m_entries; }

    // Content of the inbox panel (call between ImGui::Begin / End).
    void DrawContents();

private:
    void Load();
    void Save();

    std::filesystem::path   m_file;
    std::vector<Suggestion> m_entries;
    uint32_t                m_nextId   = 1;
    bool                    m_readOnly = false;   // file written by a newer engine: never overwrite it

    int  m_filter = 0;                            // 0 = all, 1..4 = a status
    char m_title[128]       = {};
    char m_description[512] = {};
};

} // namespace Sage
