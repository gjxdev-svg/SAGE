// Put this file in Editor/Scene/VisualScript/ScriptSource.cpp
#include "Scene/VisualScript/ScriptSource.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>

namespace Sage {

    using json = nlohmann::json;

    namespace {

        constexpr const char* kTrailer = "// #sage-graph v2 ";
        const char* const kEventMethods[] = { "Start", "Update", "FixedUpdate", "Draw", "End" };

        bool IsIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
        bool IsIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
        bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

        std::string Trim(const std::string& s) {
            size_t a = 0, b = s.size();
            while (a < b && IsSpace(s[a])) ++a;
            while (b > a && IsSpace(s[b - 1])) --b;
            return s.substr(a, b - a);
        }

        std::vector<std::string> Lines(const std::string& text) {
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

        std::string Join(const std::vector<std::string>& v, const char* sep = "\n") {
            std::string r;
            for (size_t i = 0; i < v.size(); ++i) { if (i) r += sep; r += v[i]; }
            return r;
        }

        // ---------------------------------------------------------------------------------------------------------
        //  Lexing helpers: strings and comments never count as code
        // ---------------------------------------------------------------------------------------------------------
        // 'i' is at a quote ( " or ' ). Returns the index after the literal. 'verbatim' = @"..." ("" is a quote).
        size_t SkipQuoted(const std::string& s, size_t i, bool verbatim) {
            const char q = s[i];
            ++i;
            while (i < s.size()) {
                if (verbatim && q == '"') {
                    if (s[i] == '"') { if (i + 1 < s.size() && s[i + 1] == '"') { i += 2; continue; } return i + 1; }
                    ++i;
                    continue;
                }
                if (s[i] == '\\') { i += 2; continue; }
                if (s[i] == q) return i + 1;
                if (s[i] == '\n' && q == '\'') return i;   // a lone apostrophe in a comment-like place: do not run away
                ++i;
            }
            return s.size();
        }

        // If a string literal starts at 'i' (including @"", $"", $@"" prefixes) returns the index after it, otherwise 'i'.
        size_t SkipStringAt(const std::string& s, size_t i) {
            if (i >= s.size()) return i;
            if (s[i] == '"') return SkipQuoted(s, i, false);
            if (s[i] == '\'') return SkipQuoted(s, i, false);
            if ((s[i] == '@' || s[i] == '$') && i + 1 < s.size()) {
                size_t j = i;
                bool verbatim = false;
                while (j < s.size() && (s[j] == '@' || s[j] == '$')) { if (s[j] == '@') verbatim = true; ++j; }
                if (j < s.size() && s[j] == '"' && j - i <= 2) return SkipQuoted(s, j, verbatim);
            }
            return i;
        }

        // A comment at 'i'? Returns the index after it, otherwise 'i'.
        size_t SkipCommentAt(const std::string& s, size_t i, size_t limit) {
            if (i + 1 < limit && s[i] == '/' && s[i + 1] == '/') {
                const size_t nl = s.find('\n', i);
                return nl == std::string::npos || nl > limit ? limit : nl;
            }
            if (i + 1 < limit && s[i] == '/' && s[i + 1] == '*') {
                const size_t e = s.find("*/", i + 2);
                return e == std::string::npos || e + 2 > limit ? limit : e + 2;
            }
            return i;
        }

        size_t SkipTrivia(const std::string& s, size_t i, size_t limit) {
            while (i < limit) {
                if (IsSpace(s[i])) { ++i; continue; }
                const size_t c = SkipCommentAt(s, i, limit);
                if (c != i) { i = c; continue; }
                break;
            }
            return i;
        }

        // 'open' is at ( [ or {. Returns the index of the matching closer, or npos.
        size_t FindMatching(const std::string& s, size_t open, size_t limit = std::string::npos) {
            if (limit == std::string::npos || limit > s.size()) limit = s.size();
            int depth = 0;
            for (size_t i = open; i < limit;) {
                const size_t sk = SkipStringAt(s, i);
                if (sk != i) { i = sk; continue; }
                const size_t cm = SkipCommentAt(s, i, limit);
                if (cm != i) { i = cm; continue; }
                const char c = s[i];
                if (c == '(' || c == '[' || c == '{') ++depth;
                else if (c == ')' || c == ']' || c == '}') { if (--depth == 0) return i; }
                ++i;
            }
            return std::string::npos;
        }

        std::string WordAt(const std::string& s, size_t i, size_t limit) {
            if (i >= limit || !IsIdentStart(s[i])) return "";
            size_t j = i;
            while (j < limit && IsIdentChar(s[j])) ++j;
            return s.substr(i, j - i);
        }

        // ---------------------------------------------------------------------------------------------------------
        //  Finding the class and its event methods
        // ---------------------------------------------------------------------------------------------------------
        struct MethodInfo {
            std::string name;
            size_t      open = 0, close = 0;   // the { and the matching }
            size_t      indent = 0;            // columns before 'void'
        };
        struct ClassInfo {
            bool                    found = false;
            std::string             name;
            size_t                  open = 0, close = 0;
            size_t                  indent = 0;
            std::vector<MethodInfo> methods;
        };

        size_t LineStart(const std::string& s, size_t pos) {
            const size_t nl = pos == 0 ? std::string::npos : s.rfind('\n', pos - 1);
            return nl == std::string::npos ? 0 : nl + 1;
        }

        size_t IndentOf(const std::string& s, size_t pos) {
            const size_t ls = LineStart(s, pos);
            size_t n = 0;
            while (ls + n < s.size() && (s[ls + n] == ' ' || s[ls + n] == '\t')) ++n;
            return n;
        }

        struct ClassDecl { std::string name; size_t open = 0; bool derivesScript = false; bool derivesOther = false; size_t wordPos = 0; };

        std::vector<ClassDecl> FindClasses(const std::string& s) {
            std::vector<ClassDecl> out;
            for (size_t i = 0; i < s.size();) {
                const size_t sk = SkipStringAt(s, i);
                if (sk != i) { i = sk; continue; }
                const size_t cm = SkipCommentAt(s, i, s.size());
                if (cm != i) { i = cm; continue; }
                if (s[i] == '#') { const size_t nl = s.find('\n', i); i = nl == std::string::npos ? s.size() : nl; continue; }   // #region ...
                if (IsIdentStart(s[i]) && (i == 0 || !IsIdentChar(s[i - 1]))) {
                    const std::string w = WordAt(s, i, s.size());
                    if (w == "class") {
                        ClassDecl d;
                        d.wordPos = i;
                        size_t j = SkipTrivia(s, i + 5, s.size());
                        d.name = WordAt(s, j, s.size());
                        // up to the opening brace: a base list may follow a colon
                        bool inBase = false;
                        while (j < s.size() && s[j] != '{' && s[j] != ';') {
                            if (s[j] == ':') inBase = true;
                            if (inBase && IsIdentStart(s[j]) && (j == 0 || !IsIdentChar(s[j - 1]))) {
                                const std::string b = WordAt(s, j, s.size());
                                if (b == "Script") d.derivesScript = true;
                                else if (b == "ScriptableObject") d.derivesOther = true;
                                j += b.size();
                                continue;
                            }
                            ++j;
                        }
                        if (j < s.size() && s[j] == '{') { d.open = j; out.push_back(d); }
                        i = i + 5;
                        continue;
                    }
                    i += w.size();
                    continue;
                }
                ++i;
            }
            return out;
        }

        ClassInfo ScanClass(const std::string& s, const std::string& className) {
            ClassInfo ci;
            const std::vector<ClassDecl> classes = FindClasses(s);
            const ClassDecl* pick = nullptr;
            for (const ClassDecl& c : classes) if (!className.empty() && c.name == className) { pick = &c; break; }
            if (!pick) for (const ClassDecl& c : classes) if (c.derivesScript) { pick = &c; break; }
            if (!pick) return ci;

            ci.found = true;
            ci.name = pick->name;
            ci.open = pick->open;
            ci.close = FindMatching(s, pick->open);
            if (ci.close == std::string::npos) { ci.found = false; return ci; }
            ci.indent = IndentOf(s, pick->wordPos);

            std::string prev, prev2;
            for (size_t i = ci.open + 1; i < ci.close;) {
                const size_t sk = SkipStringAt(s, i);
                if (sk != i) { i = sk; continue; }
                const size_t cm = SkipCommentAt(s, i, ci.close);
                if (cm != i) { i = cm; continue; }
                const char c = s[i];
                if (s[i] == '#') { const size_t nl = s.find('\n', i); i = nl == std::string::npos ? ci.close : nl; continue; }
                if (IsIdentStart(c) && !IsIdentChar(i ? s[i - 1] : ' ')) {
                    const std::string w = WordAt(s, i, ci.close);
                    prev2 = prev; prev = w;
                    if (w == "void") prev2 = "";   // so that "void Update" is prev2 == "void" after the next word
                    // remember the word before the name
                    i += w.size();
                    continue;
                }
                if (c == ';') { prev.clear(); prev2.clear(); ++i; continue; }
                if (c == '(') {
                    const size_t close = FindMatching(s, i, ci.close);
                    if (close == std::string::npos) break;
                    const bool emptyParams = Trim(s.substr(i + 1, close - i - 1)).empty();
                    bool isEvent = false;
                    for (const char* m : kEventMethods) if (prev == m) isEvent = true;
                    if (isEvent && emptyParams) {
                        // is the word before the name "void"?
                        size_t nameStart = i;
                        while (nameStart > 0 && IsSpace(s[nameStart - 1])) --nameStart;
                        nameStart -= prev.size();
                        size_t b = nameStart;
                        while (b > 0 && IsSpace(s[b - 1])) --b;
                        const bool isVoid = b >= 4 && s.compare(b - 4, 4, "void") == 0 && (b == 4 || !IsIdentChar(s[b - 5]));
                        const size_t brace = SkipTrivia(s, close + 1, ci.close);
                        if (isVoid && brace < ci.close && s[brace] == '{') {
                            const size_t mclose = FindMatching(s, brace, ci.close);
                            if (mclose != std::string::npos) {
                                MethodInfo m;
                                m.name = prev;
                                m.open = brace; m.close = mclose;
                                m.indent = IndentOf(s, b - 4);
                                ci.methods.push_back(m);
                                i = mclose + 1;
                                prev.clear(); prev2.clear();
                                continue;
                            }
                        }
                    }
                    i = close + 1;
                    continue;
                }
                if (c == '{') {   // a property, another method, an initializer: skip the whole block
                    const size_t close = FindMatching(s, i, ci.close);
                    if (close == std::string::npos) break;
                    i = close + 1;
                    prev.clear(); prev2.clear();
                    continue;
                }
                ++i;
            }
            return ci;
        }

        // ---------------------------------------------------------------------------------------------------------
        //  Splitting a method body into statements
        // ---------------------------------------------------------------------------------------------------------
        struct Stmt {
            std::string lead;    // comment lines above it (a blank line is a line holding one space)
            std::string text;    // the statement, de-indented
            std::string trail;   // comment on the same line
        };
        struct Split {
            std::vector<Stmt> stmts;
            std::string       tail;    // comments after the last statement
        };

        bool IsBlockKeyword(const std::string& w) {
            static const char* const k[] = { "if", "for", "foreach", "while", "switch", "try", "lock", "using", "fixed", "unsafe", "checked", "unchecked" };
            for (const char* x : k) if (w == x) return true;
            return false;
        }

        // Where the statement that starts at 'i' ends (index after its ; or }).
        size_t StatementEnd(const std::string& s, size_t i, size_t limit) {
            const std::string first = WordAt(s, i, limit);
            const bool block = s[i] == '{' || IsBlockKeyword(first);
            int depth = 0;
            for (size_t j = i; j < limit;) {
                const size_t sk = SkipStringAt(s, j);
                if (sk != j) { j = sk; continue; }
                const size_t cm = SkipCommentAt(s, j, limit);
                if (cm != j) { j = cm; continue; }
                const char c = s[j];
                if (c == '(' || c == '[' || c == '{') { ++depth; ++j; continue; }
                if (c == ')' || c == ']' || c == '}') {
                    --depth;
                    ++j;
                    if (depth == 0 && c == '}' && block) {
                        const size_t k = SkipTrivia(s, j, limit);
                        const std::string w = WordAt(s, k, limit);
                        if (w == "else" || w == "catch" || w == "finally") { j = k; continue; }
                        return j;
                    }
                    continue;
                }
                if (c == ';' && depth == 0) {
                    ++j;
                    if (first == "if") {   // if (x) A(); else B();
                        const size_t k = SkipTrivia(s, j, limit);
                        if (WordAt(s, k, limit) == "else") { j = k; continue; }
                    }
                    return j;
                }
                ++j;
            }
            return limit;   // no end found: the rest belongs to this statement
        }

        std::string Dedent(const std::string& s, size_t start, size_t end) {
            std::string text = s.substr(start, end - start);
            while (!text.empty() && IsSpace(text.back())) text.pop_back();
            // columns the first line sits at
            const size_t ls = LineStart(s, start);
            size_t ws = 0;
            bool onlyWs = true;
            for (size_t k = ls; k < start; ++k) { if (s[k] != ' ' && s[k] != '\t') { onlyWs = false; break; } ++ws; }
            if (!onlyWs) ws = 0;
            std::vector<std::string> ls2 = Lines(text);
            for (size_t k = 1; k < ls2.size(); ++k) {
                size_t strip = 0;
                while (strip < ws && strip < ls2[k].size() && (ls2[k][strip] == ' ' || ls2[k][strip] == '\t')) ++strip;
                ls2[k].erase(0, strip);
            }
            return Join(ls2);
        }

        Split SplitStatements(const std::string& s, size_t from, size_t to) {
            Split out;
            size_t i = from;
            std::vector<std::string> lead;
            while (true) {
                // whitespace and comments above the next statement
                while (i < to) {
                    if (IsSpace(s[i])) {
                        int nl = 0;
                        while (i < to && IsSpace(s[i])) { if (s[i] == '\n') ++nl; ++i; }
                        if (nl >= 2 && (!out.stmts.empty() || !lead.empty())) lead.push_back(" ");   // a blank line
                        continue;
                    }
                    const size_t c = SkipCommentAt(s, i, to);
                    if (c != i) { lead.push_back(Trim(s.substr(i, c - i))); i = c; continue; }
                    break;
                }
                if (i >= to) {
                    while (!lead.empty() && lead.back() == " ") lead.pop_back();
                    out.tail = Join(lead);
                    break;
                }
                const size_t start = i;
                const size_t end = StatementEnd(s, start, to);
                Stmt st;
                st.lead = Join(lead);
                lead.clear();
                st.text = Dedent(s, start, end);
                size_t k = end;
                while (k < to && (s[k] == ' ' || s[k] == '\t')) ++k;
                if (k + 1 < to && s[k] == '/' && s[k + 1] == '/') {
                    const size_t nl = s.find('\n', k);
                    const size_t eol = nl == std::string::npos || nl > to ? to : nl;
                    std::string tr = s.substr(end, eol - end);   // keeps the spaces before the // as you typed them
                    while (!tr.empty() && IsSpace(tr.back())) tr.pop_back();
                    st.trail = tr;
                    k = eol;
                }
                out.stmts.push_back(std::move(st));
                i = std::max(k, end);
            }
            return out;
        }

        // ---------------------------------------------------------------------------------------------------------
        //  Matching code against the node templates
        // ---------------------------------------------------------------------------------------------------------
        struct Squashed {
            std::string         s;
            std::vector<size_t> map;   // squashed index -> index in the original
        };

        Squashed Squash(const std::string& text) {
            Squashed q;
            for (size_t i = 0; i < text.size();) {
                const size_t sk = SkipStringAt(text, i);
                if (sk != i) { for (size_t k = i; k < sk; ++k) { q.s += text[k]; q.map.push_back(k); } i = sk; continue; }
                if (IsSpace(text[i])) { ++i; continue; }
                q.s += text[i]; q.map.push_back(i);
                ++i;
            }
            return q;
        }

        struct Piece { bool pin = false; bool force = false; std::string text; };   // text: literal text (squashed) or pin name

        std::vector<Piece> SplitTemplate(const std::string& t) {
            std::vector<Piece> v;
            std::string lit;
            auto flush = [&] {
                std::string sq;
                for (const char c : lit) if (!IsSpace(c)) sq += c;
                if (!sq.empty()) { Piece p; p.text = sq; v.push_back(p); }
                lit.clear();
                };
            for (size_t i = 0; i < t.size();) {
                if (t[i] == '{') {
                    const size_t j = t.find('}', i);
                    if (j != std::string::npos) {
                        flush();
                        std::string token = t.substr(i + 1, j - i - 1);
                        Piece p; p.pin = true;
                        if (const size_t c = token.find(':'); c != std::string::npos) { p.force = token.substr(c + 1) == "f"; token = token.substr(0, c); }
                        p.text = token;
                        v.push_back(p);
                        i = j + 1;
                        continue;
                    }
                }
                lit += t[i++];
            }
            flush();
            return v;
        }

        bool Wrapped(const std::string& s) {   // "(a + b)": the first ( closes at the very end
            if (s.size() < 2 || s.front() != '(' || s.back() != ')') return false;
            return FindMatching(s, 0) == s.size() - 1;
        }

        std::string StripWrapped(std::string s) {
            s = Trim(s);
            while (Wrapped(s)) s = Trim(s.substr(1, s.size() - 2));
            return s;
        }

        struct Args {
            std::map<std::string, std::string> text;    // pin -> the code of that argument (original spacing)
            std::map<std::string, bool>        force;   // pin -> the template forces a float literal there
        };

        // Does 'text' (the original code) have the shape of the template? Fills the arguments.
        // Is there a comma outside every bracket and string? ("a, b" is two arguments, not one value.)
        bool HasTopLevelComma(const std::string& s) {
            int depth = 0;
            for (size_t i = 0; i < s.size();) {
                const size_t sk = SkipStringAt(s, i);
                if (sk != i) { i = sk; continue; }
                const char c = s[i];
                if (c == '(' || c == '[' || c == '{') ++depth;
                else if (c == ')' || c == ']' || c == '}') --depth;
                else if (c == ',' && depth == 0) return true;
                ++i;
            }
            return false;
        }

        // 'commaOk': pins that take a whole argument list (Print("a", b)); every other pin is exactly one argument.
        bool MatchPieces(const std::vector<Piece>& pieces, const std::string& text, Args& args, const std::set<std::string>* commaOk = nullptr) {
            const Squashed q = Squash(text);
            size_t pos = 0;
            for (size_t k = 0; k < pieces.size(); ++k) {
                const Piece& p = pieces[k];
                if (!p.pin) {
                    if (q.s.compare(pos, p.text.size(), p.text) != 0 || pos + p.text.size() > q.s.size()) return false;
                    pos += p.text.size();
                    continue;
                }
                size_t end = q.s.size();
                if (k + 1 < pieces.size()) {
                    const std::string& next = pieces[k + 1].text;   // a literal (two pins never touch)
                    int depth = 0;
                    end = std::string::npos;
                    for (size_t e = pos; e < q.s.size();) {
                        const size_t sk = SkipStringAt(q.s, e);
                        if (sk != e) { e = sk; continue; }
                        // "_tick++" is not "_tick + (+)": a lone + or - next to another + or - belongs to ++ / --
                        const bool partOfStep = next.size() == 1 && (next[0] == '+' || next[0] == '-') &&
                            ((e + 1 < q.s.size() && q.s[e + 1] == next[0]) || (e > 0 && q.s[e - 1] == next[0]));
                        if (depth == 0 && !partOfStep && q.s.compare(e, next.size(), next) == 0 && e > pos) {
                            // a closer that is also the next literal ends the argument only at depth 0
                            end = e;
                            break;
                        }
                        const char c = q.s[e];
                        if (c == '(' || c == '[' || c == '{') ++depth;
                        else if (c == ')' || c == ']' || c == '}') { if (--depth < 0) break; }
                        ++e;
                    }
                    if (end == std::string::npos) return false;
                }
                if (end <= pos) return false;
                const size_t a = q.map[pos], b = q.map[end - 1];
                const std::string arg = Trim(text.substr(a, b - a + 1));
                if (HasTopLevelComma(arg) && !(commaOk && commaOk->count(p.text))) return false;
                args.text[p.text] = arg;
                args.force[p.text] = p.force;
                pos = end;
            }
            return pos == q.s.size();
        }

        std::optional<json> ParseLiteral(PinType type, const std::string& raw, bool force) {
            const std::string t = Trim(raw);
            if (t.empty()) return std::nullopt;
            if (type == PinType::Bool) {
                if (t == "true") return json(true);
                if (t == "false") return json(false);
                return std::nullopt;
            }
            if (type == PinType::String) {
                if (t.size() < 2 || t.front() != '"' || t.back() != '"') return std::nullopt;
                std::string r;
                for (size_t i = 1; i + 1 < t.size(); ++i) {
                    if (t[i] == '"') return std::nullopt;
                    if (t[i] == '\\') {
                        if (i + 2 >= t.size() + 0 && i + 1 >= t.size() - 1) return std::nullopt;
                        const char n = t[++i];
                        switch (n) {
                        case 'n': r += '\n'; break;
                        case 't': r += '\t'; break;
                        case 'r': r += '\r'; break;
                        case '"': r += '"'; break;
                        case '\\': r += '\\'; break;
                        default: return std::nullopt;   // \u..., \0 ...: keep the text as written
                        }
                    }
                    else r += t[i];
                }
                return json(r);
            }
            // numbers: -12, 3.5, 3.5f, 1e-3f
            size_t i = 0;
            if (t[i] == '-') ++i;
            const size_t digits = i;
            bool real = false, any = false;
            while (i < t.size() && std::isdigit(static_cast<unsigned char>(t[i]))) { ++i; any = true; }
            if (i < t.size() && t[i] == '.') { real = true; ++i; while (i < t.size() && std::isdigit(static_cast<unsigned char>(t[i]))) { ++i; any = true; } }
            if (!any) return std::nullopt;
            if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
                real = true; ++i;
                if (i < t.size() && (t[i] == '+' || t[i] == '-')) ++i;
                const size_t ed = i;
                while (i < t.size() && std::isdigit(static_cast<unsigned char>(t[i]))) ++i;
                if (i == ed) return std::nullopt;
            }
            bool suffix = false;
            if (i < t.size() && (t[i] == 'f' || t[i] == 'F')) { suffix = true; ++i; }
            if (i != t.size()) return std::nullopt;
            (void)digits;
            const double v = std::strtod(t.c_str(), nullptr);
            if (type == PinType::Int) {
                if (real || suffix) return std::nullopt;
                return json(static_cast<long long>(v));
            }
            // A float pin written as a whole number (Divide(7, 2)) keeps its text where the node would turn it into 7f.
            if (!real && !suffix && force) return std::nullopt;
            return json(v);
        }

