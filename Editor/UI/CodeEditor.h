#pragma once

// A C# text box with line numbers, syntax colors and automatic indenting, built on Dear ImGui's multiline input.

#include "imgui.h"

#include <string>
#include <vector>

namespace Sage {

class CodeEditor {
public:
    struct Options {
        ImFont*                 font = nullptr;
        float                   fontSize = 15.0f;
        bool                    readOnly = false;
        const std::vector<int>* highlight = nullptr;     // 1-based lines drawn with a blue band
        const std::vector<int>* errors = nullptr;        // 1-based lines drawn with a red band
        int                     linkBegin = -1;          // characters [linkBegin, linkEnd) are underlined as a link
        int                     linkEnd = -1;
        bool                    plainText = false;       // no C# colors (a "#" starts a comment, as in controls.input)
    };

    // Returns true when the text changed. `id` must change when the text is replaced from outside (reload from disk).
    bool Draw(const char* id, std::string& text, const ImVec2& size, const Options& options);

    // Scrolls to a line (1-based) on the next Draw. The cursor moves there too if the box has the keyboard.
    void JumpTo(int line) { m_jump = line > 0 ? line : 1; }

    // The character under the mouse after the last Draw, -1 when the mouse is not over any text.
    int Hovered() const { return m_hover; }

    int Line() const { return m_line; }       // cursor position, 1-based
    int Column() const { return m_column; }

private:
    static int Callback(ImGuiInputTextCallbackData* data);

    int          m_jump = 0;
    int          m_cursor = 0;
    int          m_hover = -1;
    int          m_line = 1, m_column = 1;
    int          m_lastLength = -1;
    bool         m_followCursor = false;
    std::string* m_text = nullptr;
};

} // namespace Sage
