// Put this file in Editor/Scene/VisualScript/CodeFormat.cpp
#include "Scene/VisualScript/CodeFormat.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <vector>

namespace Sage {

    namespace {

        bool IsIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

        std::vector<std::string> SplitLines(const std::string& text) {
            std::vector<std::string> v;
            size_t at = 0;
            while (at <= text.size()) {
                const size_t nl = text.find('\n', at);
                std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                v.push_back(std::move(line));
                if (nl == std::string::npos) break;
                at = nl + 1;
            }
            return v;
        }

        std::string TrimBoth(const std::string& s) {
            size_t a = 0, b = s.size();
            while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
            while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
            return s.substr(a, b - a);
        }

        bool StartsWithWord(const std::string& s, const char* word) {
            const size_t n = std::char_traits<char>::length(word);
            return s.compare(0, n, word) == 0 && (s.size() == n || !IsIdentChar(s[n]));
        }

        // What a line is made of once strings and comments are set aside.
        struct LineInfo {
            std::string code;          // the line with strings and comments replaced by blanks / dropped (same length for strings)
            bool        verbatimInside = false;   // starts inside a multi-line string or a /* */ comment: do not touch it
        };

        // The lexer state that carries from one line to the next.
        struct Carry {
            bool blockComment = false;
            bool verbatim = false;       // inside @"..." that has not closed yet
            bool rawString = false;      // inside """ ... """ (C# 11)
        };