        // ---------------------------------------------------------------------------------------------------------
        //  Code -> nodes
        // ---------------------------------------------------------------------------------------------------------
        constexpr float kColW = 270.0f, kRowH = 330.0f;

        class Reader {
        public:
            explicit Reader(ScriptGraph& graph) : g(graph) {}

            // The statements of one block, chained after (srcNode, srcPin). Returns how many rows it used.
            int Chain(const std::vector<Stmt>& stmts, int srcNode, const std::string& srcPin, float baseX, float baseY, int col, int row) {
                int rows = 0;
                int src = srcNode;
                std::string pin = srcPin;
                for (const Stmt& st : stmts) {
                    const float x = baseX + static_cast<float>(col) * kColW;
                    const float y = baseY + static_cast<float>(row + rows) * kRowH;
                    int used = 1;
                    const int node = StatementNode(st, x, y, baseX, baseY, col, row + rows, used);
                    if (!node) continue;
                    g.Connect(src, pin, node, kFlowInPin);
                    const GraphNode* gn = g.Find(node);
                    const NodeDesc* gd = gn ? FindNodeDesc(gn->type) : nullptr;
                    if (gd && gd->kind == NodeKind::Flow) {
                        // an If or a loop has no "then": the next statement hangs from the same output, below it
                        rows += used;
                    }
                    else {
                        src = node;
                        pin = "then";
                        // the next statement is to the right of this one
                        col += 1;
                        rows += 0;
                        (void)used;
                    }
                }
                return std::max(rows, 1);
            }

