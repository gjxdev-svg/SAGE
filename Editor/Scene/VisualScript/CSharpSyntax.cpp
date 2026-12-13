// Put this file in Editor/Scene/VisualScript/CSharpSyntax.cpp
#include "Scene/VisualScript/CSharpSyntax.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>

namespace Sage::Cs {

    namespace {

        bool IsIdentStart(unsigned char c) { return std::isalpha(c) || c == '_' || c >= 0x80; }
        bool IsIdentChar(unsigned char c) { return std::isalnum(c) || c == '_' || c >= 0x80; }

        const std::set<std::string>& Keywords() {
            static const std::set<std::string> k = {
                "abstract", "as", "base", "bool", "break", "byte", "case", "catch", "char", "checked", "class", "const", "continue",
                "decimal", "default", "delegate", "do", "double", "else", "enum", "event", "explicit", "extern", "false", "finally",
                "fixed", "float", "for", "foreach", "goto", "if", "implicit", "in", "int", "interface", "internal", "is", "lock",
                "long", "namespace", "new", "null", "object", "operator", "out", "override", "params", "private", "protected",
                "public", "readonly", "ref", "return", "sbyte", "sealed", "short", "sizeof", "stackalloc", "static", "string",
                "struct", "switch", "this", "throw", "true", "try", "typeof", "uint", "ulong", "unchecked", "unsafe", "ushort",
                "using", "virtual", "void", "volatile", "while" };
            return k;
        }

        const std::set<std::string>& TypeKeywords() {
            static const std::set<std::string> k = { "bool", "byte", "char", "decimal", "double", "float", "int", "long", "object",
                "sbyte", "short", "string", "uint", "ulong", "ushort", "void" };
            return k;
        }

        const std::set<std::string>& Modifiers() {
            static const std::set<std::string> k = { "public", "private", "protected", "internal", "static", "readonly", "const", "virtual",
                "override", "abstract", "sealed", "partial", "new", "volatile", "unsafe", "async", "extern", "required", "file" };
            return k;
        }

        // ---- lexer helpers ----------------------------------------------------------------------------------------
        size_t SkipPlainString(const std::string& s, size_t i, size_t to) {   // i at the opening "
            for (++i; i < to; ++i) {
                if (s[i] == '\\') { ++i; continue; }
                if (s[i] == '"') return i + 1;
                if (s[i] == '\n') return i;   // unterminated: stop at the line end
            }
            return to;
        }

        size_t SkipVerbatimString(const std::string& s, size_t i, size_t to) {   // i at the opening "
            for (++i; i < to; ++i) {
                if (s[i] == '"') {
                    if (i + 1 < to && s[i + 1] == '"') { ++i; continue; }
                    return i + 1;
                }
            }
            return to;
        }

        // $"...{expr}..." : braces nest, strings inside the braces may hold quotes
        size_t SkipInterpolated(const std::string& s, size_t i, size_t to, bool verbatim) {   // i at the opening "
            ++i;
            int depth = 0;
            while (i < to) {
                const char c = s[i];
                if (depth == 0) {
                    if (c == '"') {
                        if (verbatim && i + 1 < to && s[i + 1] == '"') { i += 2; continue; }
                        return i + 1;
                    }
                    if (c == '\\' && !verbatim) { i += 2; continue; }
                    if (c == '{') { if (i + 1 < to && s[i + 1] == '{') { i += 2; continue; } depth = 1; ++i; continue; }
                    if (c == '\n' && !verbatim) return i;
                    ++i;
                }
                else {
                    if (c == '"') { i = verbatim ? SkipVerbatimString(s, i, to) : SkipPlainString(s, i, to); continue; }
                    if (c == '{') ++depth;
                    else if (c == '}') --depth;
                    ++i;
                }
            }
            return to;
        }

    } // namespace

    bool IsKeyword(const std::string& w) { return Keywords().count(w) != 0; }

    std::string Trim(const std::string& s) {
        size_t b = 0, e = s.size();
        while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
        while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
        return s.substr(b, e - b);
    }

    std::string SliceTrim(const std::string& text, size_t from, size_t to) {
        if (from >= text.size() || to <= from) return "";
        return Trim(text.substr(from, std::min(to, text.size()) - from));
    }

    // ============================================================================================================
    //  Lexer
    // ============================================================================================================
    Lexed Lex(const std::string& s, size_t from, size_t to) {
        Lexed out;
        if (to == npos || to > s.size()) to = s.size();
        size_t i = from;
        bool lineStart = true;
        auto push = [&](Token::Kind k, size_t b, size_t e, bool interp = false) {
            Token t; t.kind = k; t.begin = b; t.end = e; t.interpolated = interp;
            out.tokens.push_back(t);
            };

        static const char* kPuncts[] = { "?\?=", "<<=", "...", "=>", "==", "!=", "<=", ">=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=",
            "%=", "&=", "|=", "^=", "??", "?.", "<<", "::", "->", ".." };

        while (i < to) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (c == '\n') { lineStart = true; ++i; continue; }
            if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }

            if (c == '/' && i + 1 < to && s[i + 1] == '/') {
                size_t e = s.find('\n', i);
                if (e == std::string::npos || e > to) e = to;
                size_t trimEnd = e;
                if (trimEnd > i && s[trimEnd - 1] == '\r') --trimEnd;
                Comment cm; cm.begin = i; cm.end = trimEnd; cm.line = true; cm.doc = (i + 2 < to && s[i + 2] == '/' && !(i + 3 < to && s[i + 3] == '/'));
                out.comments.push_back(cm);
                i = e;
                continue;
            }
            if (c == '/' && i + 1 < to && s[i + 1] == '*') {
                size_t e = s.find("*/", i + 2);
                e = (e == std::string::npos || e + 2 > to) ? to : e + 2;
                Comment cm; cm.begin = i; cm.end = e; cm.line = false;
                out.comments.push_back(cm);
                i = e;
                lineStart = false;
                continue;
            }
            if (c == '#' && lineStart) {   // #region, #if ...
                size_t e = s.find('\n', i);
                if (e == std::string::npos || e > to) e = to;
                size_t trimEnd = e;
                if (trimEnd > i && s[trimEnd - 1] == '\r') --trimEnd;
                Comment cm; cm.begin = i; cm.end = trimEnd; cm.line = true;
                out.comments.push_back(cm);
                i = e;
                continue;
            }
            lineStart = false;

