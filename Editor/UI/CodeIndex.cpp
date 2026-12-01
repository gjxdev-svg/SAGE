#include "UI/CodeIndex.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace Sage {

    namespace {

        // ---- tokens -----------------------------------------------------------------------------------------------------
        struct Token {
            std::string_view text;
            size_t           offset = 0;
            int              line = 1;
            bool             word = false;   // identifier or keyword
            bool             literal = false;
            std::string      doc;            // /// comment lines right above this token

            bool Is(std::string_view s) const { return !literal && text == s; }
        };

        bool IsWordStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
        bool IsWordChar(char c) { return IsWordStart(c) || std::isdigit(static_cast<unsigned char>(c)); }

        class Lexer {
        public:
            explicit Lexer(std::string_view source) : s(source) {}

            std::vector<Token> Run() {
                if (s.rfind("\xEF\xBB\xBF", 0) == 0) i = 3;
                Code(false);
                return std::move(out);
            }

        private:
            char At(size_t k) const { return k < s.size() ? s[k] : '\0'; }

            void Count(size_t to) {
                for (; i < to && i < s.size(); ++i)
                    if (s[i] == '\n') ++line;
                i = std::min(to, s.size());
            }

            void Push(size_t length, bool word, bool literal) {
                Token t;
                t.text = s.substr(i, length);
                t.offset = i;
                t.line = line;
                t.word = word;
                t.literal = literal;
                t.doc = std::move(doc);
                doc.clear();
                out.push_back(std::move(t));
                Count(i + length);
            }

            // Reads code. inHole: stops at the } (or the : of a format) that ends a {hole} of a $"..." string.
            void Code(bool inHole) {
                int depth = 0;
                while (i < s.size()) {
                    const char c = s[i];
                    if (inHole && depth == 0 && (c == '}' || (c == ':' && At(i + 1) != ':'))) return;
                    if (std::isspace(static_cast<unsigned char>(c))) {
                        Count(i + 1);
                    }
                    else if (c == '/' && At(i + 1) == '/') {
                        size_t end = s.find('\n', i);
                        if (end == std::string_view::npos) end = s.size();
                        if (At(i + 2) == '/' && At(i + 3) != '/') {
                            doc += std::string(s.substr(i + 3, end - i - 3));
                            doc += '\n';
                        }
                        Count(end);
                    }
                    else if (c == '/' && At(i + 1) == '*') {
                        const size_t end = s.find("*/", i + 2);
                        Count(end == std::string_view::npos ? s.size() : end + 2);
                    }
                    else if (c == '#') {   // preprocessor line
                        const size_t end = s.find('\n', i);
                        Count(end == std::string_view::npos ? s.size() : end);
                    }
                    else if (c == '"' || ((c == '$' || c == '@') && (At(i + 1) == '"' || ((At(i + 1) == '$' || At(i + 1) == '@') && At(i + 2) == '"')))) {
                        String();
                    }
                    else if (c == '\'') {
                        size_t j = i + 1;
                        while (j < s.size() && s[j] != '\'' && s[j] != '\n') j += s[j] == '\\' ? 2 : 1;
                        Push(std::min(j + 1, s.size()) - i, false, true);
                    }
                    else if (std::isdigit(static_cast<unsigned char>(c))) {
                        size_t j = i + 1;
                        while (j < s.size() && (IsWordChar(s[j]) || (s[j] == '.' && std::isdigit(static_cast<unsigned char>(At(j + 1)))))) ++j;
                        Push(j - i, false, true);
                    }
                    else if (IsWordStart(c) || (c == '@' && IsWordStart(At(i + 1)))) {
                        if (c == '@') Count(i + 1);
                        size_t j = i + 1;
                        while (j < s.size() && IsWordChar(s[j])) ++j;
                        Push(j - i, true, false);
                    }
                    else {
                        if (c == '{' || c == '(' || c == '[') ++depth;
                        if (c == '}' || c == ')' || c == ']') --depth;
                        const std::string_view two = s.substr(i, 2);
                        const bool pair = two == "=>" || two == "==" || two == "!=" || two == "<=";
                        Push(pair ? 2 : 1, false, false);
                    }
                }
            }

            // Plain, verbatim, raw and interpolated strings. The code inside {holes} is read as code.
            void String() {
                bool verbatim = false, interpolated = false;
                const size_t start = i;
                while (At(i) == '$' || At(i) == '@') {
                    (At(i) == '$' ? interpolated : verbatim) = true;
                    ++i;
                }
                size_t quotes = 0;
                while (At(i + quotes) == '"') ++quotes;
                const int startLine = line;
                auto literal = [&] {
                    Token t;
                    t.text = s.substr(start, 1);
                    t.offset = start;
                    t.line = startLine;
                    t.literal = true;
                    out.push_back(std::move(t));
                    };
                if (quotes >= 3) {   // raw string: ends with as many quotes
                    const std::string end(quotes, '"');
                    const size_t close = s.find(end, i + quotes);
                    Count(close == std::string_view::npos ? s.size() : close + quotes);
                    literal();
                    return;
                }
                ++i;
                while (i < s.size()) {
                    const char c = s[i];
                    if (c == '"') {
                        if (verbatim && At(i + 1) == '"') { i += 2; continue; }
                        ++i;
                        break;
                    }
                    if (c == '\\' && !verbatim) { i += 2; continue; }
                    if (c == '\n') {
                        if (!verbatim) break;   // not closed
                        ++line;
                    }
                    if (interpolated && c == '{') {
                        if (At(i + 1) == '{') { i += 2; continue; }
                        ++i;
                        Code(true);
                        while (i < s.size() && s[i] != '}' && s[i] != '"' && s[i] != '\n') ++i;   // the format
                        if (At(i) == '}') ++i;
                        continue;
                    }
                    ++i;
                }
                i = std::min(i, s.size());
                literal();
            }

            std::string_view   s;
            size_t             i = 0;
            int                line = 1;
            std::string        doc;
            std::vector<Token> out;
        };

        bool IsKeyword(std::string_view w) {
            static const std::set<std::string_view> words = {
                "abstract", "as", "async", "await", "base", "bool", "break", "byte", "case", "catch", "char", "checked", "class",
                "const", "continue", "decimal", "default", "delegate", "do", "double", "else", "enum", "event", "explicit",
                "extern", "false", "finally", "fixed", "float", "for", "foreach", "goto", "if", "implicit", "in", "int",
                "interface", "internal", "is", "lock", "long", "namespace", "new", "null", "object", "operator", "out", "override",
                "params", "private", "protected", "public", "readonly", "record", "ref", "return", "sbyte", "sealed", "short",
                "sizeof", "stackalloc", "static", "string", "struct", "switch", "this", "throw", "true", "try", "typeof", "uint",
                "ulong", "unchecked", "unsafe", "ushort", "using", "var", "virtual", "void", "volatile", "when", "while", "partial",
                "where", "nameof", "not", "and", "or" };
            return words.count(w) > 0;
        }
        bool IsTypeKeyword(const Token& t) {
            return t.Is("class") || t.Is("struct") || t.Is("interface") || t.Is("enum") || t.Is("record");
        }

        std::string Collapse(std::string_view s) {
            std::string out;
            bool space = false;
            for (char c : s) {
                if (std::isspace(static_cast<unsigned char>(c))) { space = !out.empty(); continue; }
                if (space && out.back() != '(' && c != ')') out += ' ';
                space = false;
                out += c;
            }
            return out;
        }

        // "/// <summary>...</summary>" -> readable lines.
        std::string PlainDoc(const std::string& xml) {
            std::string out;
            for (size_t i = 0; i < xml.size();) {
                if (xml[i] == '<') {
                    const size_t end = xml.find('>', i);
                    if (end == std::string::npos) { out += xml.substr(i); break; }
                    const std::string tag = xml.substr(i + 1, end - i - 1);
                    auto attribute = [&](const char* key) {
                        const std::string find = std::string(key) + "=\"";
                        const size_t a = tag.find(find);
                        if (a == std::string::npos) return std::string();
                        const size_t b = tag.find('"', a + find.size());
                        return b == std::string::npos ? std::string() : tag.substr(a + find.size(), b - a - find.size());
                        };
                    if (tag.rfind("see", 0) == 0) out += attribute("cref") + attribute("langword");
                    else if (tag.rfind("paramref", 0) == 0) out += attribute("name");
                    else if (tag.rfind("param ", 0) == 0) out += "\n" + attribute("name") + ": ";
                    else if (tag.rfind("returns", 0) == 0) out += "\nReturns: ";
                    else if (tag.rfind("br", 0) == 0 || tag.rfind("para", 0) == 0) out += "\n";
                    i = end + 1;
                }
                else if (xml.compare(i, 4, "&lt;") == 0) { out += '<'; i += 4; }
                else if (xml.compare(i, 4, "&gt;") == 0) { out += '>'; i += 4; }
                else if (xml.compare(i, 5, "&amp;") == 0) { out += '&'; i += 5; }
                else out += xml[i++];
            }
            std::string tidy;
            size_t start = 0;
            while (start <= out.size()) {
                size_t end = out.find('\n', start);
                if (end == std::string::npos) end = out.size();
                const std::string line = Collapse(std::string_view(out).substr(start, end - start));
                if (!line.empty()) tidy += (tidy.empty() ? "" : "\n") + line;
                start = end + 1;
            }
            return tidy;
        }

        // ---- declarations -----------------------------------------------------------------------------------------------
        class Parser {
        public:
            Parser(std::string_view source, const std::vector<Token>& tokens, const std::filesystem::path& file, bool engine,
                std::vector<CodeSymbol>& out)
                : m_source(source), t(tokens), m_file(file), m_engine(engine), m_out(out) {
            }

            void Run() {
                while (i < t.size()) Body("", true, false);
            }

        private:
            bool Is(size_t k, std::string_view s) const { return k < t.size() && t[k].Is(s); }

            // i is on an opening bracket: moves past its partner.
            void SkipGroup() {
                int depth = 0;
                do {
                    if (Is(i, "{") || Is(i, "(") || Is(i, "[")) ++depth;
                    else if (Is(i, "}") || Is(i, ")") || Is(i, "]")) --depth;
                    ++i;
                } while (i < t.size() && depth > 0);
            }

            // Moves past the next ';' that is not inside brackets. Stops before a '}' that closes the surrounding block.
            void SkipStatement() {
                while (i < t.size()) {
                    if (Is(i, "{") || Is(i, "(") || Is(i, "[")) { SkipGroup(); continue; }
                    if (Is(i, "}")) return;
                    if (Is(i++, ";")) return;
                }
            }

            void Add(CodeSymbol s) {
                if (m_engine && !s.isPublic) return;
                s.file = m_file;
                s.engine = m_engine;
                m_out.push_back(std::move(s));
            }

            void Body(const std::string& container, bool containerPublic, bool isInterface) {
                while (i < t.size()) {
                    if (Is(i, "}")) { ++i; return; }
                    if (Is(i, ";")) { ++i; continue; }
                    Member(container, containerPublic, isInterface);
                }
            }

            // The type named by the tokens [a, b): the last name outside <...>.
            std::string TypeName(size_t a, size_t b) const {
                std::string name;
                int angle = 0;
                for (size_t k = a; k < b; ++k) {
                    if (Is(k, "<")) ++angle;
                    else if (Is(k, ">")) --angle;
                    else if (angle == 0 && t[k].word) name = std::string(t[k].text);
                }
                return name;
            }

            std::string Signature(size_t first, size_t end) const {
                static const std::set<std::string_view> hidden = { "public", "static", "readonly", "partial", "sealed", "unsafe", "virtual", "override", "abstract" };
                while (first < end && t[first].word && hidden.count(t[first].text)) ++first;
                if (first >= end) return "";
                const size_t from = t[first].offset;
                const size_t to = end < t.size() ? t[end].offset : m_source.size();
                return Collapse(m_source.substr(from, to - from));
            }

            void Member(const std::string& container, bool containerPublic, bool isInterface) {
                std::string doc = t[i].doc;
                while (Is(i, "[")) {   // attributes
                    SkipGroup();
                    if (i < t.size() && doc.empty()) doc = t[i].doc;
                }
                const size_t head = i;
                int depth = 0;
                for (; i < t.size(); ++i) {
                    if (Is(i, "(") || Is(i, "[")) ++depth;
                    else if (Is(i, ")") || Is(i, "]")) --depth;
                    else if (depth <= 0 && (Is(i, "{") || Is(i, ";") || Is(i, "=>") || Is(i, "=") || Is(i, "}"))) break;
                }
                const size_t end = i;
                if (end == head) {
                    if (Is(i, "{")) SkipGroup();
                    else if (!Is(i, "}")) ++i;
                    return;
                }
                if (Is(head, "using") || Is(head, "extern") || (Is(head, "global") && Is(head + 1, "using"))) {
                    SkipStatement();
                    return;
                }

                bool isPublic = isInterface;
                size_t paren = end, keyword = end;
                for (size_t k = head; k < end; ++k) {
                    if (Is(k, "public") || Is(k, "protected")) isPublic = true;
                    if (Is(k, "namespace")) {
                        if (Is(i, "{")) { ++i; Body(container, containerPublic, false); }
                        else ++i;
                        return;
                    }
                    if (paren == end && Is(k, "(")) paren = k;
                    if (paren == end && keyword == end && IsTypeKeyword(t[k])) keyword = k;
                }

                CodeSymbol s;
                s.container = container;
                s.doc = PlainDoc(doc);
                s.isPublic = isPublic && containerPublic;

                if (keyword != end) {   // class, struct, record, interface, enum
                    size_t n = keyword + 1;
                    while (n < end && (Is(n, "struct") || Is(n, "class"))) ++n;
                    if (n >= end || !t[n].word) { if (Is(i, "{")) SkipGroup(); else SkipStatement(); return; }
                    s.kind = CodeSymbol::Kind::Type;
                    s.name = std::string(t[n].text);
                    s.container.clear();
                    s.type = s.name;
                    s.line = t[n].line;
                    s.signature = Signature(head, end);
                    int d = 0;
                    for (size_t k = n + 1; k < end; ++k) {
                        if (Is(k, "(")) ++d;
                        else if (Is(k, ")")) --d;
                        else if (d == 0 && Is(k, ":")) {
                            size_t stop = k + 1;
                            while (stop < end && !Is(stop, ",") && !Is(stop, "(") && !Is(stop, "where")) ++stop;
                            s.base = TypeName(k + 1, stop);
                            break;
                        }
                    }
                    const std::string name = s.name;
                    const bool open = s.isPublic;
                    Add(std::move(s));
                    if (Is(keyword, "record") && paren != end) RecordParameters(paren, end, name, open);
                    const bool isEnum = Is(keyword, "enum"), asInterface = Is(keyword, "interface");
                    if (Is(i, "{")) {
                        ++i;
                        if (isEnum) Enum(name, open);
                        else Body(name, open, asInterface);
                    }
                    else {
                        SkipStatement();
                    }
                    return;
                }

                const bool method = paren != end && paren > head && (t[paren - 1].word || Is(paren - 1, ">"));
                if (method) {
                    size_t n = paren - 1;
                    if (Is(n, ">")) {   // generic method: Name<T>(
                        int angle = 0;
                        while (n > head) {
                            if (Is(n, ">")) ++angle;
                            if (Is(n, "<") && --angle == 0) break;
                            --n;
                        }
                        if (n > head) --n;
                    }
                    bool isOperator = false;
                    for (size_t k = head; k < paren; ++k) isOperator |= Is(k, "operator");
                    if (!container.empty() && !isOperator && t[n].word && t[n].text != container) {
                        s.kind = CodeSymbol::Kind::Method;
                        s.name = std::string(t[n].text);
                        s.type = TypeName(head, n);
                        s.line = t[n].line;
                        s.signature = Signature(head, end);
                        Add(std::move(s));
                    }
                    if (Is(i, "{")) SkipGroup();
                    else SkipStatement();
                    return;
                }

                // A property or a field (possibly several: int a, b;)
                std::vector<size_t> names;
                size_t firstName = end;
                {
                    int angle = 0, d = 0;
                    for (size_t k = head; k < end; ++k) {
                        if (Is(k, "<")) ++angle;
                        else if (Is(k, ">")) --angle;
                        else if (Is(k, "(") || Is(k, "[")) ++d;
                        else if (Is(k, ")") || Is(k, "]")) --d;
                        else if (angle == 0 && d == 0 && Is(k, ",")) {
                            if (firstName == end && k > head) firstName = k - 1;
                            if (k + 1 < end && t[k + 1].word) names.push_back(k + 1);
                        }
                    }
                    if (firstName == end) firstName = end - 1;
                    names.insert(names.begin(), firstName);
                }
                const bool property = Is(i, "{") || Is(i, "=>");
                const bool usable = !container.empty() && firstName > head && t[firstName].word;
                const std::string type = usable ? TypeName(head, firstName) : std::string();
                auto addNamed = [&](size_t n, const std::string& signature) {
                    CodeSymbol f = s;
                    f.kind = property ? CodeSymbol::Kind::Property : CodeSymbol::Kind::Field;
                    f.name = std::string(t[n].text);
                    f.type = type;
                    f.line = t[n].line;
                    f.signature = signature;
                    Add(std::move(f));
                    };

                if (Is(i, "{")) {
                    if (usable) addNamed(firstName, Signature(head, end));
                    SkipGroup();
                    if (Is(i, "=")) SkipStatement();
                    return;
                }
                if (Is(i, "=>")) {
                    if (usable) addNamed(firstName, Signature(head, end));
                    SkipStatement();
                    return;
                }
                // field: read to the ';', picking up further names after initializers
                size_t stop = i;
                while (stop < t.size() && !Is(stop, ";") && !Is(stop, "}")) {
                    if (Is(stop, "{") || Is(stop, "(") || Is(stop, "[")) { const size_t back = i; i = stop; SkipGroup(); stop = i; i = back; continue; }
                    if (Is(stop, ",") && stop + 2 < t.size() && t[stop + 1].word && (Is(stop + 2, "=") || Is(stop + 2, ",") || Is(stop + 2, ";")))
                        names.push_back(stop + 1);
                    ++stop;
                }
                if (usable) {
                    std::string written = Signature(head, stop);
                    if (written.size() > 80) written = Signature(head, end);
                    std::set<size_t> seen;
                    for (size_t n : names)
                        if (seen.insert(n).second) addNamed(n, names.size() > 1 ? type + " " + std::string(t[n].text) : written);
                }
                SkipStatement();
            }

            // record struct Entity(ulong Id): the parameters are properties.
            void RecordParameters(size_t paren, size_t end, const std::string& type, bool open) {
                size_t start = paren + 1;
                int depth = 0;
                for (size_t k = paren + 1; k < end; ++k) {
                    if (Is(k, "(") || Is(k, "<")) ++depth;
                    if (Is(k, ">")) --depth;
                    const bool last = Is(k, ")") && depth == 0;
                    if (Is(k, ")") && !last) --depth;
                    if (!last && !(depth == 0 && Is(k, ","))) continue;
                    if (k > start + 1 && t[k - 1].word) {
                        CodeSymbol p;
                        p.kind = CodeSymbol::Kind::Property;
                        p.name = std::string(t[k - 1].text);
                        p.container = type;
                        p.type = TypeName(start, k - 1);
                        p.line = t[k - 1].line;
                        p.signature = Signature(start, k);
                        p.isPublic = open;
                        Add(std::move(p));
                    }
                    start = k + 1;
                    if (last) break;
                }
            }

            void Enum(const std::string& type, bool open) {
                while (i < t.size()) {
                    if (Is(i, "}")) { ++i; return; }
                    std::string doc = t[i].doc;
                    while (Is(i, "[")) SkipGroup();
                    if (i < t.size() && t[i].word) {
                        CodeSymbol v;
                        v.kind = CodeSymbol::Kind::EnumValue;
                        v.name = std::string(t[i].text);
                        v.container = type;
                        v.type = type;
                        v.line = t[i].line;
                        v.signature = type + "." + v.name;
                        v.doc = PlainDoc(doc);
                        v.isPublic = open;
                        Add(std::move(v));
                    }
                    while (i < t.size() && !Is(i, ",") && !Is(i, "}")) {
                        if (Is(i, "(") || Is(i, "[") || Is(i, "{")) SkipGroup();
                        else ++i;
                    }
                    if (Is(i, ",")) ++i;
                }
            }

            std::string_view          m_source;
            const std::vector<Token>& t;
            std::filesystem::path     m_file;
            bool                      m_engine;
            std::vector<CodeSymbol>& m_out;
            size_t                    i = 0;
        };

        // ---- looking a word up ------------------------------------------------------------------------------------------
        // The symbols that are visible: those of the text being edited (fresh) and those of every other file.
        struct Visible {
            std::vector<const CodeSymbol*> all;

            const CodeSymbol* Type(std::string_view name) const {
                for (const CodeSymbol* s : all)
                    if (s->kind == CodeSymbol::Kind::Type && s->name == name) return s;
                return nullptr;
            }
            // Members called `name` of a type or of what it is based on.
            std::vector<const CodeSymbol*> Members(std::string type, std::string_view name) const {
                std::vector<const CodeSymbol*> found;
                for (int level = 0; level < 8 && !type.empty() && found.empty(); ++level) {
                    for (const CodeSymbol* s : all)
                        if (s->kind != CodeSymbol::Kind::Type && s->container == type && s->name == name) found.push_back(s);
                    const CodeSymbol* t = Type(type);
                    type = t ? t->base : "";
                }
                return found;
            }
        };

        class Lookup {
        public:
            Lookup(const std::vector<Token>& tokens, const Visible& visible) : t(tokens), v(visible) {}

            std::vector<CodeSymbol> At(size_t i, int depth = 0) const {
                std::vector<CodeSymbol> out;
                if (depth > 6 || !t[i].word) return out;
                const std::string_view name = t[i].text;
                auto take = [&](const std::vector<const CodeSymbol*>& list) {
                    for (const CodeSymbol* s : list) out.push_back(*s);
                    return !out.empty();
                    };

                size_t dot = i;   // the "." in front of the name, if any
                if (i >= 1 && t[i - 1].Is(".")) dot = i - 1;
                if (dot != i) {
                    size_t before = dot;
                    if (before >= 1 && (t[before - 1].Is("?") || t[before - 1].Is("!"))) --before;
                    if (before == 0) return out;
                    bool guess = false;
                    const std::string type = TypeOf(before - 1, depth + 1, guess);
                    if (!type.empty()) {
                        take(v.Members(type, name));
                        return out;
                    }
                    if (guess) {   // a variable whose type is not written down: any engine member of that name, objects first
                        for (const CodeSymbol* s : v.all)
                            if (s->engine && s->kind != CodeSymbol::Kind::Type && s->name == name && s->container == "Entity") out.push_back(*s);
                        if (out.empty())
                            for (const CodeSymbol* s : v.all)
                                if (s->engine && s->kind != CodeSymbol::Kind::Type && s->name == name) out.push_back(*s);
                    }
                    return out;
                }

                if (IsKeyword(name)) return out;
                const bool called = i + 1 < t.size() && (t[i + 1].Is("(") || t[i + 1].Is("<"));
                const bool declaredType = i >= 1 && t[i - 1].Is("new");
                if (!declaredType && !called) {
                    CodeSymbol local;
                    if (Local(i, name, local, depth)) return { local };
                }
                if (!declaredType) {
                    for (const std::string& type : EnclosingTypes(i))
                        if (take(v.Members(type, name))) return out;
                    if (take(v.Members("Api", name))) return out;   // game scripts see these without writing anything in front
                }
                if (const CodeSymbol* type = v.Type(name)) return { *type };
                return out;
            }

        private:
            // The type of the expression that ends at token i ("" = not known; guess: it is a variable worth guessing about).
            std::string TypeOf(size_t i, int depth, bool& guess) const {
                if (depth > 6) return "";
                const Token& k = t[i];
                if (k.Is("this") || k.Is("base")) {
                    const std::vector<std::string> types = EnclosingTypes(i);
                    if (types.empty()) return "";
                    if (k.Is("this")) return types.front();
                    const CodeSymbol* own = v.Type(types.front());
                    return own ? own->base : "";
                }
                if (k.word) {
                    if (k.text == "Actions") return "Actions";
                    const std::vector<CodeSymbol> found = At(i, depth + 1);
                    if (found.empty()) {
                        guess = !k.text.empty() && !std::isupper(static_cast<unsigned char>(k.text.front()));
                        return "";
                    }
                    guess = found.front().type.empty() || found.front().type == "var";
                    return guess ? "" : found.front().type;
                }
                if (k.Is(")")) {   // the result of a call
                    size_t open = i;
                    int level = 0;
                    while (open > 0) {
                        if (t[open].Is(")")) ++level;
                        if (t[open].Is("(") && --level == 0) break;
                        --open;
                    }
                    if (open == 0 || !t[open - 1].word) return "";
                    if (open >= 2 && t[open - 2].Is("new")) return std::string(t[open - 1].text);
                    const std::vector<CodeSymbol> found = At(open - 1, depth + 1);
                    return found.empty() ? "" : found.front().type;
                }
                if (k.Is("]")) guess = true;
                return "";
            }

            bool OpensType(size_t brace, std::string& name) const {
                for (size_t k = brace; k > 0; --k) {
                    const Token& x = t[k - 1];
                    if (x.Is("{") || x.Is("}") || x.Is(";")) return false;
                    if (IsTypeKeyword(x)) {
                        size_t n = k;
                        while (n < brace && (t[n].Is("struct") || t[n].Is("class"))) ++n;
                        if (n >= brace || !t[n].word) return false;
                        name = std::string(t[n].text);
                        return true;
                    }
                }
                return false;
            }

            // The braces that are open at token i, outermost first.
            std::vector<size_t> OpenBraces(size_t i) const {
                std::vector<size_t> open;
                for (size_t k = 0; k < i; ++k) {
                    if (t[k].Is("{")) open.push_back(k);
                    else if (t[k].Is("}") && !open.empty()) open.pop_back();
                }
                return open;
            }

            // The classes around token i, innermost first.
            std::vector<std::string> EnclosingTypes(size_t i) const {
                std::vector<std::string> out;
                std::string name;
                const std::vector<size_t> open = OpenBraces(i);
                for (auto it = open.rbegin(); it != open.rend(); ++it)
                    if (OpensType(*it, name)) out.push_back(name);
                return out;
            }

            // A parameter or local variable of the method around token i.
            bool Local(size_t i, std::string_view name, CodeSymbol& out, int depth) const {
                std::string unused;
                size_t body = i;
                bool inBody = false;
                for (size_t brace : OpenBraces(i)) {
                    bool container = OpensType(brace, unused);
                    for (size_t k = brace; !container && k > 0 && !t[k - 1].Is("{") && !t[k - 1].Is("}") && !t[k - 1].Is(";"); --k)
                        container = t[k - 1].Is("namespace");
                    if (!container) { body = brace; inBody = true; break; }
                }
                size_t start = inBody ? body : i;
                while (start > 0 && !t[start - 1].Is(";") && !t[start - 1].Is("{") && !t[start - 1].Is("}")) --start;

                static const std::set<std::string_view> notTypes = { "return", "new", "else", "in", "await", "throw", "case", "is",
                                                                    "as", "goto", "yield", "and", "or", "not" };
                for (size_t k = std::min(i + 1, t.size()); k-- > start + 1;) {
                    if (!t[k].word || t[k].text != name) continue;
                    const Token& before = t[k - 1];
                    const bool typed = (before.word && !notTypes.count(before.text)) || before.Is(">") || before.Is("]") || before.Is("?");
                    if (!typed || k + 1 >= t.size()) continue;
                    const Token& after = t[k + 1];
                    if (!(after.Is("=") || after.Is(";") || after.Is(",") || after.Is(")") || after.Is("in"))) continue;
                    if (!inBody) {   // outside a method body only parameters are local; the rest are the class's own members
                        int level = 0;
                        for (size_t p = start; p < k; ++p) {
                            if (t[p].Is("(")) ++level;
                            if (t[p].Is(")")) --level;
                        }
                        if (level <= 0) continue;
                    }
                    size_t type = k - 1;
                    while (type > start && !t[type].word) --type;
                    if (before.Is(">")) {   // List<Entity> name
                        int angle = 0;
                        for (type = k - 1; type > start; --type) {
                            if (t[type].Is(">")) ++angle;
                            if (t[type].Is("<") && --angle == 0) break;
                        }
                        if (type > start) --type;
                    }
                    out.kind = CodeSymbol::Kind::Local;
                    out.name = std::string(name);
                    out.type = std::string(t[type].text);
                    out.line = t[k].line;
                    if (out.type == "var" && after.Is("=")) {   // var player = Find("Player");
                        size_t end = k + 2;
                        int level = 0;
                        while (end < t.size() && !(level <= 0 && (t[end].Is(";") || t[end].Is(",")))) {
                            if (t[end].Is("(") || t[end].Is("[") || t[end].Is("{")) ++level;
                            if (t[end].Is(")") || t[end].Is("]") || t[end].Is("}")) --level;
                            ++end;
                        }
                        bool guess = false;
                        std::string inferred;
                        if (k + 3 < end && t[k + 2].Is("new") && t[k + 3].word) inferred = std::string(t[k + 3].text);
                        else if (end > k + 2) inferred = TypeOf(end - 1, depth + 1, guess);
                        if (!inferred.empty()) out.type = inferred;
                    }
                    out.signature = (out.type.empty() ? std::string("var") : out.type) + " " + out.name;
                    return true;
                }
                return false;
            }

            const std::vector<Token>& t;
            const Visible& v;
        };

        std::string Trim(std::string_view s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
            return std::string(s);
        }

    } // namespace

    void CodeIndex::Clear() { m_symbols.clear(); }

    void CodeIndex::AddSource(const std::filesystem::path& file, std::string_view text, bool engine) {
        const std::vector<Token> tokens = Lexer(text).Run();
        Parser(text, tokens, file, engine, m_symbols).Run();
    }

    void CodeIndex::AddControls(const std::filesystem::path& file, std::string_view text) {
        CodeSymbol group;
        group.kind = CodeSymbol::Kind::Type;
        group.name = group.type = "Actions";
        group.signature = "class Actions";
        group.doc = "Your input actions, set up in the Input Actions window.";
        group.file = file;
        group.line = 1;
        group.isPublic = group.engine = true;
        m_symbols.push_back(group);

        std::string notes;
        int number = 0;
        for (size_t start = 0; start < text.size();) {
            size_t end = text.find('\n', start);
            if (end == std::string_view::npos) end = text.size();
            std::string line = Trim(text.substr(start, end - start));
            start = end + 1;
            ++number;
            if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
            if (line.empty()) { notes.clear(); continue; }
            if (line[0] == '#') { notes += (notes.empty() ? "" : "\n") + Trim(std::string_view(line).substr(1)); continue; }
            if (const size_t comment = line.find(" #"); comment != std::string::npos) line = Trim(std::string_view(line).substr(0, comment));
            const size_t equals = line.find('=');
            if (line.front() == '[' || equals == std::string::npos) { notes.clear(); continue; }

            std::string name = Trim(std::string_view(line).substr(0, equals)), kind;
            const std::string inputs = Trim(std::string_view(line).substr(equals + 1));
            if (const size_t open = name.find('('); open != std::string::npos && name.back() == ')') {
                kind = Trim(std::string_view(name).substr(open + 1, name.size() - open - 2));
                name = Trim(std::string_view(name).substr(0, open));
            }
            for (char& c : kind) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (kind.empty()) {   // the same guess the C# build makes
                bool two = false, three = false, axis = false;
                for (size_t a = 0; a < inputs.size();) {
                    size_t b = inputs.find(',', a);
                    if (b == std::string::npos) b = inputs.size();
                    std::string input = Trim(std::string_view(inputs).substr(a, b - a));
                    for (char& c : input) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    three |= input.rfind("forward:", 0) == 0 || input.rfind("backward:", 0) == 0;
                    two |= input.rfind("up:", 0) == 0 || input.rfind("down:", 0) == 0 || input.rfind("left:", 0) == 0 ||
                        input.rfind("right:", 0) == 0 || input == "pad:leftstick" || input == "pad:rightstick";
                    axis |= input.size() > 1 && (input[0] == '-' || input[0] == '+');
                    a = b + 1;
                }
                kind = three ? "3d" : two ? "2d" : axis ? "axis" : "button";
            }
            CodeSymbol a;
            a.kind = CodeSymbol::Kind::Action;
            a.name = name;
            a.container = "Actions";
            a.type = kind == "axis" ? "AxisAction" : kind == "2d" ? "Vector2Action" : kind == "3d" ? "Vector3Action" : "ButtonAction";
            a.signature = a.type + " Actions." + name;
            a.doc = notes + (notes.empty() ? "" : "\n") + "Inputs: " + (inputs.empty() ? "none yet" : inputs);
            a.file = file;
            a.line = number;
            a.isPublic = a.engine = true;
            m_symbols.push_back(std::move(a));
            notes.clear();
        }
    }

    std::vector<CodeSymbol> CodeIndex::Resolve(const std::filesystem::path& file, std::string_view text, size_t offset,
        size_t* begin, size_t* end) const {
        const std::vector<Token> tokens = Lexer(text).Run();
        size_t found = tokens.size();
        for (size_t k = 0; k < tokens.size(); ++k)
            if (tokens[k].word && offset >= tokens[k].offset && offset < tokens[k].offset + tokens[k].text.size()) { found = k; break; }
        if (found == tokens.size()) return {};
        if (begin) *begin = tokens[found].offset;
        if (end) *end = tokens[found].offset + tokens[found].text.size();

        std::vector<CodeSymbol> own;
        Visible visible;
        const std::filesystem::path here = file.lexically_normal();
        const bool isCode = here.extension() == ".cs";
        bool engine = false;
        for (const CodeSymbol& s : m_symbols)
            if (s.file.lexically_normal() == here) engine = engine || s.engine;
        if (isCode) Parser(text, tokens, file, false, own).Run();
        for (CodeSymbol& s : own) {
            s.engine = engine;
            visible.all.push_back(&s);
        }
        for (const CodeSymbol& s : m_symbols)
            if (!isCode || s.file.lexically_normal() != here) visible.all.push_back(&s);

        std::vector<CodeSymbol> result = Lookup(tokens, visible).At(found);
        for (CodeSymbol& s : result)
            if (s.kind == CodeSymbol::Kind::Local) { s.file = file; s.engine = engine; }
        return result;
    }

} // namespace Sage