        private:
            int StatementNode(const Stmt& st, float x, float y, float baseX, float baseY, int col, int row, int& rowsUsed) {
                if (int n = TryIf(st, x, y, baseX, baseY, col, row, rowsUsed)) return n;
                if (int n = TryLoop(st, x, y, baseX, baseY, col, row, rowsUsed)) return n;
                if (int n = TryDeclare(st, x, y)) return n;
                if (int n = TryAction(st, x, y)) return n;
                const int n = g.AddNode("Code.Statement", x, y);
                g.SetValue(n, "code", st.text);
                Decorate(n, st);
                return n;
            }

            void Decorate(int node, const Stmt& st) {
                if (GraphNode* gn = g.Find(node)) { gn->lead = st.lead; gn->trail = st.trail; }
            }

            // The body of an if / else / for / while that starts at 'at': a { block } or one single statement.
            // 'end' is the index after it.
            bool ParseBody(const std::string& t, size_t at, Split& out, size_t& end, bool* braced = nullptr) {
                if (braced) *braced = at < t.size() && t[at] == '{';
                if (at >= t.size()) return false;
                if (t[at] == '{') {
                    const size_t close = FindMatching(t, at);
                    if (close == std::string::npos) return false;
                    out = SplitStatements(t, at + 1, close);
                    end = close + 1;
                    return true;
                }
                const size_t stop = StatementEnd(t, at, t.size());
                out = SplitStatements(t, at, stop);
                end = stop;
                return !out.stmts.empty();
            }