        // Replaces strings by "" and cuts comments, so that braces and commas inside them are not seen.
        // 'out' gets the same characters except that the inside of strings / comments becomes '\x01'.
        std::string Mask(const std::string& s, Carry& carry) {
            std::string out = s;
            size_t i = 0;
            while (i < s.size()) {
                if (carry.blockComment) {
                    const size_t close = s.find("*/", i);
                    const size_t end = close == std::string::npos ? s.size() : close + 2;
                    for (size_t k = i; k < end; ++k) out[k] = '\x01';
                    i = end;
                    if (close != std::string::npos) carry.blockComment = false;
                    continue;
                }
                if (carry.rawString) {
                    const size_t close = s.find("\"\"\"", i);
                    const size_t end = close == std::string::npos ? s.size() : close + 3;
                    for (size_t k = i; k < end; ++k) out[k] = '\x01';
                    i = end;
                    if (close != std::string::npos) carry.rawString = false;
                    continue;
                }
                if (carry.verbatim) {
                    size_t k = i;
                    bool closed = false;
                    while (k < s.size()) {
                        if (s[k] == '"') {
                            if (k + 1 < s.size() && s[k + 1] == '"') { out[k] = out[k + 1] = '\x01'; k += 2; continue; }
                            out[k] = '\x01';
                            ++k;
                            closed = true;
                            break;
                        }
                        out[k] = '\x01';
                        ++k;
                    }
                    i = k;
                    if (closed) carry.verbatim = false;
                    continue;
                }
                const char c = s[i];
                if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
                    for (size_t k = i; k < s.size(); ++k) out[k] = '\x01';
                    break;
                }
                if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
                    carry.blockComment = true;
                    out[i] = out[i + 1] = '\x01';
                    i += 2;
                    continue;
                }
                if (s.compare(i, 3, "\"\"\"") == 0) {
                    carry.rawString = true;
                    out[i] = out[i + 1] = out[i + 2] = '\x01';
                    i += 3;
                    continue;
                }
                if (c == '@' || c == '$') {
                    size_t j = i;
                    bool at = false;
                    while (j < s.size() && (s[j] == '@' || s[j] == '$')) { if (s[j] == '@') at = true; ++j; }
                    if (j < s.size() && s[j] == '"' && j - i <= 2) {
                        if (at) {
                            for (size_t k = i; k <= j; ++k) out[k] = '\x01';
                            carry.verbatim = true;
                            i = j + 1;
                            continue;
                        }
                        i = j;   // $"..." : a normal string, handled below
                        continue;
                    }
                }
                if (c == '"' || c == '\'') {
                    size_t k = i + 1;
                    while (k < s.size() && s[k] != c) k += (s[k] == '\\' && k + 1 < s.size()) ? 2 : 1;
                    const size_t end = std::min(k + 1, s.size());
                    for (size_t m = i; m < end; ++m) out[m] = '\x01';
                    i = end;
                    continue;
                }
                ++i;
            }
            return out;
        }

        // ---- spacing inside a line ------------------------------------------------------------------------------------
        std::string FixSpacing(const std::string& line, const std::string& masked) {
            static const std::set<std::string> keywords = { "if", "for", "foreach", "while", "switch", "catch", "lock", "using" };
            std::string out;
            out.reserve(line.size() + 4);
            for (size_t i = 0; i < line.size(); ++i) {
                const char c = line[i];
                out += c;
                if (masked[i] == '\x01') continue;
                // "if(" -> "if ("
                if (c == '(' && i > 0) {
                    size_t b = out.size() - 1;
                    size_t a = b;
                    while (a > 0 && IsIdentChar(out[a - 1])) --a;
                    const std::string word = out.substr(a, b - a);
                    const bool wordStart = a == 0 || (!IsIdentChar(out[a - 1]) && out[a - 1] != '.');
                    if (wordStart && keywords.count(word)) out.insert(out.begin() + static_cast<std::ptrdiff_t>(b), ' ');
                }
                // "a,b" -> "a, b"
                if (c == ',' && i + 1 < line.size()) {
                    const char n = line[i + 1];
                    if (n != ' ' && n != '\t' && n != ')' && n != ']' && n != '>' && n != ',') out += ' ';
                }
            }
            return out;
        }

        char LastCodeChar(const std::string& masked) {
            for (size_t i = masked.size(); i > 0; --i) {
                const char c = masked[i - 1];
                if (c != ' ' && c != '\t' && c != '\x01') return c;
            }
            return 0;
        }

        char FirstCodeChar(const std::string& masked) {
            for (const char c : masked) if (c != ' ' && c != '\t') return c;
            return 0;
        }

        // A line that ends with an operator or "," or "=>" is not a whole statement: the next line continues it.
        bool EndsOpen(const std::string& masked) {
            std::string t;
            for (const char c : masked) if (c != '\x01') t += c;
            while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.pop_back();
            if (t.empty()) return false;
            const char c = t.back();
            if (c == '+' || c == '-') return !(t.size() >= 2 && t[t.size() - 2] == c);   // not ++ / --
            return c == '=' || c == '&' || c == '|' || c == '?' || c == '*' || c == '/' || c == '%' ||
                (c == '>' && t.size() >= 2 && t[t.size() - 2] == '=') ||    // =>
                (c == ':' && t.find('?') != std::string::npos && t.find("case") == std::string::npos && t.find("default") == std::string::npos);
        }

        bool StartsContinuation(const std::string& trimmedMasked) {
            if (trimmedMasked.empty()) return false;
            const char c = trimmedMasked[0];
            if (c == '.' || c == '?') return trimmedMasked.size() > 1;
            if (trimmedMasked.compare(0, 2, "=>") == 0 || trimmedMasked.compare(0, 2, "&&") == 0 || trimmedMasked.compare(0, 2, "||") == 0) return true;
            return false;
        }

        // The code of a line without its strings (blanked) and comments.
        std::string CodeOnly(const std::string& masked) {
            std::string t;
            for (const char c : masked) if (c != '\x01') t += c;
            while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.pop_back();
            return t;
        }

        // A line that is only "if (...)" / "for (...)" / "while (...)" / "else" / "else if (...)" / "do": no { and no ; after it,
        // so the statement under it is indented one step.
        bool IsBraceless(const std::string& masked) {
            const std::string t = CodeOnly(masked);
            if (t.empty()) return false;
            if (t == "else" || t == "do") return true;
            const bool head = StartsWithWord(t, "if") || StartsWithWord(t, "for") || StartsWithWord(t, "foreach") || StartsWithWord(t, "while") ||
                StartsWithWord(t, "else") || StartsWithWord(t, "lock") || StartsWithWord(t, "using") || StartsWithWord(t, "fixed");
            return head && t.back() == ')';
        }

        std::string Indent(int levels) { return std::string(static_cast<size_t>(std::max(0, levels)) * 4, ' '); }

    } // namespace

    std::string FormatCSharp(const std::string& text) {
        const std::vector<std::string> in = SplitLines(text);
        std::vector<std::string> out;
        out.reserve(in.size());

        struct Level { bool isSwitch = false; bool inCase = false; int parens = 0; };
        std::vector<Level> stack(1);   // the file itself
        Carry carry;
        bool pendingSwitch = false;       // "switch (...)" seen, its { not yet
        bool bracelessPending = false;    // the previous line was an if / for / while / else with no brace
        bool prevOpen = false;            // the previous line does not finish its statement
        bool havePrev = false;
        int blankRun = 0;

        for (size_t n = 0; n < in.size(); ++n) {
            const std::string& raw = in[n];
            const bool insideSpecial = carry.blockComment || carry.verbatim || carry.rawString;
            const Carry before = carry;
            const std::string maskedFull = Mask(raw, carry);

            if (insideSpecial && (before.verbatim || before.rawString)) {
                // inside a multi-line string: the text is the string's own, even the spaces
                out.push_back(raw);
                blankRun = 0;
                continue;
            }

            std::string t = TrimBoth(raw);
            if (t.empty()) {
                if (blankRun == 0 && !out.empty()) out.push_back("");
                ++blankRun;
                continue;
            }
            blankRun = 0;

            // the same slice of the masked text as the trimmed line
            size_t lead = 0;
            while (lead < raw.size() && (raw[lead] == ' ' || raw[lead] == '\t')) ++lead;
            std::string masked = maskedFull.substr(lead, t.size());

            if (before.blockComment) {
                // continuation line of a /* */ comment: keep it under the comment, one space in for the " *" style
                const bool star = !t.empty() && t[0] == '*';
                const int levelsC = static_cast<int>(stack.size()) - 1;
                out.push_back(Indent(levelsC) + (star ? " " : "") + t);
                havePrev = true;
                continue;
            }

            t = FixSpacing(t, masked);
            {
                Carry scratch;   // the line is whole now; the real state already moved past it
                masked = Mask(t, scratch);
            }

            out.push_back(std::string());   // filled in after the structure of the line is known
            const size_t slot = out.size() - 1;

            const char first = FirstCodeChar(masked);
            int levels = static_cast<int>(stack.size()) - 1;

            // ---- case labels: the statements (and { } blocks) under a case sit one step in from it ----
            Level& top = stack.back();
            const bool isLabel = top.isSwitch && (StartsWithWord(t, "case") || StartsWithWord(t, "default")) && LastCodeChar(masked) == ':';
            if (isLabel) top.inCase = true;
            auto caseSteps = [&](size_t upTo) {   // switches (among the first 'upTo' levels of the stack) that are inside a case
                int steps = 0;
                for (size_t k = 0; k < upTo && k < stack.size(); ++k) if (stack[k].isSwitch && stack[k].inCase) ++steps;
                return steps;
            };
            if (!isLabel && first != '}') levels += caseSteps(stack.size());

            // ---- continuation ----
            int extra = 0;
            if (first != '{' && first != '}') extra += top.parens;
            else if (first == '}' && top.parens > 0) extra += 0;
            if (havePrev && top.parens == 0 && (prevOpen || StartsContinuation(masked)) && first != '{' && first != '}') extra += 1;
            if (bracelessPending && first != '{') extra += 1;

            // ---- closers at the start dedent this line ----
            int closers = 0;
            for (size_t i = 0; i < masked.size() && (masked[i] == '}' || masked[i] == ' ' || masked[i] == '\t'); ++i) if (masked[i] == '}') ++closers;
            if (first == '}') {
                // the "}" of a switch also drops the case body step
                const size_t remaining = stack.size() - std::min(static_cast<size_t>(closers), stack.size() - 1);   // levels that stay open
                levels = static_cast<int>(remaining) - 1 + caseSteps(remaining);
                extra = 0;
            }
            else if (first == ')' || first == ']') {
                extra = std::max(0, extra - 1);
            }
            if (t[0] == '#') { levels = std::max(0, static_cast<int>(stack.size()) - 1); extra = 0; }   // #region, #if

            out[slot] = Indent(levels + extra) + t;

            // ---- structure after this line ----
            if (StartsWithWord(masked, "switch")) pendingSwitch = true;
            for (size_t i = 0; i < masked.size(); ++i) {
                const char c = masked[i];
                if (c == '\x01') continue;
                if (c == '{') {
                    Level next;
                    next.isSwitch = pendingSwitch;
                    pendingSwitch = false;
                    stack.push_back(next);
                }
                else if (c == '}') {
                    if (stack.size() > 1) stack.pop_back();
                }
                else if (c == '(' || c == '[') ++stack.back().parens;
                else if (c == ')' || c == ']') stack.back().parens = std::max(0, stack.back().parens - 1);
            }

            const char last = LastCodeChar(masked);
            bracelessPending = IsBraceless(masked);
            prevOpen = EndsOpen(masked) && !bracelessPending;
            if (last == ';' || last == '{' || last == '}') prevOpen = false;
            havePrev = true;
        }

        // no blank lines at the very end; exactly one line break after the last line
        while (!out.empty() && out.back().empty()) out.pop_back();
        std::string result;
        for (const std::string& l : out) { result += l; result += '\n'; }
        return result;
    }

} // namespace Sage
