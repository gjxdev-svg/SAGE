#include "UI/CodeEditor.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <set>
#include <string_view>

namespace Sage {

    namespace {

        const ImU32 kText = IM_COL32(212, 212, 212, 255);
        const ImU32 kKeyword = IM_COL32(86, 156, 214, 255);
        const ImU32 kType = IM_COL32(78, 201, 176, 255);
        const ImU32 kCall = IM_COL32(220, 220, 170, 255);
        const ImU32 kString = IM_COL32(206, 145, 120, 255);
        const ImU32 kNumber = IM_COL32(181, 206, 168, 255);
        const ImU32 kComment = IM_COL32(106, 153, 85, 255);

        bool IsWord(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

        bool IsKeyword(std::string_view w) {
            static const std::set<std::string_view> words = {
                "abstract", "as", "async", "await", "base", "bool", "break", "byte", "case", "catch", "char", "checked", "class",
                "const", "continue", "decimal", "default", "delegate", "do", "double", "else", "enum", "event", "explicit",
                "extern", "false", "finally", "fixed", "float", "for", "foreach", "get", "goto", "if", "implicit", "in", "int",
                "interface", "internal", "is", "lock", "long", "namespace", "new", "null", "object", "operator", "out", "override",
                "params", "private", "protected", "public", "readonly", "record", "ref", "return", "sbyte", "sealed", "set",
                "short", "sizeof", "stackalloc", "static", "string", "struct", "switch", "this", "throw", "true", "try", "typeof",
                "uint", "ulong", "unchecked", "unsafe", "ushort", "using", "var", "virtual", "void", "volatile", "when", "while" };
            return words.count(w) > 0;
        }

        // Draws one line in colors. `comment` carries a /* */ comment from line to line.
        void DrawLine(ImDrawList* d, ImFont* font, float size, ImVec2 at, std::string_view s, bool& comment, bool visible) {
            size_t i = 0;
            auto emit = [&](size_t end, ImU32 color) {
                if (visible && end > i) {
                    const char* a = s.data() + i;
                    const char* b = s.data() + end;
                    d->AddText(font, size, at, color, a, b);
                    at.x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, a, b).x;
                }
                i = end;
                };
            while (i < s.size()) {
                const char c = s[i];
                if (comment) {
                    const size_t close = s.find("*/", i);
                    if (close == std::string_view::npos) emit(s.size(), kComment);
                    else { emit(close + 2, kComment); comment = false; }
                }
                else if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
                    emit(s.size(), kComment);
                }
                else if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
                    comment = true;
                    emit(i + 2, kComment);
                }
                else if (c == '"' || c == '\'' || ((c == '$' || c == '@') && i + 1 < s.size() && s[i + 1] == '"')) {
                    size_t j = i + (c == '"' || c == '\'' ? 1 : 2);
                    const char quote = c == '\'' ? '\'' : '"';
                    while (j < s.size() && s[j] != quote) j += (s[j] == '\\' && c != '@' && j + 1 < s.size()) ? 2 : 1;
                    emit(std::min(j + 1, s.size()), kString);
                }
                else if (std::isdigit(static_cast<unsigned char>(c))) {
                    size_t j = i;
                    while (j < s.size() && (IsWord(s[j]) || (s[j] == '.' && j + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[j + 1]))))) ++j;
                    emit(j, kNumber);
                }
                else if (IsWord(c)) {
                    size_t j = i;
                    while (j < s.size() && IsWord(s[j])) ++j;
                    const std::string_view word = s.substr(i, j - i);
                    size_t k = j;
                    while (k < s.size() && s[k] == ' ') ++k;
                    ImU32 color = kText;
                    if (IsKeyword(word)) color = kKeyword;
                    else if (k < s.size() && s[k] == '(') color = kCall;
                    else if (std::isupper(static_cast<unsigned char>(word[0]))) color = kType;
                    emit(j, color);
                }
                else {
                    size_t j = i + 1;
                    while (j < s.size() && !IsWord(s[j]) && s[j] != '"' && s[j] != '\'' && s[j] != '/' && s[j] != '$' && s[j] != '@') ++j;
                    emit(j, kText);
                }
            }
        }

        int OffsetOfLine(const char* text, int length, int line) {
            int at = 0;
            for (int l = 1; l < line && at < length; ++at)
                if (text[at] == '\n') ++l;
            return at;
        }

    } // namespace

    int CodeEditor::Callback(ImGuiInputTextCallbackData* data) {
        CodeEditor& e = *static_cast<CodeEditor*>(data->UserData);
        if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
            e.m_text->resize(static_cast<size_t>(data->BufTextLen));
            data->Buf = e.m_text->data();
            return 0;
        }
        if (data->EventFlag == ImGuiInputTextFlags_CallbackEdit) {
            const int c = data->CursorPos;
            if (e.m_lastLength >= 0 && data->BufTextLen == e.m_lastLength + 1 && c > 0) {
                if (data->Buf[c - 1] == '\t') {   // spaces, so files look the same in every editor
                    data->DeleteChars(c - 1, 1);
                    int column = 0;
                    for (int i = c - 2; i >= 0 && data->Buf[i] != '\n'; --i) ++column;
                    data->InsertChars(c - 1, std::string(static_cast<size_t>(4 - column % 4), ' ').c_str());
                }
                else if (data->Buf[c - 1] == '}') {   // a "}" typed on a line that only has spaces so far steps back one level
                    int start = c - 1;
                    while (start > 0 && data->Buf[start - 1] != '\n') --start;
                    bool onlySpaces = true;
                    for (int i = start; i < c - 1; ++i) if (data->Buf[i] != ' ') { onlySpaces = false; break; }
                    const int spaces = c - 1 - start;
                    if (onlySpaces && spaces >= 4) {
                        const int remove = spaces % 4 == 0 ? 4 : spaces % 4;
                        data->DeleteChars(start, remove);
                    }
                }
                else if (data->Buf[c - 1] == '\n') {   // keep the indentation, one step more after "{"
                    int start = c - 1;
                    while (start > 0 && data->Buf[start - 1] != '\n') --start;
                    int spaces = 0;
                    while (start + spaces < c - 1 && data->Buf[start + spaces] == ' ') ++spaces;
                    int last = c - 2;
                    while (last >= start && data->Buf[last] == ' ') --last;
                    if (last >= start && data->Buf[last] == '{') spaces += 4;
                    if (spaces > 0) data->InsertChars(c, std::string(static_cast<size_t>(spaces), ' ').c_str());
                }
            }
            e.m_lastLength = data->BufTextLen;
            return 0;
        }
        // Every frame while the box is active: a pending jump first, then remember where the cursor is.
        if (e.m_jump > 0) {
            data->CursorPos = OffsetOfLine(data->Buf, data->BufTextLen, e.m_jump);
            data->SelectionStart = data->SelectionEnd = data->CursorPos;
        }
        e.m_lastLength = data->BufTextLen;
        if (data->CursorPos != e.m_cursor) e.m_followCursor = true;
        e.m_cursor = std::clamp(data->CursorPos, 0, data->BufTextLen);
        e.m_line = 1;
        int lineStart = 0;
        for (int i = 0; i < e.m_cursor; ++i)
            if (data->Buf[i] == '\n') { ++e.m_line; lineStart = i + 1; }
        e.m_column = e.m_cursor - lineStart + 1;
        return 0;
    }

    bool CodeEditor::Draw(const char* id, std::string& text, const ImVec2& size, const Options& options) {
        m_text = &text;
        ImFont* font = options.font ? options.font : ImGui::GetFont();
        ImGui::PushFont(font, options.fontSize);
        const float fontSize = ImGui::GetFontSize();
        const ImVec2 padding(8.0f * fontSize / 15.0f, 6.0f * fontSize / 15.0f);

        // Measure first: the box is made as large as the text, and the area around it does the scrolling.
        int lines = 1;
        float widest = 0.0f;
        for (size_t start = 0, i = 0; i <= text.size(); ++i) {
            if (i < text.size() && text[i] != '\n') continue;
            if (i - start > 20) widest = std::max(widest, font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text.data() + start, text.data() + i).x);
            start = i + 1;
            if (i < text.size()) ++lines;
        }

        char digits[16];
        std::snprintf(digits, sizeof(digits), "%d", std::max(lines, 100));
        const float gutter = ImGui::CalcTextSize(digits).x + padding.x * 2.0f;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImDrawList* outer = ImGui::GetWindowDrawList();
        outer->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(30, 30, 30, 255));

        bool changed = false;
        float scrollY = 0.0f;
        m_hover = -1;
        ImGui::SetCursorScreenPos(ImVec2(origin.x + gutter, origin.y));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        if (ImGui::BeginChild(id, ImVec2(std::max(8.0f, size.x - gutter), size.y), ImGuiChildFlags_None,
            ImGuiWindowFlags_HorizontalScrollbar)) {
            const ImVec2 view = ImGui::GetContentRegionAvail();
            const ImVec2 box(std::max(view.x, widest + padding.x * 2.0f + fontSize * 4.0f),
                std::max(view.y, static_cast<float>(lines) * fontSize + padding.y * 2.0f + fontSize * 2.0f));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImDrawList* d = ImGui::GetWindowDrawList();

            const float top = ImGui::GetScrollY(), left = ImGui::GetScrollX();
            auto band = [&](const std::vector<int>* list, ImU32 color) {
                if (!list) return;
                for (int line : *list) {
                    const float y = at.y + padding.y + static_cast<float>(line - 1) * fontSize;
                    d->AddRectFilled(ImVec2(at.x, y), ImVec2(at.x + box.x, y + fontSize), color);
                }
                };
            band(options.highlight, IM_COL32(44, 93, 135, 140));
            band(options.errors, IM_COL32(150, 50, 45, 120));

            // The colored text, under the input box (whose own text is transparent, but whose cursor and selection show).
            bool comment = false;
            int number = 0;
            for (size_t start = 0, i = 0; i <= text.size(); ++i) {
                if (i < text.size() && text[i] != '\n') continue;
                const float y = at.y + padding.y + static_cast<float>(number) * fontSize;
                const bool visible = y + fontSize >= at.y + top && y <= at.y + top + view.y;
                const std::string_view line = std::string_view(text).substr(start, i - start);
                DrawLine(d, font, fontSize, ImVec2(at.x + padding.x, y), line, comment, visible);
                if (visible && options.linkBegin >= static_cast<int>(start) && options.linkEnd <= static_cast<int>(i) &&
                    options.linkEnd > options.linkBegin) {
                    const char* from = text.data() + start;
                    const float a = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, from, text.data() + options.linkBegin).x;
                    const float b = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, from, text.data() + options.linkEnd).x;
                    d->AddLine(ImVec2(at.x + padding.x + a, y + fontSize - 1.0f), ImVec2(at.x + padding.x + b, y + fontSize - 1.0f),
                        IM_COL32(120, 190, 255, 255));
                }
                start = i + 1;
                ++number;
            }

            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_InputTextCursor, IM_COL32(235, 235, 235, 255));   // the text itself is invisible
            ImGuiInputTextFlags flags = ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackResize |
                ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_CallbackEdit;
            if (options.readOnly) flags |= ImGuiInputTextFlags_ReadOnly;
            changed = ImGui::InputTextMultiline("##text", text.data(), text.capacity() + 1, box, flags, &CodeEditor::Callback, this);
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar(2);

            // Which character is the mouse on?
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const ImVec2 corner = ImGui::GetWindowPos();
            if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                mouse.x >= corner.x && mouse.y >= corner.y && mouse.x < corner.x + view.x && mouse.y < corner.y + view.y) {
                const float down = mouse.y - (at.y + padding.y);
                const int row = static_cast<int>(down / fontSize);
                if (down >= 0.0f && row < lines) {
                    const int start = OffsetOfLine(text.c_str(), static_cast<int>(text.size()), row + 1);
                    const float x = mouse.x - (at.x + padding.x);
                    for (size_t i = static_cast<size_t>(start); x >= 0.0f && i < text.size() && text[i] != '\n';) {
                        size_t next = i + 1;
                        while (next < text.size() && (static_cast<unsigned char>(text[next]) & 0xC0) == 0x80) ++next;
                        if (x < font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text.data() + start, text.data() + next).x) {
                            m_hover = static_cast<int>(i);
                            break;
                        }
                        i = next;
                    }
                }
            }

            // Keep the requested line, or the cursor, on screen. A jump never asks Dear ImGui for keyboard focus: that would
            // also scroll the panel around the editor to "show" the (very large) text box.
            if (m_jump > 0) {
                m_line = std::min(m_jump, lines);
                m_column = 1;
                m_cursor = OffsetOfLine(text.c_str(), static_cast<int>(text.size()), m_line);
                m_jump = 0;
                m_followCursor = false;
                ImGui::SetScrollY(std::max(0.0f, static_cast<float>(m_line - 1) * fontSize - view.y * 0.4f));
                ImGui::SetScrollX(0.0f);
            }
            else if (m_followCursor && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                m_followCursor = false;
                const float y = static_cast<float>(m_line - 1) * fontSize + padding.y;
                if (y < top) ImGui::SetScrollY(y - padding.y);
                else if (y + fontSize > top + view.y) ImGui::SetScrollY(y + fontSize + padding.y - view.y);
                const int lineStart = OffsetOfLine(text.c_str(), static_cast<int>(text.size()), m_line);
                const int end = std::min(lineStart + m_column - 1, static_cast<int>(text.size()));
                const float x = padding.x + font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text.c_str() + lineStart, text.c_str() + end).x;
                if (x < left + padding.x) ImGui::SetScrollX(std::max(0.0f, x - view.x * 0.5f));
                else if (x > left + view.x - padding.x * 2.0f) ImGui::SetScrollX(x - view.x * 0.6f);
            }
            scrollY = ImGui::GetScrollY();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();

        // Line numbers, outside the scrolling area so they stay put when scrolling sideways.
        outer->PushClipRect(origin, ImVec2(origin.x + gutter, origin.y + size.y), true);
        const int first = std::max(0, static_cast<int>((scrollY - padding.y) / fontSize));
        const int last = std::min(lines, first + static_cast<int>(size.y / fontSize) + 2);
        for (int i = first; i < last; ++i) {
            std::snprintf(digits, sizeof(digits), "%d", i + 1);
            const float x = origin.x + gutter - padding.x - ImGui::CalcTextSize(digits).x;
            outer->AddText(ImVec2(x, origin.y + padding.y + static_cast<float>(i) * fontSize - scrollY),
                i + 1 == m_line && !options.readOnly ? IM_COL32(200, 200, 200, 255) : IM_COL32(110, 110, 110, 255), digits);
        }
        outer->PopClipRect();
        ImGui::PopFont();
        return changed;
    }

} // namespace Sage