            int TryIf(const Stmt& st, float x, float y, float baseX, float baseY, int col, int row, int& rowsUsed) {
                const std::string& t = st.text;
                if (WordAt(t, 0, t.size()) != "if") return 0;
                size_t i = SkipTrivia(t, 2, t.size());
                if (i >= t.size() || t[i] != '(') return 0;
                const size_t cc = FindMatching(t, i);
                if (cc == std::string::npos) return 0;
                const std::string cond = Trim(t.substr(i + 1, cc - i - 1));
                const size_t b = SkipTrivia(t, cc + 1, t.size());
                Split yes;
                size_t yesEnd = 0;
                bool yesBraced = true;
                if (!ParseBody(t, b, yes, yesEnd, &yesBraced)) return 0;
                size_t after = SkipTrivia(t, yesEnd, t.size());
                bool hasElse = false;
                Split no;
                if (after < t.size()) {
                    if (WordAt(t, after, t.size()) != "else") return 0;
                    const size_t eb = SkipTrivia(t, after + 4, t.size());
                    size_t noEnd = 0;
                    if (!ParseBody(t, eb, no, noEnd) || SkipTrivia(t, noEnd, t.size()) != t.size()) return 0;
                    hasElse = true;
                }
                if (!yes.tail.empty() || !no.tail.empty()) return 0;   // comments after the last statement of a branch: kept as code

                const int node = g.AddNode("Flow.If", x, y);
                if (!node) return 0;
                Decorate(node, st);
                if (GraphNode* gn = g.Find(node)) gn->bare = !yesBraced && !hasElse && yes.stmts.size() == 1;
                ParseArg(node, "Condition", PinType::Bool, cond, 0);
                int rowsYes = 0, rowsNo = 0;
                if (!yes.stmts.empty()) rowsYes = Chain(yes.stmts, node, "True", baseX, baseY, col + 1, row);
                if (hasElse && !no.stmts.empty()) rowsNo = Chain(no.stmts, node, "False", baseX, baseY, col + 1, row + rowsYes);
                rowsUsed = std::max(1, rowsYes + rowsNo);
                return node;
            }

            // for (int i = 0; i < 10; i++) { ... }   and   while (cond) { ... }
            int TryLoop(const Stmt& st, float x, float y, float baseX, float baseY, int col, int row, int& rowsUsed) {
                const std::string& t = st.text;
                const std::string word = WordAt(t, 0, t.size());
                if (word != "for" && word != "while") return 0;
                const size_t i = SkipTrivia(t, word.size(), t.size());
                if (i >= t.size() || t[i] != '(') return 0;
                const size_t cc = FindMatching(t, i);
                if (cc == std::string::npos) return 0;
                const std::string header = t.substr(i + 1, cc - i - 1);
                const size_t b = SkipTrivia(t, cc + 1, t.size());
                Split body;
                size_t bodyEnd = 0;
                bool bodyBraced = true;
                if (!ParseBody(t, b, body, bodyEnd, &bodyBraced) || SkipTrivia(t, bodyEnd, t.size()) != t.size() || !body.tail.empty()) return 0;

                std::string counter, from, to;
                if (word == "for") {
                    // only the plain counting loop: for (int i = A; i < B; i++)
                    std::vector<std::string> part;
                    {
                        int depth = 0;
                        size_t begin = 0;
                        for (size_t k = 0; k < header.size();) {
                            const size_t sk = SkipStringAt(header, k);
                            if (sk != k) { k = sk; continue; }
                            const char ch = header[k];
                            if (ch == '(' || ch == '[' || ch == '{') ++depth;
                            else if (ch == ')' || ch == ']' || ch == '}') --depth;
                            else if (ch == ';' && depth == 0) { part.push_back(header.substr(begin, k - begin)); begin = k + 1; }
                            ++k;
                        }
                        part.push_back(header.substr(begin));
                    }
                    if (part.size() != 3) return 0;
                    const std::string init = Trim(part[0]);
                    if (WordAt(init, 0, init.size()) != "int") return 0;
                    size_t k = SkipTrivia(init, 3, init.size());
                    counter = WordAt(init, k, init.size());
                    if (counter.empty()) return 0;
                    k = SkipTrivia(init, k + counter.size(), init.size());
                    if (k >= init.size() || init[k] != '=' || (k + 1 < init.size() && init[k + 1] == '=')) return 0;
                    from = Trim(init.substr(k + 1));
                    const std::string cond = Trim(part[1]);
                    if (WordAt(cond, 0, cond.size()) != counter) return 0;
                    k = SkipTrivia(cond, counter.size(), cond.size());
                    if (k >= cond.size() || cond[k] != '<' || (k + 1 < cond.size() && cond[k + 1] == '=')) return 0;
                    to = Trim(cond.substr(k + 1));
                    std::string step;
                    for (const char ch : part[2]) if (!IsSpace(ch)) step += ch;
                    if (step != counter + "++" && step != "++" + counter) return 0;
                    if (from.empty() || to.empty()) return 0;
                }

                const int node = g.AddNode(word == "for" ? "Flow.For" : "Flow.While", x, y);
                if (!node) return 0;
                Decorate(node, st);
                if (GraphNode* gn = g.Find(node)) gn->bare = !bodyBraced && body.stmts.size() == 1;
                if (word == "for") {
                    g.SetValue(node, "counter", counter);
                    ParseArg(node, "start", PinType::Int, from, 0);
                    ParseArg(node, "end", PinType::Int, to, 0, false, 1);
                }
                else {
                    ParseArg(node, "Condition", PinType::Bool, Trim(header), 0);
                }
                rowsUsed = std::max(1, Chain(body.stmts, node, "Body", baseX, baseY, col + 1, row));
                return node;
            }

            // string text = null!;   var speed = 5f;
            int TryDeclare(const Stmt& st, float x, float y) {
                const std::string t = Trim(st.text);
                if (t.empty() || t.back() != ';' || t.find('\n') != std::string::npos) return 0;
                static const std::set<std::string> types = { "var", "int", "float", "double", "bool", "string", "long", "short", "byte", "char", "uint", "object" };
                const std::string type = WordAt(t, 0, t.size());
                if (!types.count(type)) return 0;
                size_t k = SkipTrivia(t, type.size(), t.size());
                const std::string name = WordAt(t, k, t.size());
                if (name.empty() || types.count(name)) return 0;
                k = SkipTrivia(t, k + name.size(), t.size());
                if (k >= t.size() || t[k] != '=' || (k + 1 < t.size() && t[k + 1] == '=')) return 0;
                const std::string value = Trim(t.substr(k + 1, t.size() - k - 2));
                if (value.empty() || HasTopLevelComma(value)) return 0;
                const int n = g.AddNode("Code.Declare", x, y);
                if (!n) return 0;
                Decorate(n, st);
                g.SetValue(n, "type", type);
                g.SetValue(n, "name", name);
                SetRawArg(n, "value", value, 0);
                if (GraphNode* gn = g.Find(n)) { gn->raw = t; gn->rawHash = HashText(Regenerate(*gn)); }
                return n;
            }

            // A pin whose text goes into the code as it is: a value node when the text is one, otherwise the text itself.
            void SetRawArg(int consumer, const std::string& pin, const std::string& text, int index) {
                const std::string t = Trim(text);
                if (!TryValueNode(consumer, pin, PinType::String, t, 0, index, true)) g.SetValue(consumer, pin, MakeExprValue(t));
            }