            // strings
            if (c == '"') {
                if (i + 2 < to && s[i + 1] == '"' && s[i + 2] == '"') {   // raw string
                    size_t e = s.find("\"\"\"", i + 3);
                    e = (e == std::string::npos || e + 3 > to) ? to : e + 3;
                    push(Token::Kind::String, i, e);
                    i = e;
                    continue;
                }
                const size_t e = SkipPlainString(s, i, to);
                push(Token::Kind::String, i, e);
                i = e;
                continue;
            }
            if ((c == '@' || c == '$') && i + 1 < to) {
                size_t j = i;
                bool verbatim = false, interp = false;
                while (j < to && (s[j] == '@' || s[j] == '$')) { if (s[j] == '@') verbatim = true; else interp = true; ++j; }
                if (j < to && s[j] == '"') {
                    const size_t e = interp ? SkipInterpolated(s, j, to, verbatim) : SkipVerbatimString(s, j, to);
                    push(Token::Kind::String, i, e, interp);
                    i = e;
                    continue;
                }
            }
            if (c == '\'') {
                size_t j = i + 1;
                while (j < to && s[j] != '\'' && s[j] != '\n') { if (s[j] == '\\') ++j; ++j; }
                const size_t e = std::min(j + 1, to);
                push(Token::Kind::Char, i, e);
                i = e;
                continue;
            }

            // identifiers (@name is a verbatim identifier)
            if (IsIdentStart(c) || (c == '@' && i + 1 < to && IsIdentStart(static_cast<unsigned char>(s[i + 1])))) {
                size_t j = i + 1;
                while (j < to && IsIdentChar(static_cast<unsigned char>(s[j]))) ++j;
                push(Token::Kind::Ident, i, j);
                i = j;
                continue;
            }

            // numbers
            if (std::isdigit(c) || (c == '.' && i + 1 < to && std::isdigit(static_cast<unsigned char>(s[i + 1])))) {
                size_t j = i;
                const bool hex = c == '0' && i + 1 < to && (s[i + 1] == 'x' || s[i + 1] == 'X');
                while (j < to) {
                    const unsigned char d = static_cast<unsigned char>(s[j]);
                    if (std::isalnum(d) || d == '_') {
                        if (!hex && (d == 'e' || d == 'E') && j + 1 < to && (s[j + 1] == '+' || s[j + 1] == '-')) ++j;
                        ++j;
                    }
                    else if (d == '.' && j + 1 < to && std::isdigit(static_cast<unsigned char>(s[j + 1]))) ++j;
                    else if (d == '.' && j > i && std::isdigit(static_cast<unsigned char>(s[j - 1])) &&
                             !(j + 1 < to && (s[j + 1] == '.' || IsIdentStart(static_cast<unsigned char>(s[j + 1]))))) ++j;   // "1." before a non-identifier
                    else break;
                }
                push(Token::Kind::Number, i, j);
                i = j;
                continue;
            }