            int TryAction(const Stmt& st, float x, float y) {
                const std::string t = Trim(st.text);
                if (t.empty() || t.back() != ';' || t.find('\n') != std::string::npos) return 0;
                for (const NodeDesc* dp : AllNodeDescPtrs()) {
                    const NodeDesc& d = *dp;
                    if (d.kind != NodeKind::Action || d.type == "Code.Statement" || d.type == "Code.Declare") continue;
                    if (d.type == "Debug.Throw" && !(t.rfind("throw", 0) == 0 && t.size() > 5 && (IsSpace(t[5]) || t[5] == '('))) continue;   // not "throwaway();"
                    const std::vector<Piece> pieces = SplitTemplate(d.emit + ";");
                    std::set<std::string> commaOk;
                    for (const PinDesc& pin : d.inputs) if (pin.acceptsAny) commaOk.insert(pin.name);
                    Args a;
                    if (!MatchPieces(pieces, t, a, &commaOk)) continue;
                    const int n = g.AddNode(d.type, x, y);
                    if (!n) return 0;
                    Decorate(n, st);
                    int idx = 0;
                    for (const PinDesc& pin : d.inputs) {
                        const auto it = a.text.find(pin.name);
                        if (it == a.text.end()) continue;
                        if (pin.rawText) SetRawArg(n, pin.name, it->second, idx++);
                        else             ParseArg(n, pin.name, pin.type, it->second, 0, a.force[pin.name], idx++, pin.acceptsAny);
                    }
                    if (GraphNode* gn = g.Find(n)) { gn->raw = t; gn->rawHash = HashText(Regenerate(*gn)); }
                    return n;
                }
                return 0;
            }

            // What the generator will write for this action once its values are set (used to notice later edits).
            std::string Regenerate(const GraphNode& node) {
                ScriptGraph probe;
                probe.name = "Probe";
                const int ev = probe.AddNode("Event.Update", 0, 0);
                const int copy = probe.AddNode(node.type, 0, 0);
                if (GraphNode* c = probe.Find(copy)) c->values = node.values;
                probe.Connect(ev, "then", copy, kFlowInPin);
                // value nodes feeding it
                CopyInputs(node.id, copy, probe, 0);
                const GeneratedCode code = probe.GenerateCSharp();
                const auto it = code.bodies.find("Update");
                if (it == code.bodies.end()) return "";
                for (const std::string& line : it->second.lines) {
                    const std::string tl = Trim(line);
                    if (!tl.empty() && tl.rfind("var ", 0) != 0) return tl;
                }
                return "";
            }

            void CopyInputs(int srcNode, int dstNode, ScriptGraph& probe, int depth) {
                if (depth > 8) return;
                for (const GraphLink& l : g.links) {
                    if (l.to != srcNode || l.toPin == kFlowInPin) continue;
                    const GraphNode* from = g.Find(l.from);
                    if (!from) continue;
                    const int c = probe.AddNode(from->type, 0, 0);
                    if (GraphNode* cn = probe.Find(c)) cn->values = from->values;
                    CopyInputs(from->id, c, probe, depth + 1);
                    probe.Connect(c, l.fromPin, dstNode, l.toPin);
                }
            }

            // One argument: a literal, a value node, or (when it is neither) the code as written.
            void ParseArg(int consumer, const std::string& pin, PinType type, const std::string& text, int depth, bool force = false, int index = 0, bool any = false) {
                const std::string t = Trim(text);
                if (auto lit = ParseLiteral(type, t, force)) { g.SetValue(consumer, pin, *lit); return; }
                if (depth < 6 && TryValueNode(consumer, pin, type, t, depth, index, any)) return;
                g.SetValue(consumer, pin, MakeExprValue(t));
            }

            bool TryValueNode(int consumer, const std::string& pin, PinType type, const std::string& text, int depth, int index, bool any = false) {
                const std::string inner = StripWrapped(text);
                for (const NodeDesc* dp : AllNodeDescPtrs()) {
                    const NodeDesc& d = *dp;
                    if (d.kind != NodeKind::Value || d.outputs.empty() || !(any || PinTypesCompatible(d.outputs[0].type, type))) continue;
                    std::string emit = d.emit;
                    if (Wrapped(emit)) emit = emit.substr(1, emit.size() - 2);
                    Args a;
                    if (!MatchPieces(SplitTemplate(emit), inner, a)) continue;
                    if (a.text.size() != d.inputs.size()) continue;
                    const GraphNode* cn = g.Find(consumer);
                    const float x = cn ? cn->x - 30.0f * static_cast<float>(depth) : 0.0f;
                    const float y = (cn ? cn->y : 0.0f) + 170.0f + 110.0f * static_cast<float>(index + depth);
                    const int n = g.AddNode(d.type, x, y);
                    if (!n) return false;
                    int idx = 0;
                    for (const PinDesc& p : d.inputs) {
                        const auto it = a.text.find(p.name);
                        if (it != a.text.end()) ParseArg(n, p.name, p.type, it->second, depth + 1, a.force[p.name], idx++);
                    }
                    if (!g.Connect(n, "value", consumer, pin)) { g.RemoveNode(n); continue; }
                    return true;
                }
                return false;
            }

            ScriptGraph& g;
        };

        // ---------------------------------------------------------------------------------------------------------
        //  The trailer line (layout + fingerprints)
        // ---------------------------------------------------------------------------------------------------------
        struct Trailer {
            bool                               present = false;
            size_t                             begin = 0, end = 0;   // [begin, end) in the text, including the line break
            ScriptGraph                        graph;
            std::map<std::string, std::string> hashes;
        };

        Trailer ParseLayoutJson(const std::string& jsonText) {
            Trailer t;
            const json doc = json::parse(jsonText, nullptr, false);
            if (doc.is_discarded() || !doc.is_object()) return t;
            ScriptGraph g;
            if (doc.contains("graph") && ScriptGraph::FromJson(doc["graph"], g)) {
                t.graph = std::move(g);
                t.present = true;
            }
            if (doc.contains("hashes") && doc["hashes"].is_object())
                for (const auto& [k, v] : doc["hashes"].items()) if (v.is_string()) t.hashes[k] = v.get<std::string>();
            return t;
        }

        // The old "// #sage-graph" line at the end of a .cs.
        Trailer FindTrailer(const std::string& s) {
            const size_t at = s.rfind(kTrailer);
            if (at == std::string::npos || (at != 0 && s[at - 1] != '\n')) return {};
            const size_t eol = s.find('\n', at);
            const size_t lineEnd = eol == std::string::npos ? s.size() : eol;
            const size_t skip = std::char_traits<char>::length(kTrailer);
            Trailer t = ParseLayoutJson(s.substr(at + skip, lineEnd - at - skip));
            t.begin = at;
            t.end = eol == std::string::npos ? s.size() : eol + 1;
            return t;
        }

        std::string StripTrailer(std::string s) {
            const Trailer t = FindTrailer(s);
            if (t.begin == 0 && t.end == 0) return s;
            s.erase(t.begin, t.end - t.begin);
            while (s.size() >= 2 && s[s.size() - 1] == '\n' && s[s.size() - 2] == '\n') s.pop_back();
            return s;
        }

        const MethodInfo* MethodNamed(const ClassInfo& ci, const std::string& name) {
            for (const MethodInfo& m : ci.methods) if (m.name == name) return &m;
            return nullptr;
        }

        std::string BodyText(const std::string& s, const MethodInfo& m) { return s.substr(m.open + 1, m.close - m.open - 1); }

        std::string EventMethodOf(const std::string& nodeType) {
            const NodeDesc* d = FindNodeDesc(nodeType);
            return d && d->kind == NodeKind::Event ? d->emit : std::string();
        }

        // Every node that runs as part of an event: the nodes its flow leads to and the values they read.
        std::set<int> OwnedBy(const ScriptGraph& g, int event) {
            std::set<int> owned;
            std::vector<int> stack = { event };
            while (!stack.empty()) {
                const int cur = stack.back();
                stack.pop_back();
                if (!owned.insert(cur).second) continue;
                for (const GraphLink& l : g.links) {
                    if (l.from == cur && l.toPin == kFlowInPin) stack.push_back(l.to);   // flow onward
                    if (l.to == cur && l.toPin != kFlowInPin) stack.push_back(l.from);   // values it reads
                }
            }
            return owned;
        }