            // punctuation
            size_t len = 1;
            for (const char* p : kPuncts) {
                const size_t n = std::char_traits<char>::length(p);
                if (i + n <= to && s.compare(i, n, p) == 0) { len = n; break; }
            }
            push(Token::Kind::Punct, i, i + len);
            i += len;
        }
        push(Token::Kind::End, to, to);
        return out;
    }

    // ============================================================================================================
    //  Parser
    // ============================================================================================================
    namespace {

        struct Fail {};

        class Parser {
        public:
            Parser(const std::string& s, const std::vector<Token>& t) : m_s(s), m_t(t) {}

            size_t Pos() const { return m_i; }
            void   SetPos(size_t i) { m_i = i; }
            bool   AtEnd() const { return m_t[m_i].kind == Token::Kind::End; }

            // ---- token helpers ----
            const Token& Cur() const { return m_t[m_i]; }
            const Token& At(size_t i) const { return m_t[std::min(i, m_t.size() - 1)]; }
            std::string  Text(const Token& t) const { return m_s.substr(t.begin, t.end - t.begin); }
            std::string  Text(size_t i) const { return Text(At(i)); }
            bool IsP(size_t i, const char* p) const {
                const Token& t = At(i);
                if (t.kind != Token::Kind::Punct) return false;
                const size_t n = std::char_traits<char>::length(p);
                return t.end - t.begin == n && m_s.compare(t.begin, n, p) == 0;
            }
            bool IsW(size_t i, const char* w) const {
                const Token& t = At(i);
                if (t.kind != Token::Kind::Ident) return false;
                const size_t n = std::char_traits<char>::length(w);
                return t.end - t.begin == n && m_s.compare(t.begin, n, w) == 0;
            }
            bool P(const char* p) const { return IsP(m_i, p); }
            bool W(const char* w) const { return IsW(m_i, w); }
            bool Accept(const char* p) { if (P(p)) { ++m_i; return true; } return false; }
            void Expect(const char* p) { if (!Accept(p)) throw Fail{}; }

            // index of the token that closes the bracket opened at `open`; npos if there is none
            size_t Match(size_t open) const {
                const char* o = IsP(open, "(") ? "(" : IsP(open, "[") ? "[" : "{";
                const char* c = o[0] == '(' ? ")" : o[0] == '[' ? "]" : "}";
                int depth = 0;
                for (size_t k = open; k < m_t.size() && m_t[k].kind != Token::Kind::End; ++k) {
                    if (IsP(k, o)) ++depth;
                    else if (IsP(k, c)) { if (--depth == 0) return k; }
                }
                return npos;
            }

            // ---- types ----
            // Skips a type starting at j. false (j unchanged) if there is none.
            bool SkipType(size_t& j) const {
                size_t k = j;
                if (IsP(k, "(")) {   // tuple type
                    const size_t close = Match(k);
                    if (close == npos) return false;
                    k = close + 1;
                }
                else {
                    if (At(k).kind != Token::Kind::Ident) return false;
                    const std::string w = Text(k);
                    if (IsKeyword(w) && !TypeKeywords().count(w)) return false;
                    ++k;
                    while ((IsP(k, ".") || IsP(k, "::")) && At(k + 1).kind == Token::Kind::Ident) k += 2;
                    if (IsP(k, "<")) {
                        const size_t e = SkipAngles(k);
                        if (e == npos) return false;
                        k = e;
                    }
                }
                while (true) {
                    if (IsP(k, "?") ) { ++k; continue; }
                    if (IsP(k, "[")) {
                        const size_t close = Match(k);
                        if (close == npos) return false;
                        bool simple = true;
                        for (size_t q = k + 1; q < close; ++q) if (!IsP(q, ",")) simple = false;
                        if (!simple) return false;
                        k = close + 1;
                        continue;
                    }
                    if (IsP(k, "*")) { ++k; continue; }
                    break;
                }
                j = k;
                return true;
            }

            // At "<": the index after the matching ">" if only type-like tokens are inside, else npos.
            size_t SkipAngles(size_t k) const {
                int depth = 0;
                for (; At(k).kind != Token::Kind::End; ++k) {
                    if (IsP(k, "<")) ++depth;
                    else if (IsP(k, ">")) { if (--depth == 0) return k + 1; }
                    else if (At(k).kind == Token::Kind::Ident || IsP(k, ".") || IsP(k, ",") || IsP(k, "?") || IsP(k, "::")) continue;
                    else if (IsP(k, "[") || IsP(k, "]")) continue;
                    else if (IsP(k, "(") || IsP(k, ")")) continue;
                    else return npos;
                }
                return npos;
            }

            // ---- expressions ----
            ExprP Expression() { return Assign(); }

            ExprP Make(Expr::Kind kind, size_t beginTok) {
                auto e = std::make_shared<Expr>();
                e->kind = kind;
                e->begin = At(beginTok).begin;
                return e;
            }
            ExprP Finish(ExprP e) {
                e->end = m_t[m_i - 1].end;
                e->text = m_s.substr(e->begin, e->end - e->begin);
                return e;
            }
            ExprP Wrap(Expr::Kind kind, size_t beginTok, std::string op, std::vector<ExprP> kids) {
                ExprP e = Make(kind, beginTok);
                e->op = std::move(op);
                e->kids = std::move(kids);
                return Finish(e);
            }
            ExprP RawFrom(size_t beginTok) { return Finish(Make(Expr::Kind::Raw, beginTok)); }

            ExprP Assign() {
                const size_t start = m_i;
                ExprP left = Conditional();
                static const char* ops[] = { "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", "?\?=" };
                for (const char* op : ops)
                    if (P(op)) {
                        ++m_i;
                        ExprP right = Assign();
                        return Wrap(Expr::Kind::Assign, start, op, { left, right });
                    }
                return left;
            }

            ExprP Conditional() {
                const size_t start = m_i;
                ExprP c = Binary(0);
                if (P("?")) {
                    ++m_i;
                    ExprP a = Assign();
                    Expect(":");
                    ExprP b = Assign();
                    return Wrap(Expr::Kind::Cond, start, "?:", { c, a, b });
                }
                return c;
            }

            // precedence of the operator at the cursor (0 = none); `len` = tokens it takes
            int BinaryPrec(std::string& op, size_t& len) const {
                len = 1;
                const Token& t = Cur();
                if (t.kind == Token::Kind::Ident) {
                    if (W("is")) { op = "is"; return 8; }
                    if (W("as")) { op = "as"; return 8; }
                    return 0;
                }
                if (t.kind != Token::Kind::Punct) return 0;
                op = Text(t);
                if (op == ">" && IsP(m_i + 1, ">") && At(m_i + 1).begin == t.end) {
                    if (IsP(m_i + 2, "=") && At(m_i + 2).begin == At(m_i + 1).end) return 0;   // >>=
                    op = ">>"; len = 2; return 9;
                }
                if (op == "??") return 1;
                if (op == "||") return 2;
                if (op == "&&") return 3;
                if (op == "|") return 4;
                if (op == "^") return 5;
                if (op == "&") return 6;
                if (op == "==" || op == "!=") return 7;
                if (op == "<" || op == ">" || op == "<=" || op == ">=") return 8;
                if (op == "<<") return 9;
                if (op == "+" || op == "-") return 10;
                if (op == "*" || op == "/" || op == "%") return 11;
                return 0;
            }

            ExprP Binary(int minPrec) {
                const size_t start = m_i;
                ExprP left = Unary();
                while (true) {
                    std::string op; size_t len = 1;
                    const int prec = BinaryPrec(op, len);
                    if (prec == 0 || prec < minPrec) break;
                    if (prec == minPrec && minPrec != 1) {}   // left associative: handled by prec + 1 below
                    m_i += len;
                    if (op == "is" || op == "as") {
                        const size_t rs = m_i;
                        if (W("not")) ++m_i;
                        size_t j = m_i;
                        if (!SkipType(j)) {   // is null / is 5 / is > 3 : a pattern
                            Unary();
                        }
                        else {
                            m_i = j;
                            if (At(m_i).kind == Token::Kind::Ident && !IsKeyword(Text(m_i)) && !W("and") && !W("or")) ++m_i;   // designation
                        }
                        ExprP right = RawFrom(rs);
                        left = Wrap(Expr::Kind::Binary, start, op, { left, right });
                        continue;
                    }
                    ExprP right = Binary(op == "??" ? prec : prec + 1);
                    left = Wrap(Expr::Kind::Binary, start, op, { left, right });
                }
                return left;
            }

            bool LooksLikeCast(size_t open) const {   // open at "("
                const size_t close = Match(open);
                if (close == npos || close == open + 1) return false;
                size_t j = open + 1;
                if (!SkipType(j) || j != close) return false;
                const Token& first = At(open + 1);
                const std::string w = first.kind == Token::Kind::Ident ? Text(first) : "";
                const Token& next = At(close + 1);
                if (TypeKeywords().count(w) && w != "void") return true;
                // (Name) x : a cast when what follows starts an operand that cannot continue a binary expression
                if (next.kind == Token::Kind::Ident) {
                    const std::string nw = Text(next);
                    return !(nw == "is" || nw == "as" || nw == "in" || nw == "and" || nw == "or" || nw == "when");
                }
                if (next.kind == Token::Kind::Number || next.kind == Token::Kind::String || next.kind == Token::Kind::Char) return true;
                return IsP(close + 1, "(") || IsP(close + 1, "!") || IsP(close + 1, "~");
            }

            ExprP Unary() {
                const size_t start = m_i;
                if (Cur().kind == Token::Kind::Punct) {
                    for (const char* op : { "+", "-", "!", "~", "++", "--" })
                        if (P(op)) {
                            ++m_i;
                            ExprP x = Unary();
                            return Wrap(Expr::Kind::Unary, start, op, { x });
                        }
                    if (P("(") && LooksLikeCast(m_i)) {
                        const size_t close = Match(m_i);
                        std::string type = SliceTrim(m_s, At(m_i + 1).begin, At(close - 1).end);
                        m_i = close + 1;
                        ExprP x = Unary();
                        return Wrap(Expr::Kind::Cast, start, NormalizeType(type), { x });
                    }
                }
                return Postfix();
            }

            void Args(ExprP& call, const char* closer) {
                // the opener has been consumed
                if (P(closer)) { ++m_i; return; }
                while (true) {
                    std::string name;
                    if (Cur().kind == Token::Kind::Ident && IsP(m_i + 1, ":") && !IsP(m_i + 1, "::")) { name = Text(m_i); m_i += 2; }
                    ExprP arg;
                    if (W("ref") || W("out") || W("in")) {   // out var x, ref y: kept as written
                        const size_t s = m_i;
                        int depth = 0;
                        while (!AtEnd()) {
                            if (P("(") || P("[") || P("{")) ++depth;
                            else if (P(")") || P("]") || P("}")) { if (depth == 0) break; --depth; }
                            else if (P(",") && depth == 0) break;
                            ++m_i;
                        }
                        arg = RawFrom(s);
                    }
                    else arg = Expression();
                    call->kids.push_back(arg);
                    call->argNames.push_back(name);
                    if (Accept(",")) continue;
                    Expect(closer);
                    return;
                }
            }

            ExprP Postfix() {
                const size_t start = m_i;
                ExprP e = Primary();
                while (true) {
                    if (P(".") || P("?.")) {
                        const bool cond = P("?.");
                        ++m_i;
                        if (Cur().kind != Token::Kind::Ident) throw Fail{};
                        std::string name = Text(m_i);
                        ++m_i;
                        if (P("<")) {   // generic method: a.B<T>(...)
                            const size_t j = SkipAngles(m_i);
                            if (j != npos && IsP(j, "(")) { name += SliceTrim(m_s, At(m_i).begin, At(j - 1).end); m_i = j; }
                        }
                        ExprP m = Wrap(Expr::Kind::Member, start, name, { e });
                        m->conditional = cond;
                        e = m;
                        continue;
                    }
                    if (P("(")) {
                        ++m_i;
                        ExprP call = Make(Expr::Kind::Call, start);
                        call->kids.push_back(e);
                        Args(call, ")");
                        e = Finish(call);
                        continue;
                    }
                    if (P("[")) {
                        ++m_i;
                        ExprP idx = Expression();
                        while (Accept(",")) Expression();
                        Expect("]");
                        e = Wrap(Expr::Kind::Index, start, "[]", { e, idx });
                        continue;
                    }
                    if (P("++") || P("--")) {
                        const std::string op = Text(m_i);
                        ++m_i;
                        e = Wrap(Expr::Kind::Postfix, start, op, { e });
                        continue;
                    }
                    if (P("!") && !P("!=") && At(m_i).end == At(m_i).begin + 1 && !IsP(m_i + 1, "=")) {   // x! (null-forgiving)
                        // only when it cannot be a unary operator start of a new operand: x!.y, x!)
                        if (IsP(m_i + 1, ".") || IsP(m_i + 1, ")") || IsP(m_i + 1, ";") || IsP(m_i + 1, ",")) { ++m_i; e = RawFrom(start); continue; }
                    }
                    if (W("switch") && IsP(m_i + 1, "{")) {   // switch expression
                        m_i = Match(m_i + 1) + 1;
                        e = RawFrom(start);
                        continue;
                    }
                    break;
                }
                return e;
            }

            ExprP Primary() {
                const size_t start = m_i;
                const Token& t = Cur();
                switch (t.kind) {
                case Token::Kind::Number: ++m_i; return Finish(Make(Expr::Kind::Number, start));
                case Token::Kind::Char:   ++m_i; return Finish(Make(Expr::Kind::Char, start));
                case Token::Kind::String: { ++m_i; ExprP e = Make(Expr::Kind::String, start); if (t.interpolated) e->op = "$"; return Finish(e); }
                case Token::Kind::Punct:
                    if (P("(")) {
                        const size_t close = Match(m_i);
                        if (close == npos) throw Fail{};
                        if (IsP(close + 1, "=>")) return Lambda(start, close + 2);
                        ++m_i;
                        ExprP inner = Expression();
                        if (P(",")) {   // tuple (a, b)
                            while (Accept(",")) Expression();
                            Expect(")");
                            return RawFrom(start);
                        }
                        Expect(")");
                        return Wrap(Expr::Kind::Paren, start, "", { inner });
                    }
                    if (P("[")) {   // collection expression [1, 2]
                        const size_t close = Match(m_i);
                        if (close == npos) throw Fail{};
                        m_i = close + 1;
                        return RawFrom(start);
                    }
                    throw Fail{};
                case Token::Kind::Ident: break;
                default: throw Fail{};
                }

                const std::string w = Text(m_i);
                if (w == "true" || w == "false") { ++m_i; ExprP e = Make(Expr::Kind::Bool, start); e->boolValue = w == "true"; return Finish(e); }
                if (w == "null") { ++m_i; return Finish(Make(Expr::Kind::Null, start)); }
                if (w == "new") return New();
                if (w == "typeof" || w == "nameof" || w == "sizeof" || w == "default" || w == "checked" || w == "unchecked") {
                    ++m_i;
                    if (P("(")) { const size_t close = Match(m_i); if (close == npos) throw Fail{}; m_i = close + 1; return RawFrom(start); }
                    return Wrap(Expr::Kind::Name, start, w, {});
                }
                if (w == "stackalloc" || w == "delegate" || w == "await" || w == "ref") {
                    int depth = 0;
                    while (!AtEnd()) {
                        if (P("(") || P("[") || P("{")) ++depth;
                        else if (P(")") || P("]") || P("}")) { if (depth == 0) break; --depth; }
                        else if ((P(",") || P(";")) && depth == 0) break;
                        ++m_i;
                    }
                    return RawFrom(start);
                }
                if (IsKeyword(w) && w != "this" && w != "base" && !TypeKeywords().count(w)) throw Fail{};

                ++m_i;
                if (P("=>")) return Lambda(start, m_i + 1);   // x => ...
                std::string name = w;
                if (P("<")) {   // generic call: Foo<int>(x)
                    const size_t j = SkipAngles(m_i);
                    if (j != npos && IsP(j, "(")) { name += SliceTrim(m_s, At(m_i).begin, At(j - 1).end); m_i = j; }
                }
                return Wrap(Expr::Kind::Name, start, name, {});
            }

            ExprP Lambda(size_t start, size_t bodyTok) {
                m_i = bodyTok;
                if (P("{")) { const size_t close = Match(m_i); if (close == npos) throw Fail{}; m_i = close + 1; }
                else Assign();
                return RawFrom(start);
            }

            ExprP New() {
                const size_t start = m_i;
                ++m_i;   // new
                ExprP e = Make(Expr::Kind::New, start);
                size_t typeBegin = m_i;
                if (!P("(") && !P("[") && !P("{")) {
                    size_t j = m_i;
                    if (!SkipType(j)) throw Fail{};
                    m_i = j;
                }
                const size_t typeEnd = m_i;
                if (typeEnd > typeBegin) e->op = NormalizeType(SliceTrim(m_s, At(typeBegin).begin, At(typeEnd - 1).end));
                if (P("[")) {   // new[] { ... }
                    const size_t close = Match(m_i);
                    if (close == npos) throw Fail{};
                    m_i = close + 1;
                    if (P("{")) { const size_t c2 = Match(m_i); if (c2 == npos) throw Fail{}; m_i = c2 + 1; }
                    return RawFrom(start);
                }
                if (P("(")) { ++m_i; Args(e, ")"); }
                if (P("{")) {   // initializer
                    const size_t close = Match(m_i);
                    if (close == npos) throw Fail{};
                    m_i = close + 1;
                    e->kind = Expr::Kind::Raw;
                }
                return Finish(e);
            }

            // ---- statements ----
            StmtP MakeStmt(Stmt::Kind k, size_t beginTok) {
                auto s = std::make_shared<Stmt>();
                s->kind = k;
                s->begin = At(beginTok).begin;
                return s;
            }
            StmtP FinishStmt(StmtP s) { s->end = m_t[m_i - 1].end; return s; }

            bool LooksLikeDecl() const {
                size_t j = m_i;
                if (!SkipType(j)) return false;
                if (At(j).kind != Token::Kind::Ident || IsKeyword(Text(j))) return false;
                return IsP(j + 1, "=") || IsP(j + 1, ";") || IsP(j + 1, ",") || IsW(j + 1, "in");
            }

            StmtP SkipRaw() {
                const size_t start = m_i;
                const bool isTry = W("try");
                while (!AtEnd()) {
                    if (P(";")) { ++m_i; break; }
                    if (P("{")) {
                        const size_t close = Match(m_i);
                        if (close == npos) { m_i = m_t.size() - 1; break; }
                        m_i = close + 1;
                        if (isTry && (W("catch") || W("finally"))) continue;
                        if (P(";")) ++m_i;
                        else if (P(".") || P(")")) continue;
                        break;
                    }
                    if (P("(") || P("[")) {
                        const size_t close = Match(m_i);
                        if (close == npos) { m_i = m_t.size() - 1; break; }
                        m_i = close + 1;
                        continue;
                    }
                    if (P("}")) break;
                    ++m_i;
                }
                if (m_i == start) ++m_i;
                return FinishStmt(MakeStmt(Stmt::Kind::Raw, start));
            }

            StmtP Statement() {
                const size_t save = m_i;
                try { return StatementInner(); }
                catch (const Fail&) { m_i = save; return SkipRaw(); }
            }

            StmtP BlockStmt() {
                const size_t start = m_i;
                Expect("{");
                StmtP b = MakeStmt(Stmt::Kind::Block, start);
                while (!P("}")) {
                    if (AtEnd()) throw Fail{};
                    b->stmts.push_back(Statement());
                }
                ++m_i;
                return FinishStmt(b);
            }

            std::vector<StmtP> StatementsUntil(const std::function<bool()>& stop) {
                std::vector<StmtP> v;
                while (!AtEnd() && !stop()) v.push_back(Statement());
                return v;
            }

            StmtP LocalDecl(bool wantSemicolon) {
                const size_t start = m_i;
                size_t j = m_i;
                if (!SkipType(j)) throw Fail{};
                StmtP s = MakeStmt(Stmt::Kind::Local, start);
                s->type = NormalizeType(SliceTrim(m_s, At(m_i).begin, At(j - 1).end));
                m_i = j;
                s->name = Text(m_i);
                ++m_i;
                if (Accept("=")) {
                    if (P("{")) { const size_t c = Match(m_i); if (c == npos) throw Fail{}; m_i = c + 1; throw Fail{}; }   // array initializer: raw
                    s->expr = Expression();
                }
                if (P(",")) throw Fail{};   // int a, b;
                if (wantSemicolon) Expect(";");
                return FinishStmt(s);
            }

            StmtP StatementInner() {
                const size_t start = m_i;
                if (P("{")) return BlockStmt();
                if (P(";")) { ++m_i; return FinishStmt(MakeStmt(Stmt::Kind::Raw, start)); }

                if (Cur().kind == Token::Kind::Ident) {
                    const std::string w = Text(m_i);
                    if (w == "if") {
                        ++m_i;
                        StmtP s = MakeStmt(Stmt::Kind::If, start);
                        Expect("(");
                        s->expr = Expression();
                        Expect(")");
                        s->body = Statement();
                        if (W("else")) { ++m_i; s->elseBody = Statement(); }
                        return FinishStmt(s);
                    }
                    if (w == "while") {
                        ++m_i;
                        StmtP s = MakeStmt(Stmt::Kind::While, start);
                        Expect("(");
                        s->expr = Expression();
                        Expect(")");
                        s->body = Statement();
                        return FinishStmt(s);
                    }
                    if (w == "do") {
                        ++m_i;
                        StmtP s = MakeStmt(Stmt::Kind::DoWhile, start);
                        s->body = Statement();
                        if (!W("while")) throw Fail{};
                        ++m_i;
                        Expect("(");
                        s->expr = Expression();
                        Expect(")");
                        Expect(";");
                        return FinishStmt(s);
                    }
                    if (w == "for") {
                        ++m_i;
                        StmtP s = MakeStmt(Stmt::Kind::For, start);
                        Expect("(");
                        if (!P(";")) {
                            if (LooksLikeDecl()) s->init = LocalDecl(false);
                            else {
                                const size_t es = m_i;
                                StmtP e = MakeStmt(Stmt::Kind::ExprS, es);
                                e->expr = Expression();
                                s->init = FinishStmt(e);
                            }
                        }
                        Expect(";");
                        if (!P(";")) s->cond = Expression();
                        Expect(";");
                        if (!P(")")) { s->incr = Expression(); if (P(",")) throw Fail{}; }
                        Expect(")");
                        s->body = Statement();
                        return FinishStmt(s);
                    }
                    if (w == "foreach") {
                        ++m_i;
                        StmtP s = MakeStmt(Stmt::Kind::ForEach, start);
                        Expect("(");
                        size_t j = m_i;
                        if (!SkipType(j)) throw Fail{};
                        s->type = NormalizeType(SliceTrim(m_s, At(m_i).begin, At(j - 1).end));
                        m_i = j;
                        if (Cur().kind != Token::Kind::Ident) throw Fail{};
                        s->name = Text(m_i);
                        ++m_i;
                        if (!W("in")) throw Fail{};
                        ++m_i;
                        s->expr = Expression();
                        Expect(")");
                        s->body = Statement();
                        return FinishStmt(s);
                    }
                    if (w == "switch" && IsP(m_i + 1, "(")) {
                        ++m_i;
                        StmtP s = MakeStmt(Stmt::Kind::Switch, start);
                        Expect("(");
                        s->expr = Expression();
                        Expect(")");
                        Expect("{");
                        while (!P("}")) {
                            if (AtEnd()) throw Fail{};
                            SwitchSection sec;
                            sec.begin = Cur().begin;
                            while (W("case") || W("default")) {
                                if (W("default")) { ++m_i; Expect(":"); sec.labels.push_back("default"); }
                                else {
                                    ++m_i;
                                    const size_t ls = m_i;
                                    int depth = 0;
                                    while (!AtEnd()) {
                                        if (P("(") || P("[") || P("{")) ++depth;
                                        else if (P(")") || P("]") || P("}")) --depth;
                                        else if (P(":") && depth == 0) break;
                                        ++m_i;
                                    }
                                    if (m_i == ls) throw Fail{};
                                    sec.labels.push_back(SliceTrim(m_s, At(ls).begin, At(m_i - 1).end));
                                    Expect(":");
                                }
                            }
                            if (sec.labels.empty()) throw Fail{};
                            sec.body = StatementsUntil([&] { return W("case") || W("default") || P("}"); });
                            sec.end = m_t[m_i - 1].end;
                            s->sections.push_back(std::move(sec));
                        }
                        ++m_i;
                        return FinishStmt(s);
                    }
                    if (w == "return" || w == "throw") {
                        ++m_i;
                        StmtP s = MakeStmt(w == "return" ? Stmt::Kind::Return : Stmt::Kind::Throw, start);
                        if (!P(";")) s->expr = Expression();
                        Expect(";");
                        return FinishStmt(s);
                    }
                    if (w == "break" || w == "continue") {
                        ++m_i;
                        Expect(";");
                        return FinishStmt(MakeStmt(w == "break" ? Stmt::Kind::Break : Stmt::Kind::Continue, start));
                    }
                    if (w == "try" || w == "using" || w == "lock" || w == "fixed" || w == "unsafe" || w == "goto" || w == "yield" ||
                        w == "const" || w == "checked" || w == "unchecked" || w == "static" || w == "else" || w == "case" || w == "default")
                        throw Fail{};
                    if (IsP(m_i + 1, ":") && !IsP(m_i + 1, "::") && !IsKeyword(w)) throw Fail{};   // label

                    if (LooksLikeDecl()) return LocalDecl(true);
                    {   // local function: Type Name(...) { }  /  Type Name(...) => ...;
                        size_t j = m_i;
                        if (SkipType(j) && At(j).kind == Token::Kind::Ident && IsP(j + 1, "(")) {
                            const size_t close = Match(j + 1);
                            if (close != npos && (IsP(close + 1, "{") || IsP(close + 1, "=>"))) throw Fail{};
                        }
                    }
                }

                StmtP s = MakeStmt(Stmt::Kind::ExprS, start);
                s->expr = Expression();
                Expect(";");
                return FinishStmt(s);
            }

        private:
            const std::string&        m_s;
            const std::vector<Token>& m_t;
            size_t                    m_i = 0;
        };

    } // namespace

    ExprP ParseExpression(const std::string& text, size_t from, size_t to) {
        if (to == npos || to > text.size()) to = text.size();
        const Lexed lx = Lex(text, from, to);
        Parser p(text, lx.tokens);
        try {
            ExprP e = p.Expression();
            if (!p.AtEnd()) return nullptr;
            return e;
        }
        catch (const Fail&) { return nullptr; }
    }

    ParsedBlock ParseStatements(const std::string& text, size_t from, size_t to) {
        ParsedBlock out;
        if (to == npos || to > text.size()) to = text.size();
        Lexed lx = Lex(text, from, to);
        out.comments = std::move(lx.comments);
        Parser p(text, lx.tokens);
        while (!p.AtEnd()) out.stmts.push_back(p.Statement());
        return out;
    }

    // ============================================================================================================
    //  Types and parameters
    // ============================================================================================================
    std::string NormalizeType(const std::string& type) {
        std::string out;
        bool space = false;
        for (const char c : type) {
            if (std::isspace(static_cast<unsigned char>(c))) { space = !out.empty(); continue; }
            if (space && (std::isalnum(static_cast<unsigned char>(c)) || c == '_') && !out.empty() &&
                (std::isalnum(static_cast<unsigned char>(out.back())) || out.back() == '_')) out += ' ';
            space = false;
            out += c;
        }
        return out;
    }

    std::vector<Param> ParseParams(const std::string& text, bool* okOut) {
        std::vector<Param> out;
        bool ok = true;
        const Lexed lx = Lex(text);
        Parser p(text, lx.tokens);
        if (p.AtEnd()) { if (okOut) *okOut = true; return out; }

        // split at top-level commas
        std::vector<std::pair<size_t, size_t>> parts;   // token ranges
        size_t start = 0;
        int depth = 0;
        const auto& t = lx.tokens;
        for (size_t k = 0; k < t.size(); ++k) {
            if (t[k].kind == Token::Kind::End) { parts.push_back({ start, k }); break; }
            if (t[k].kind != Token::Kind::Punct) continue;
            const std::string pt = text.substr(t[k].begin, t[k].end - t[k].begin);
            if (pt == "(" || pt == "[" || pt == "{" || pt == "<") ++depth;
            else if (pt == ")" || pt == "]" || pt == "}" || pt == ">") --depth;
            else if (pt == "," && depth == 0) { parts.push_back({ start, k }); start = k + 1; }
        }
        for (const auto& [a, b] : parts) {
            Param prm;
            size_t k = a;
            while (k < b && p.IsP(k, "[")) { const size_t c = p.Match(k); if (c == npos) { ok = false; break; } k = c + 1; }   // [attributes]
            while (k < b && t[k].kind == Token::Kind::Ident) {
                const std::string w = p.Text(k);
                if (w == "ref" || w == "out" || w == "in" || w == "params" || w == "this" || w == "scoped" || w == "readonly") {
                    if (w != "this") ok = false;
                    prm.mods += (prm.mods.empty() ? "" : " ") + w;
                    ++k;
                }
                else break;
            }
            size_t j = k;
            if (k >= b || !p.SkipType(j) || j >= b || t[j].kind != Token::Kind::Ident) { ok = false; out.push_back(prm); continue; }
            prm.type = NormalizeType(SliceTrim(text, t[k].begin, t[j - 1].end));
            prm.name = p.Text(j);
            if (j + 1 < b && p.IsP(j + 1, "=")) prm.defaultValue = SliceTrim(text, t[j + 2 < b ? j + 2 : b].begin, t[b].begin);
            else if (j + 1 < b) ok = false;
            out.push_back(std::move(prm));
        }
        if (okOut) *okOut = ok;
        return out;
    }

    // ============================================================================================================
    //  Classes
    // ============================================================================================================
    namespace {

        std::string IndentOfLine(const std::string& s, size_t pos) {
            size_t b = pos;
            while (b > 0 && s[b - 1] != '\n') --b;
            size_t e = b;
            while (e < s.size() && (s[e] == ' ' || s[e] == '\t')) ++e;
            return s.substr(b, e - b);
        }

        size_t LineStartOf(const std::string& s, size_t pos) {
            while (pos > 0 && s[pos - 1] != '\n') --pos;
            return pos;
        }

        bool OnlyBlankBetween(const std::string& s, size_t a, size_t b, int maxNewlines) {
            int nl = 0;
            for (size_t k = a; k < b && k < s.size(); ++k) {
                if (s[k] == '\n') ++nl;
                else if (!std::isspace(static_cast<unsigned char>(s[k]))) return false;
            }
            return nl <= maxNewlines;
        }

        bool FirstOnLine(const std::string& s, size_t pos) {
            for (size_t k = LineStartOf(s, pos); k < pos; ++k) if (s[k] != ' ' && s[k] != '\t') return false;
            return true;
        }

        void ScanMembers(const std::string& s, const Lexed& lx, Parser& p, ClassInfo& ci, size_t openTok, size_t closeTok) {
            const auto& t = lx.tokens;
            size_t i = openTok + 1;
            size_t prevEnd = t[openTok].end;

            while (i < closeTok) {
                Member m;
                const size_t first = i;

                // [attributes]
                size_t k = i;
                while (p.IsP(k, "[")) {
                    const size_t c = p.Match(k);
                    if (c == npos || c >= closeTok) { k = closeTok; break; }
                    if (m.attrs.empty()) m.attrs = SliceTrim(s, t[k].begin, t[c].end);
                    else m.attrs += " " + SliceTrim(s, t[k].begin, t[c].end);
                    k = c + 1;
                }
                m.declBegin = t[k < closeTok ? k : closeTok].begin;
                // modifiers
                while (k < closeTok && t[k].kind == Token::Kind::Ident && Modifiers().count(p.Text(k)) && !(p.Text(k) == "new" && p.IsP(k + 1, "("))) {
                    m.mods += (m.mods.empty() ? "" : " ") + p.Text(k);
                    ++k;
                }
                if (k >= closeTok) break;

                // leading comments (no blank line between them and the member, each on its own line)
                size_t memberBegin = t[first].begin;
                {
                    std::vector<const Comment*> candidates;
                    for (const Comment& c : lx.comments)
                        if (c.begin >= prevEnd && c.end <= t[first].begin) candidates.push_back(&c);
                    size_t cursor = t[first].begin;
                    for (auto it = candidates.rbegin(); it != candidates.rend(); ++it) {
                        const Comment& c = **it;
                        if (!OnlyBlankBetween(s, c.end, cursor, 1) || !FirstOnLine(s, c.begin)) break;
                        cursor = c.begin;
                    }
                    memberBegin = cursor;
                    m.doc = SliceTrim(s, cursor, t[first].begin);
                }
                m.begin = memberBegin;

                size_t j = k;
                const std::string word = t[k].kind == Token::Kind::Ident ? p.Text(k) : "";
                size_t endTok = k;   // the last token of the member (inclusive)

                auto skipToSemicolonOrBlock = [&](size_t from) {
                    size_t q = from;
                    while (q < closeTok) {
                        if (p.IsP(q, ";")) return q;
                        if (p.IsP(q, "{")) { const size_t c = p.Match(q); return c == npos ? closeTok - 1 : c; }
                        if (p.IsP(q, "(") || p.IsP(q, "[")) { const size_t c = p.Match(q); if (c == npos) return closeTok - 1; q = c + 1; continue; }
                        ++q;
                    }
                    return closeTok - 1;
                    };

                if (word == "class" || word == "struct" || word == "interface" || word == "enum" || word == "record" || word == "delegate" || word == "event") {
                    m.kind = (word == "delegate" || word == "event") ? Member::Kind::Other : Member::Kind::Type;
                    endTok = skipToSemicolonOrBlock(k);
                    // a record / class header may be followed by more than one block: a { ends it
                }
                else if (word.empty() && p.IsP(k, "~")) {
                    m.kind = Member::Kind::Ctor;
                    endTok = skipToSemicolonOrBlock(k);
                }
                else if (!p.SkipType(j)) {
                    m.kind = Member::Kind::Other;
                    endTok = skipToSemicolonOrBlock(k);
                }
                else if (p.IsP(j, "(") && j == k + 1 + 0 && t[k].kind == Token::Kind::Ident && p.Text(k) == ci.name) {
                    m.kind = Member::Kind::Ctor;   // Name(...)
                    m.name = ci.name;
                    endTok = skipToSemicolonOrBlock(j);
                }
                else if (t[j].kind == Token::Kind::Ident && !IsKeyword(p.Text(j)) ) {
                    m.type = NormalizeType(SliceTrim(s, t[k].begin, t[j - 1].end));
                    m.name = p.Text(j);
                    size_t after = j + 1;
                    bool generic = false;
                    if (p.IsP(after, "<")) { const size_t e = p.SkipAngles(after); if (e != npos) { after = e; generic = true; } }
                    if (p.IsP(after, "(")) {
                        m.kind = Member::Kind::Method;
                        m.generic = generic;
                        const size_t close = p.Match(after);
                        if (close == npos) { m.kind = Member::Kind::Other; endTok = skipToSemicolonOrBlock(after); }
                        else {
                            bool ok = true;
                            m.params = ParseParams(s.substr(t[after].end, t[close].begin - t[after].end), &ok);
                            m.paramsOk = ok && !generic;
                            size_t q = close + 1;
                            while (p.IsW(q, "where")) { while (q < closeTok && !p.IsP(q, "{") && !p.IsP(q, "=>") && !p.IsP(q, ";")) ++q; }
                            if (p.IsP(q, "{")) {
                                const size_t c = p.Match(q);
                                if (c == npos) { m.kind = Member::Kind::Other; endTok = closeTok - 1; }
                                else { m.bodyOpen = t[q].begin; m.bodyClose = t[c].begin; endTok = c; }
                            }
                            else if (p.IsP(q, "=>")) {
                                size_t e = q + 1;
                                int depth = 0;
                                while (e < closeTok) {
                                    if (p.IsP(e, "(") || p.IsP(e, "[") || p.IsP(e, "{")) ++depth;
                                    else if (p.IsP(e, ")") || p.IsP(e, "]") || p.IsP(e, "}")) --depth;
                                    else if (p.IsP(e, ";") && depth == 0) break;
                                    ++e;
                                }
                                m.exprBegin = t[q].end; m.exprEnd = t[e < closeTok ? e : closeTok - 1].begin; endTok = e < closeTok ? e : closeTok - 1;
                            }
                            else { endTok = q < closeTok ? q : closeTok - 1; }   // abstract / extern ;
                        }
                    }
                    else if (p.IsP(after, "{")) {   // property
                        m.kind = Member::Kind::Property;
                        const size_t c = p.Match(after);
                        endTok = c == npos ? closeTok - 1 : c;
                        if (p.IsP(endTok + 1, "=")) endTok = skipToSemicolonOrBlock(endTok + 1);
                    }
                    else if (p.IsP(after, "=>")) {
                        m.kind = Member::Kind::Property;
                        size_t e = after + 1;
                        int depth = 0;
                        while (e < closeTok) {
                            if (p.IsP(e, "(") || p.IsP(e, "[") || p.IsP(e, "{")) ++depth;
                            else if (p.IsP(e, ")") || p.IsP(e, "]") || p.IsP(e, "}")) --depth;
                            else if (p.IsP(e, ";") && depth == 0) break;
                            ++e;
                        }
                        endTok = e < closeTok ? e : closeTok - 1;
                    }
                    else if (p.IsP(after, "=") || p.IsP(after, ";") || p.IsP(after, ",")) {
                        m.kind = Member::Kind::Field;
                        size_t e = after;
                        int depth = 0;
                        while (e < closeTok) {
                            if (p.IsP(e, "(") || p.IsP(e, "[") || p.IsP(e, "{")) ++depth;
                            else if (p.IsP(e, ")") || p.IsP(e, "]") || p.IsP(e, "}")) --depth;
                            else if (p.IsP(e, ";") && depth == 0) break;
                            else if (p.IsP(e, ",") && depth == 0 && p.IsP(after, "=")) m.multi = true;
                            ++e;
                        }
                        if (p.IsP(after, ",")) m.multi = true;
                        endTok = e < closeTok ? e : closeTok - 1;
                        if (p.IsP(after, "=")) { m.initBegin = t[after].end; m.initEnd = t[endTok].begin; }
                    }
                    else { m.kind = Member::Kind::Other; endTok = skipToSemicolonOrBlock(after); }
                }
                else {
                    m.kind = Member::Kind::Other;
                    endTok = skipToSemicolonOrBlock(k);
                }

                m.end = t[endTok].end;
                // a comment that follows on the same line belongs to the member
                for (const Comment& c : lx.comments)
                    if (c.begin >= m.end && c.line && OnlyBlankBetween(s, m.end, c.begin, 0)) { m.end = c.end; break; }
                    else if (c.begin >= m.end) break;

                ci.members.push_back(std::move(m));
                prevEnd = ci.members.back().end;
                i = endTok + 1;
                // keep going after a stray token (progress guarantee)
                if (i <= first) i = first + 1;
            }
        }

    } // namespace

    std::vector<ClassInfo> ScanClasses(const std::string& s) {
        std::vector<ClassInfo> out;
        const Lexed lx = Lex(s);
        Parser p(s, lx.tokens);
        const auto& t = lx.tokens;
        for (size_t i = 0; i + 2 < t.size();) {
            const bool isType = p.IsW(i, "class") || p.IsW(i, "struct") || p.IsW(i, "record");
            if (!isType) { ++i; continue; }
            size_t nameTok = i + 1;
            if (p.IsW(i, "record") && (p.IsW(nameTok, "struct") || p.IsW(nameTok, "class"))) ++nameTok;
            if (t[nameTok].kind != Token::Kind::Ident || IsKeyword(p.Text(nameTok))) { ++i; continue; }
            if (i > 0 && (p.IsW(i - 1, "typeof") || p.IsP(i - 1, ".") || p.IsW(i - 1, "new"))) { ++i; continue; }
            ClassInfo ci;
            ci.keyword = t[i].begin;
            ci.name = p.Text(nameTok);
            size_t q = nameTok + 1;
            if (p.IsP(q, "<")) { const size_t e = p.SkipAngles(q); if (e != npos) q = e; }
            if (p.IsP(q, "(")) { const size_t c = p.Match(q); if (c != npos) q = c + 1; }
            if (p.IsP(q, ":")) {
                ++q;
                size_t b = q;
                int depth = 0;
                while (q < t.size() && t[q].kind != Token::Kind::End && !p.IsP(q, "{") && !p.IsW(q, "where") && !p.IsP(q, ";")) {
                    if (p.IsP(q, "<") || p.IsP(q, "(")) ++depth;
                    else if (p.IsP(q, ">") || p.IsP(q, ")")) --depth;
                    else if (p.IsP(q, ",") && depth == 0) { ci.bases.push_back(NormalizeType(SliceTrim(s, t[b].begin, t[q - 1].end))); b = q + 1; }
                    ++q;
                }
                if (q > b) ci.bases.push_back(NormalizeType(SliceTrim(s, t[b].begin, t[q - 1].end)));
            }
            while (p.IsW(q, "where")) { while (q < t.size() && t[q].kind != Token::Kind::End && !p.IsP(q, "{")) ++q; }
            if (!p.IsP(q, "{")) { ++i; continue; }
            const size_t close = p.Match(q);
            if (close == npos) { ++i; continue; }
            ci.found = true;
            ci.open = t[q].begin;
            ci.close = t[close].begin;
            ci.headerBegin = LineStartOf(s, t[i].begin);
            // include modifiers written before the word "class" on the same line in the header
            ScanMembers(s, lx, p, ci, q, close);
            ci.comments = lx.comments;
            ci.indent = "    ";
            for (const Member& m : ci.members) { ci.indent = IndentOfLine(s, m.declBegin); if (ci.indent.empty()) ci.indent = "    "; break; }
            out.push_back(std::move(ci));
            i = close + 1;
        }
        return out;
    }

    ClassInfo ScanClass(const std::string& text, const std::string& name) {
        std::vector<ClassInfo> all = ScanClasses(text);
        for (ClassInfo& c : all) if (!name.empty() && c.name == name) return std::move(c);
        if (name.empty()) for (ClassInfo& c : all) if (!c.bases.empty()) return std::move(c);
        return ClassInfo{};
    }

} // namespace Sage::Cs