        // ---------------------------------------------------------------------------------------------------------
        //  Your own methods -> "My Functions" nodes
        // ---------------------------------------------------------------------------------------------------------
        bool PinTypeOfCs(const std::string& t, PinType& out) {
            if (t == "bool") { out = PinType::Bool; return true; }
            if (t == "int" || t == "long" || t == "short" || t == "byte" || t == "uint" || t == "ushort" || t == "sbyte" || t == "ulong") { out = PinType::Int; return true; }
            if (t == "float" || t == "double") { out = PinType::Float; return true; }
            if (t == "string") { out = PinType::String; return true; }
            return false;
        }

        json DefaultOfCs(PinType type, const std::string& text) {
            const std::string t = Trim(text);
            switch (type) {
            case PinType::Bool:   return t == "true" ? json(true) : json(false);
            case PinType::Int: { char* end = nullptr; const long v = std::strtol(t.c_str(), &end, 10); return (end && end != t.c_str() && *end == 0) ? json(static_cast<int>(v)) : json(0); }
            case PinType::Float: {
                std::string n = t; while (!n.empty() && (n.back() == 'f' || n.back() == 'F' || n.back() == 'd' || n.back() == 'D')) n.pop_back();
                char* end = nullptr; const double v = std::strtod(n.c_str(), &end); return (!n.empty() && end && *end == 0) ? json(v) : json(0.0);
            }
            case PinType::String: return t.size() >= 2 && t.front() == '"' && t.back() == '"' && t.find('\\') == std::string::npos ? json(t.substr(1, t.size() - 2)) : json("");
            default:              return json(0);
            }
        }

        std::vector<std::string> SplitTopLevel(const std::string& s, char sep) {
            std::vector<std::string> parts;
            int depth = 0;
            size_t from = 0;
            for (size_t i = 0; i < s.size(); ++i) {
                const size_t sk = SkipStringAt(s, i);
                if (sk != i) { i = sk - 1; continue; }
                const char c = s[i];
                if (c == '(' || c == '[' || c == '{' || c == '<') ++depth;
                else if (c == ')' || c == ']' || c == '}' || c == '>') --depth;
                else if (c == sep && depth == 0) { parts.push_back(s.substr(from, i - from)); from = i + 1; }
            }
            parts.push_back(s.substr(from));
            return parts;
        }

        // The /// summary written right above a declaration, as one plain sentence.
        std::string SummaryAbove(const std::string& s, size_t declStart) {
            std::vector<std::string> lines;
            size_t lineBegin = LineStart(s, declStart);
            while (lineBegin > 0) {
                const size_t prevBegin = LineStart(s, lineBegin - 1);
                const std::string line = Trim(s.substr(prevBegin, lineBegin - prevBegin));
                if (line.rfind("///", 0) == 0) lines.insert(lines.begin(), line.substr(3));
                else if (!(line.size() > 1 && line.front() == '[' && line.back() == ']')) break;   // attribute lines are skipped
                lineBegin = prevBegin;
            }
            std::string out;
            for (std::string l : lines) {
                std::string plain;
                bool inTag = false;
                for (const char c : l) { if (c == '<') inTag = true; else if (c == '>') inTag = false; else if (!inTag) plain += c; }
                plain = Trim(plain);
                if (plain.empty()) continue;
                if (!out.empty()) out += ' ';
                out += plain;
            }
            return out;
        }

        // Finds the methods of the class that can be a node. Names that cannot (overloads, unsupported parameter types ...) are
        // reported in 'skipped' with the reason.
        std::vector<NodeDesc> FindUserFunctions(const std::string& s, const ClassInfo& ci, std::vector<std::string>* skipped) {
            static const std::set<std::string> modifiers = { "public", "private", "protected", "internal", "static", "virtual", "override", "new",
                "sealed", "unsafe", "partial", "readonly", "volatile", "extern", "abstract", "async" };
            std::vector<NodeDesc> out;
            std::set<std::string> seen;
            auto skip = [&](const std::string& name, const std::string& why) { if (skipped) skipped->push_back("No node for '" + name + "': " + why); };

            // A field or property: "public int Number;", "float speed = 5f;", "public int Hp { get; set; }".
            // Becomes a Get node (a value) and, when it can be assigned, a Set node (an action).
            auto addVariable = [&](const std::vector<std::string>& head, const std::string& init, bool canSet, size_t startOfDecl) {
                if (head.size() < 2) return;
                static const std::set<std::string> notVariables = { "class", "struct", "enum", "interface", "delegate", "event", "namespace", "using", "return" };
                for (const std::string& w : head) if (notVariables.count(w)) return;
                const std::string name = head.back();
                std::string type;
                bool readOnly = !canSet;
                for (size_t k = 0; k + 1 < head.size(); ++k) {
                    if (head[k] == "const" || head[k] == "readonly") readOnly = true;
                    if (!modifiers.count(head[k]) && head[k] != "const") type = head[k];
                }
                PinType pt;
                if (type.empty() || !PinTypeOfCs(type, pt) || seen.count(name)) {
                    if (!type.empty() && !seen.count(name) && !PinTypeOfCs(type, pt)) skip(name, "its type '" + type + "' cannot be a node yet (use bool, int, float or string)");
                    return;
                }
                seen.insert(name);
                std::string doc = SummaryAbove(s, startOfDecl);
                if (doc.empty()) doc = "The variable " + name + " of this script.";

                NodeDesc get;
                get.type = "Variable." + name + ".Get";
                get.title = "Get " + name;
                get.category = "My Variables";
                get.kind = NodeKind::Value;
                get.doc = doc;
                get.emit = name;
                get.pure = true;
                PinDesc o;
                o.name = "value";
                o.type = pt;
                get.outputs.push_back(o);
                out.push_back(get);

                if (readOnly) return;
                NodeDesc set;
                set.type = "Variable." + name + ".Set";
                set.title = "Set " + name;
                set.category = "My Variables";
                set.kind = NodeKind::Action;
                set.flowIn = true;
                set.flowOuts = { "then" };
                set.doc = "Changes the variable " + name + ". " + doc;
                PinDesc in;
                in.name = "value";
                in.type = pt;
                in.defaultValue = DefaultOfCs(pt, init);
                set.inputs.push_back(in);
                set.emit = name + " = {value" + (pt == PinType::Float ? ":f" : "") + "}";
                out.push_back(set);
                };

            std::vector<std::string> words;
            size_t declStart = 0;
            for (size_t i = ci.open + 1; i < ci.close;) {
                const size_t sk = SkipStringAt(s, i);
                if (sk != i) { i = sk; continue; }
                const size_t cm = SkipCommentAt(s, i, ci.close);
                if (cm != i) { i = cm; continue; }
                const char c = s[i];
                if (c == '#') { const size_t nl = s.find('\n', i); i = nl == std::string::npos ? ci.close : nl; continue; }
                if (IsIdentStart(c) && !IsIdentChar(i ? s[i - 1] : ' ')) {
                    const std::string w = WordAt(s, i, ci.close);
                    if (words.empty()) declStart = i;
                    words.push_back(w);
                    i += w.size();
                    continue;
                }
                if (c == '[') {
                    const size_t close = FindMatching(s, i, ci.close);
                    if (close == std::string::npos) break;
                    const size_t inner = SkipTrivia(s, i + 1, close);
                    if (!words.empty() && (inner >= close || s[inner] == ',')) { words.back() += "[]"; i = close + 1; continue; }   // int[] a
                    i = close + 1;   // an attribute
                    continue;
                }
                if (c == '<') {   // generic arguments: List<int>
                    int depth = 0;
                    size_t j = i;
                    for (; j < ci.close; ++j) { if (s[j] == '<') ++depth; else if (s[j] == '>' && --depth == 0) break; else if (s[j] == ';' || s[j] == '(' || s[j] == '{') break; }
                    if (j < ci.close && s[j] == '>' && !words.empty()) { words.back() += s.substr(i, j - i + 1); i = j + 1; continue; }
                    ++i;
                    continue;
                }
                if (c == ',' && words.size() >= 2) {   // int a, b;
                    addVariable(words, "", true, declStart);
                    words.pop_back();
                    ++i;
                    continue;
                }
                if (c == '=' && i + 1 < ci.close && s[i + 1] == '>') {   // public int Twice => x * 2;   (read only)
                    const size_t e = s.find(';', i);
                    addVariable(words, "", false, declStart);
                    words.clear();
                    i = e == std::string::npos ? ci.close : e + 1;
                    continue;
                }
                if (c == '=') {   // a field initializer: up to its ';'
                    size_t j = i;
                    while (j < ci.close && s[j] != ';') {
                        if (s[j] == '(' || s[j] == '{' || s[j] == '[') { const size_t m = FindMatching(s, j, ci.close); if (m == std::string::npos) break; j = m; }
                        ++j;
                    }
                    addVariable(words, Trim(s.substr(i + 1, j > i ? j - i - 1 : 0)), true, declStart);
                    words.clear();
                    i = j + 1;
                    continue;
                }
                if (c == ';') { addVariable(words, "", true, declStart); words.clear(); ++i; continue; }
                if (c == '{') {
                    const size_t close = FindMatching(s, i, ci.close);
                    if (close == std::string::npos) break;
                    // a property: { get; set; } (the accessors tell whether it can be assigned)
                    const std::string block = s.substr(i + 1, close - i - 1);
                    if (block.find("get") != std::string::npos) {
                        const bool hasSet = block.find("set") != std::string::npos || block.find("init") != std::string::npos;
                        const bool privateSet = block.find("private set") != std::string::npos;
                        addVariable(words, "", hasSet && !privateSet, declStart);
                    }
                    words.clear();
                    i = close + 1;
                    continue;
                }
                if (c != '(') { ++i; continue; }

                // name( ... )
                const size_t paramOpen = i;
                const size_t close = FindMatching(s, i, ci.close);
                if (close == std::string::npos) break;
                const std::vector<std::string> head = words;
                const size_t startOfDecl = declStart;
                words.clear();
                size_t after = SkipTrivia(s, close + 1, ci.close);
                if (after < ci.close && s[after] == '{') { const size_t e = FindMatching(s, after, ci.close); i = e == std::string::npos ? ci.close : e + 1; }
                else if (after + 1 < ci.close && s[after] == '=' && s[after + 1] == '>') { const size_t e = s.find(';', after); i = e == std::string::npos ? ci.close : e + 1; }
                else { const size_t e = s.find_first_of(";{", after); i = e == std::string::npos ? ci.close : e; }   // where T : ..., abstract

                if (head.empty()) continue;
                const std::string name = head.back();
                if (name == ci.name || name.find('<') != std::string::npos || name == "operator") continue;   // constructors, generics
                bool isEvent = false;
                for (const char* m : kEventMethods) if (name == m) isEvent = true;
                if (isEvent) continue;
                std::string returns;
                bool bad = false;
                for (size_t k = 0; k + 1 < head.size(); ++k) {
                    if (head[k] == "abstract" || head[k] == "extern" || head[k] == "async" || head[k] == "operator") bad = true;
                    if (!modifiers.count(head[k])) returns = head[k];
                }
                if (returns.empty() || bad) continue;
                if (seen.count(name)) { skip(name, "more than one method has this name; overloads cannot be nodes"); out.erase(std::remove_if(out.begin(), out.end(), [&](const NodeDesc& d) { return d.title == name || d.title == name + " (value)"; }), out.end()); continue; }
                seen.insert(name);

                NodeDesc a;
                a.type = "Script." + name;
                a.title = name;
                a.category = "My Functions";
                a.kind = NodeKind::Action;
                a.flowIn = true;
                a.flowOuts = { "then" };
                a.pure = false;
                a.doc = SummaryAbove(s, startOfDecl);
                if (a.doc.empty()) a.doc = "Runs your function " + name + " (written in this script).";

                std::string args;
                bool supported = true;
                const std::string inside = Trim(s.substr(paramOpen + 1, close - paramOpen - 1));
                if (!inside.empty()) {
                    for (const std::string& raw : SplitTopLevel(inside, ',')) {
                        std::string p = Trim(raw);
                        std::string def;
                        const size_t eq = p.find('=');
                        if (eq != std::string::npos) { def = Trim(p.substr(eq + 1)); p = Trim(p.substr(0, eq)); }
                        const size_t sp = p.find_last_of(" \t\r\n");
                        if (sp == std::string::npos) { supported = false; break; }
                        std::string type = Trim(p.substr(0, sp));
                        const std::string pname = Trim(p.substr(sp + 1));
                        PinType pt;
                        if (type.rfind("ref ", 0) == 0 || type.rfind("out ", 0) == 0 || type.rfind("in ", 0) == 0 || type.rfind("params ", 0) == 0 || type.rfind("this ", 0) == 0 ||
                            !PinTypeOfCs(type, pt) || !IsIdentStart(pname.empty() ? ' ' : pname[0])) {
                            skip(name, "parameter '" + p + "' has a type that cannot be a pin yet (use bool, int, float or string)");
                            supported = false;
                            break;
                        }
                        PinDesc pin;
                        pin.name = pname;
                        pin.type = pt;
                        pin.defaultValue = DefaultOfCs(pt, def);
                        a.inputs.push_back(pin);
                        if (!args.empty()) args += ", ";
                        args += "{" + pname + (pt == PinType::Float ? ":f" : "") + "}";
                    }
                }
                if (!supported) continue;
                a.emit = name + "(" + args + ")";
                out.push_back(a);

                PinType rt;
                if (returns != "void" && PinTypeOfCs(returns, rt)) {
                    NodeDesc v = a;
                    v.type = "Script." + name + ".Value";
                    v.title = name + " (value)";
                    v.kind = NodeKind::Value;
                    v.flowIn = false;
                    v.flowOuts.clear();
                    v.doc = a.doc + " Gives back its result.";
                    v.pure = true;   // inline at the place it is used: running it earlier would change what it sees
                    PinDesc o;
                    o.name = "value";
                    o.type = rt;
                    v.outputs.push_back(o);
                    out.push_back(v);
                }
            }
            return out;
        }

        void RegisterUserFunctions(const std::string& s, const ClassInfo& ci, std::vector<std::string>* warnings) {
            if (!ci.found) { SetUserNodeDescs({}); return; }
            std::vector<std::string> skipped;
            SetUserNodeDescs(FindUserFunctions(s, ci, &skipped));
            if (warnings) for (const std::string& w : skipped) warnings->push_back(w);
        }

    } // namespace

    // ================================================================================================================
    //  Public
    // ================================================================================================================
    const char* ScriptSource::TrailerPrefix() { return kTrailer; }
    bool ScriptSource::HasEmbeddedLayout(const std::string& cs) { return FindTrailer(cs).begin != FindTrailer(cs).end; }

    bool ScriptSource::WriteResult::HasErrors() const {
        for (const Diagnostic& d : diagnostics) if (d.severity == Diagnostic::Severity::Error) return true;
        return false;
    }

    bool ScriptSource::DerivesFromScript(const std::string& csText) { return !FirstScriptClass(csText).empty(); }

    std::string ScriptSource::FirstScriptClass(const std::string& csText) {
        for (const ClassDecl& c : FindClasses(csText)) if (c.derivesScript && !c.derivesOther) return c.name;
        return "";
    }

    std::string ScriptSource::PrependToMethods(const std::string& cs, const std::string& className,
        const std::map<std::string, std::vector<std::string>>& linesPerMethod) {
        std::string text = StripTrailer(cs);
        const ClassInfo ci = ScanClass(text, className);
        if (!ci.found) return cs;
        struct Edit { size_t at = 0; std::string text; };
        std::vector<Edit> edits;
        std::string added;
        auto indented = [](const std::vector<std::string>& lines, size_t methodIndent) {
            std::string out;
            for (const std::string& line : lines) {
                if (line.empty()) { out += "\n"; continue; }
                size_t lead = 0;
                while (lead < line.size() && line[lead] == ' ') ++lead;
                const long target = static_cast<long>(methodIndent) + 4 + static_cast<long>(lead) - 8;
                out += std::string(static_cast<size_t>(std::max(0L, target)), ' ') + line.substr(lead) + "\n";
            }
            return out;
            };
        for (const char* m : kEventMethods) {
            const auto it = linesPerMethod.find(m);
            if (it == linesPerMethod.end() || it->second.empty()) continue;
            if (const MethodInfo* mi = MethodNamed(ci, m)) {
                std::string block = indented(it->second, mi->indent);
                if (!block.empty()) block.pop_back();   // no final newline: the one after '{' is already there
                edits.push_back({ mi->open + 1, "\n" + block });
            }
            else {
                const std::string ind(ci.indent + 4, ' ');
                added += "\n" + ind + "void " + m + "()\n" + ind + "{\n" + indented(it->second, ci.indent + 4) + ind + "}\n";
            }
        }
        if (!added.empty()) {
            const size_t ls = LineStart(text, ci.close);
            bool onlyWs = true;
            for (size_t k = ls; k < ci.close; ++k) if (!IsSpace(text[k])) onlyWs = false;
            edits.push_back({ onlyWs ? ls : ci.close, onlyWs ? added : "\n" + added });
        }
        std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.at > b.at; });
        for (const Edit& e : edits) text.insert(e.at, e.text);
        return text;
    }

    ScriptSource::ReadResult ScriptSource::Read(const std::string& cs, const std::string& className, const std::string& layoutJson) {
        ReadResult r;
        r.graph.name = className;
        const ClassInfo ci = ScanClass(cs, className);
        if (!ci.found) {
            r.warnings.push_back("No class '" + className + "' that derives from Script was found in the file.");
            return r;
        }
        r.foundClass = true;

        RegisterUserFunctions(cs, ci, &r.warnings);   // before reading statements: calls to your methods become nodes

        // the layout file wins; the old "// #sage-graph" line is the fallback
        Trailer tr = layoutJson.empty() ? Trailer{} : ParseLayoutJson(layoutJson);
        if (!tr.present) tr = FindTrailer(cs);

        // Which events can come back exactly as they were, and which are read again from the code?
        std::set<std::string> keep, reparse;
        for (const char* m : kEventMethods) {
            const MethodInfo* mi = MethodNamed(ci, m);
            if (!mi) continue;
            bool graphHasIt = false;
            if (tr.present) for (const GraphNode& n : tr.graph.nodes) if (EventMethodOf(n.type) == m) graphHasIt = true;
            const auto h = tr.hashes.find(m);
            if (graphHasIt && h != tr.hashes.end() && h->second == HashText(BodyText(cs, *mi))) keep.insert(m);
            else reparse.insert(m);
        }

        // Nodes of the old layout that stay: the kept events with what they run, and loose nodes that belong to no event.
        std::map<int, int> remap;
        if (tr.present) {
            std::set<int> owned, dropped;
            for (const GraphNode& n : tr.graph.nodes) {
                const std::string m = EventMethodOf(n.type);
                if (m.empty()) continue;
                const std::set<int> own = OwnedBy(tr.graph, n.id);
                owned.insert(own.begin(), own.end());
                if (!keep.count(m)) dropped.insert(own.begin(), own.end());
            }
            for (const GraphNode& n : tr.graph.nodes) {
                if (dropped.count(n.id)) continue;   // an event that changed, or whose method is gone
                if (!FindNodeDesc(n.type)) { r.warnings.push_back("Dropped a node of unknown type '" + n.type + "'."); continue; }
                const int id = r.graph.AddNode(n.type, n.x, n.y);
                if (!id) continue;
                GraphNode* c = r.graph.Find(id);
                c->values = n.values; c->lead = n.lead; c->trail = n.trail; c->raw = n.raw; c->rawHash = n.rawHash;
                remap[n.id] = id;
            }
            for (const GraphLink& l : tr.graph.links) {
                const auto a = remap.find(l.from), b = remap.find(l.to);
                if (a == remap.end() || b == remap.end()) continue;
                r.graph.links.push_back({ a->second, l.fromPin, b->second, l.toPin });
            }
        }

        // Events read from the code.
        float nextY = 40.0f;
        for (const GraphNode& n : r.graph.nodes) nextY = std::max(nextY, n.y + 260.0f);
        Reader reader(r.graph);
        for (const char* m : kEventMethods) {
            if (!reparse.count(m)) continue;
            const MethodInfo* mi = MethodNamed(ci, m);
            float ex = 30.0f, ey = nextY;
            if (tr.present)
                for (const GraphNode& n : tr.graph.nodes) if (EventMethodOf(n.type) == m) { ex = n.x; ey = n.y; break; }
            const int ev = r.graph.AddNode(std::string("Event.") + m, ex, ey);
            if (!ev) continue;
            const Split body = SplitStatements(cs, mi->open + 1, mi->close);
            if (GraphNode* en = r.graph.Find(ev)) en->trail = body.tail;
            const int rows = reader.Chain(body.stmts, ev, "then", ex, ey, 1, 0);
            nextY = std::max(nextY, ey + static_cast<float>(rows) * kRowH + 60.0f);
        }
        return r;
    }

    ScriptSource::WriteResult ScriptSource::Write(const std::string& csText, const ScriptGraph& graph, LayoutStorage storage) {
        WriteResult r;
        std::string text = StripTrailer(csText);
        const ClassInfo ci = ScanClass(text, graph.name);
        if (!ci.found) { r.error = "The file has no class '" + graph.name + "' that derives from Script."; return r; }
        RegisterUserFunctions(text, ci, nullptr);

        const GeneratedCode gen = graph.GenerateCSharp();
        r.diagnostics = gen.diagnostics;

        struct Edit { size_t begin = 0, end = 0; std::string text; };
        std::vector<Edit> edits;
        std::vector<std::string> inserted;   // methods that did not exist yet, in order

        const size_t unit = 4;
        auto bodyText = [&](const GeneratedCode::Body& body, size_t methodIndent) {
            std::string out;
            for (const std::string& line : body.lines) {
                if (line.empty()) { out += "\n"; continue; }
                size_t lead = 0;
                while (lead < line.size() && line[lead] == ' ') ++lead;
                const long target = static_cast<long>(methodIndent + unit) + static_cast<long>(lead) - 8;
                out += std::string(static_cast<size_t>(std::max(0L, target)), ' ') + line.substr(lead) + "\n";
            }
            return out;
            };

        for (const char* m : kEventMethods) {
            bool graphHasEvent = false;
            for (const GraphNode& n : graph.nodes) if (EventMethodOf(n.type) == m) graphHasEvent = true;
            if (!graphHasEvent) continue;
            const auto it = gen.bodies.find(m);
            const GeneratedCode::Body empty;
            const GeneratedCode::Body& body = it == gen.bodies.end() ? empty : it->second;
            const MethodInfo* mi = MethodNamed(ci, m);
            if (mi) {
                std::string inside;
                const std::string indent(mi->indent, ' ');
                if (body.lines.empty()) inside = "{\n\n" + indent + "}";
                else                    inside = "{\n" + bodyText(body, mi->indent) + indent + "}";
                edits.push_back({ mi->open, mi->close + 1, inside });
            }
            else if (!body.lines.empty()) {
                const std::string indent(ci.indent + unit, ' ');
                inserted.push_back("\n" + indent + "void " + m + "()\n" + indent + "{\n" + bodyText(body, ci.indent + unit) + indent + "}\n");
            }
        }
        if (!inserted.empty()) {
            // before the line holding the class's closing brace
            const size_t ls = LineStart(text, ci.close);
            bool onlyWs = true;
            for (size_t k = ls; k < ci.close; ++k) if (!IsSpace(text[k])) onlyWs = false;
            const size_t at = onlyWs ? ls : ci.close;
            std::string add;
            for (const std::string& s : inserted) add += s;
            if (!onlyWs) add = "\n" + add;
            edits.push_back({ at, at, add });
        }
        std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.begin > b.begin; });
        for (const Edit& e : edits) text.replace(e.begin, e.end - e.begin, e.text);

        // the layout line
        const ClassInfo after = ScanClass(text, graph.name);
        json hashes = json::object();
        for (const char* m : kEventMethods)
            if (const MethodInfo* mi = MethodNamed(after, m)) {
                bool graphHasEvent = false;
                for (const GraphNode& n : graph.nodes) if (EventMethodOf(n.type) == m) graphHasEvent = true;
                if (graphHasEvent) hashes[m] = HashText(BodyText(text, *mi));
            }
        if (!text.empty() && text.back() != '\n') text += '\n';
        json doc = json::object();
        doc["graph"] = graph.ToJson();
        doc["hashes"] = std::move(hashes);
        r.layout = doc.dump();
        r.text = storage == LayoutStorage::Embedded ? text + kTrailer + r.layout + "\n" : text;

        // which lines belong to which node
        for (const auto& [method, body] : gen.bodies) {
            const MethodInfo* mi = MethodNamed(after, method);
            if (!mi || body.lines.empty()) continue;
            int line = 0;
            for (size_t k = 0; k < mi->open; ++k) if (r.text[k] == '\n') ++line;
            for (const auto& [node, ls] : body.nodeLines)
                for (const int l : ls) r.nodeLines[node].push_back(line + 1 + l);
        }
        for (auto& [node, ls] : r.nodeLines) { std::sort(ls.begin(), ls.end()); ls.erase(std::unique(ls.begin(), ls.end()), ls.end()); }
        r.ok = true;
        return r;
    }

} // namespace Sage