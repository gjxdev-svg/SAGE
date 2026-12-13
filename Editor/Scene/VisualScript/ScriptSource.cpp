// Put this file in Editor/Scene/VisualScript/ScriptSource.cpp  (replaces the old one)
#include "Scene/VisualScript/ScriptSource.h"

#include "Scene/VisualScript/CSharpSyntax.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <set>

namespace Sage {

    using nlohmann::json;
    namespace C = Cs;

    bool ScriptSource::WriteResult::HasErrors() const {
        for (const Diagnostic& d : diagnostics) if (d.severity == Diagnostic::Severity::Error) return true;
        return false;
    }

    namespace {

        size_t LineStart(const std::string& s, size_t pos) { while (pos > 0 && s[pos - 1] != '\n') --pos; return pos; }
        size_t LineEnd(const std::string& s, size_t pos) { const size_t e = s.find('\n', pos); return e == std::string::npos ? s.size() : e + 1; }
        int    LineOf(const std::string& s, size_t pos) { int n = 0; for (size_t i = 0; i < pos && i < s.size(); ++i) if (s[i] == '\n') ++n; return n; }

        bool IsEventName(const std::string& n) { return n == "Start" || n == "Update" || n == "FixedUpdate" || n == "Draw" || n == "End"; }

        // Which methods of a class the graph shows, in file order (indexes into ci.members).
        bool Eligible(const std::string& s, const C::Member& m) {
            if (m.kind != C::Member::Kind::Method || !m.paramsOk || m.generic) return false;
            if (m.bodyOpen != C::npos) return true;
            return m.exprBegin != C::npos && C::ParseExpression(s, m.exprBegin, m.exprEnd) != nullptr;
        }

        std::vector<size_t> ManagedMethods(const std::string& s, const C::ClassInfo& ci) {
            std::vector<size_t> out;
            std::set<std::string> names;
            for (size_t i = 0; i < ci.members.size(); ++i)
                if (Eligible(s, ci.members[i]) && names.insert(ci.members[i].name).second) out.push_back(i);
            return out;
        }

        // The text of a member's leading comments and [attributes], without the indentation of the class.
        std::string Dedented(const std::string& s, size_t begin, size_t end, const std::string& indent) {
            std::string text = s.substr(begin, end > begin ? end - begin : 0);
            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
            std::string out;
            size_t at = 0;
            bool first = true;
            while (at <= text.size()) {
                const size_t nl = text.find('\n', at);
                std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!first && line.compare(0, indent.size(), indent) == 0) line = line.substr(indent.size());
                else if (!first) line = C::Trim(line).empty() ? "" : line;
                out += (first ? "" : "\n") + line;
                first = false;
                if (nl == std::string::npos) break;
                at = nl + 1;
            }
            return out;
        }

        // ---- literals ----
        bool ParseNumber(const std::string& text, bool& isReal, double& value) {
            std::string t;
            for (const char c : text) if (c != '_') t += c;
            if (t.empty()) return false;
            const bool hex = t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X');
            isReal = false;
            if (hex) { value = static_cast<double>(std::strtoll(t.c_str(), nullptr, 16)); return true; }
            while (!t.empty() && (t.back() == 'f' || t.back() == 'F' || t.back() == 'd' || t.back() == 'D' || t.back() == 'm' || t.back() == 'M')) { isReal = true; t.pop_back(); }
            while (!t.empty() && (t.back() == 'l' || t.back() == 'L' || t.back() == 'u' || t.back() == 'U')) t.pop_back();
            if (t.find_first_of(".eE") != std::string::npos) isReal = true;
            char* end = nullptr;
            value = std::strtod(t.c_str(), &end);
            return end && *end == 0 && !t.empty();
        }

        bool Unescape(const std::string& lit, std::string& out) {   // "..." only (no verbatim, no interpolation)
            if (lit.size() < 2 || lit[0] != '"' || lit.back() != '"') return false;
            out.clear();
            for (size_t i = 1; i + 1 < lit.size(); ++i) {
                if (lit[i] != '\\') { out += lit[i]; continue; }
                if (++i + 1 > lit.size() - 1 + 1) return false;
                switch (lit[i]) {
                case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break;
                case '"': out += '"'; break; case '\\': out += '\\'; break; case '\'': out += '\''; break; case '0': out += '\0'; break;
                default: return false;
                }
            }
            return true;
        }

        const C::Expr* Strip(const C::Expr* e) { while (e && e->kind == C::Expr::Kind::Paren && e->kids.size() == 1) e = e->kids[0].get(); return e; }

        bool PureNames(const C::Expr& e) {
            if (e.kind == C::Expr::Kind::Name) return true;
            if (e.kind == C::Expr::Kind::Member && !e.conditional && e.kids.size() == 1) return PureNames(*e.kids[0]);
            return false;
        }

        // ============================================================================================================
        //  Reader
        // ============================================================================================================
        class Reader {
        public:
            Reader(const std::string& cs, ScriptGraph& g, std::string indent, std::vector<std::string>& warnings)
                : m_s(cs), m_g(g), m_indent(std::move(indent)), m_warn(warnings) {}

            std::unordered_map<int, std::pair<size_t, size_t>> spans;

            void FillBody(int hat, const C::Member& m) {
                m_comments.clear(); m_used.clear();
                if (m.bodyOpen != C::npos) {
                    C::ParsedBlock pb = C::ParseStatements(m_s, m.bodyOpen + 1, m.bodyClose);
                    m_comments = std::move(pb.comments);
                    m_used.assign(m_comments.size(), false);
                    const int first = Chain(pb.stmts, m.bodyOpen + 1, m.bodyClose);
                    if (first) m_g.Connect(hat, kNext, first, kFlowInPin);
                }
                else {
                    C::ExprP e = C::ParseExpression(m_s, m.exprBegin, m.exprEnd);
                    m_comments.clear(); m_used.clear();
                    int first;
                    if (m.type == "void") {   // void F() => Call();  is one statement
                        C::Stmt st;
                        st.kind = C::Stmt::Kind::ExprS; st.expr = e; st.begin = m.exprBegin; st.end = m.exprEnd;
                        while (st.begin < st.end && std::isspace(static_cast<unsigned char>(m_s[st.begin]))) ++st.begin;
                        while (st.end > st.begin && std::isspace(static_cast<unsigned char>(m_s[st.end - 1]))) --st.end;
                        first = ExpressionStatement(st);
                        if (GraphNode* n = m_g.Find(first)) {
                            if (n->type != "Code.Statement") { n->raw = ""; n->rawHash = ""; }
                        }
                    }
                    else {
                        first = m_g.AddNode("Flow.Return", 0, 0, json{ { "hasValue", true } });
                        Bind(first, "value", e);
                    }
                    m_g.Connect(hat, kNext, first, kFlowInPin);
                }
            }

        private:
            const std::string& m_s;
            ScriptGraph&       m_g;
            std::string        m_indent;
            std::vector<std::string>& m_warn;
            std::vector<C::Comment>   m_comments;
            std::vector<bool>         m_used;

            // ---- comments ----
            bool FirstOnLine(size_t pos) const {
                for (size_t k = LineStart(m_s, pos); k < pos; ++k) if (m_s[k] != ' ' && m_s[k] != '\t') return false;
                return true;
            }

            std::string StmtIndent(size_t pos) const {
                const size_t b = LineStart(m_s, pos);
                size_t e = b;
                while (e < m_s.size() && (m_s[e] == ' ' || m_s[e] == '\t')) ++e;
                return m_s.substr(b, e - b);
            }

            std::string TakeLead(size_t prevEnd, size_t begin, bool havePrev) {
                std::string lead;
                size_t firstCommentAt = begin;
                bool any = false;
                for (size_t i = 0; i < m_comments.size(); ++i) {
                    const C::Comment& c = m_comments[i];
                    if (m_used[i] || c.begin < prevEnd || c.end > begin || !FirstOnLine(c.begin)) continue;
                    if (!any) firstCommentAt = c.begin;
                    any = true;
                    m_used[i] = true;
                    lead += (lead.empty() ? "" : "\n") + Dedented(m_s, c.begin, c.end, StmtIndent(c.begin));
                }
                bool blank = false;
                if (havePrev && firstCommentAt > prevEnd) {
                    int nl = 0;
                    for (size_t k = prevEnd; k < firstCommentAt; ++k) if (m_s[k] == '\n') ++nl;
                    blank = nl >= 2;
                }
                else if (havePrev && !any) {
                    int nl = 0;
                    for (size_t k = prevEnd; k < begin; ++k) if (m_s[k] == '\n') ++nl;
                    blank = nl >= 2;
                }
                if (blank) lead = "\n" + lead;
                return lead;
            }

            std::string TakeTrail(size_t end) {
                for (size_t i = 0; i < m_comments.size(); ++i) {
                    const C::Comment& c = m_comments[i];
                    if (m_used[i] || c.begin < end) continue;
                    bool sameLine = true;
                    for (size_t k = end; k < c.begin; ++k) if (m_s[k] != ' ' && m_s[k] != '\t') sameLine = false;
                    if (!sameLine) return "";
                    m_used[i] = true;
                    return m_s.substr(end, c.end - end);
                }
                return "";
            }

            // ---- values ----
            int NewNode(const char* type, const json& config = json::object()) { return m_g.AddNode(type, 0.0f, 0.0f, config); }

            bool Literal(const PinDesc& pin, const C::Expr* e, json& out) {
                e = Strip(e);
                if (!e) return false;
                bool neg = false;
                if (e->kind == C::Expr::Kind::Unary && e->op == "-" && e->kids.size() == 1 && e->kids[0]->kind == C::Expr::Kind::Number) { neg = true; e = e->kids[0].get(); }
                using K = C::Expr::Kind;
                switch (pin.type) {
                case PinType::Bool: if (e->kind == K::Bool && !neg) { out = e->boolValue; return true; } return false;
                case PinType::Int: case PinType::Float: case PinType::Any: {
                    if (e->kind == K::Number) {
                        bool real; double v;
                        if (!ParseNumber(e->text, real, v)) return false;
                        if (neg) v = -v;
                        if (pin.type == PinType::Int) { if (real) return false; out = static_cast<long long>(v); return true; }
                        if (pin.type == PinType::Any && !real) { out = static_cast<long long>(v); return true; }
                        out = v;
                        return true;
                    }
                    if (neg) return false;
                    if (pin.type == PinType::Any) {
                        if (e->kind == K::Bool) { out = e->boolValue; return true; }
                        if (e->kind == K::Null) { out = MakeExprValue("null"); return true; }
                        if (e->kind == K::String && e->op.empty()) { std::string t; if (Unescape(e->text, t)) { out = t; return true; } }
                        if (!pin.csType.empty() && pin.csType != "object" && pin.csType != "object?" && PureNames(*e) && e->kind != K::Name) { out = MakeExprValue(e->text); return true; }
                    }
                    return false;
                }
                case PinType::String: {
                    if (neg || e->kind != K::String || !e->op.empty()) return false;
                    std::string t;
                    if (!Unescape(e->text, t)) return false;
                    out = t;
                    return true;
                }
                case PinType::Vector2: {
                    if (neg || e->kind != K::New || e->op != "Vector2" || e->kids.size() != 2) return false;
                    json arr = json::array();
                    for (const C::ExprP& k : e->kids) {
                        const C::Expr* x = Strip(k.get());
                        bool ng = false;
                        if (x->kind == K::Unary && x->op == "-" && x->kids.size() == 1) { ng = true; x = x->kids[0].get(); }
                        bool real; double v;
                        if (x->kind != K::Number || !ParseNumber(x->text, real, v)) return false;
                        arr.push_back(ng ? -v : v);
                    }
                    out = arr;
                    return true;
                }
                case PinType::Entity: if (e->kind == K::Null && !neg) { out = MakeExprValue("null"); return true; } return false;
                default: return false;
                }
            }

            void Bind(int node, const std::string& pin, const C::ExprP& e) {
                GraphNode* n = m_g.Find(node);
                if (!n || !n->desc || !e) return;
                const PinDesc* pd = nullptr;
                for (const PinDesc& p : n->desc->inputs) if (p.name == pin) pd = &p;
                if (!pd) return;
                json lit;
                if (!pd->rawText && Literal(*pd, e.get(), lit)) { n->values[pin] = lit; return; }
                const int v = ValueNode(e);
                std::string why;
                if (!v || !m_g.Connect(v, "value", node, pin, &why)) {
                    if (v) m_g.RemoveNode(v);
                    m_g.SetValue(node, pin, MakeExprValue(e->text));
                }
            }

            // Binds the arguments of a call to the inputs of `node`. false: they do not fit (the caller keeps the text).
            bool BindArgs(int node, const C::Expr& call) {
                GraphNode* n = m_g.Find(node);
                const NodeDesc& base = *FindNodeDesc(n->type);
                const size_t args = call.kids.size() - 1;
                size_t positional = 0;
                for (size_t i = 0; i < args; ++i) if (call.argNames[i].empty()) ++positional;
                if (!base.variadic.empty()) {
                    size_t fixed = 0;
                    for (const PinDesc& p : base.inputs) if (p.name != "target" && p.name != base.variadic) ++fixed;
                    const int extra = static_cast<int>(positional > fixed ? positional - fixed : 0);
                    n->config["count"] = extra;
                    m_g.Refresh(node);
                    n = m_g.Find(node);
                }
                std::vector<const PinDesc*> pins;
                for (const PinDesc& p : n->desc->inputs) if (p.name != "target") pins.push_back(&p);
                std::set<std::string> bound;
                size_t pi = 0;
                for (size_t i = 0; i < args; ++i) {
                    const C::ExprP& arg = call.kids[i + 1];
                    const PinDesc* pin = nullptr;
                    if (call.argNames[i].empty()) { if (pi >= pins.size()) return false; pin = pins[pi++]; }
                    else { for (const PinDesc* p : pins) if (p->name == call.argNames[i]) pin = p; if (!pin) return false; }
                    if (!bound.insert(pin->name).second) return false;
                    Bind(node, pin->name, arg);
                }
                for (const PinDesc* p : pins) if (!p->optional && !bound.count(p->name) && n->desc->variadic.empty()) return false;
                return true;
            }

            static std::string CalleeName(const C::Expr& call, const C::Expr*& target) {
                target = nullptr;
                const C::Expr* c = call.kids[0].get();
                if (c->kind == C::Expr::Kind::Name) return c->op;
                if (c->kind == C::Expr::Kind::Member && !c->conditional && c->kids.size() == 1) { target = c->kids[0].get(); return c->op; }
                return "";
            }

            // A call as a node; 0 when it is not one of ours (the call stays as text).
            int CallNode(const C::ExprP& ep, bool wantValue) {
                const C::Expr& call = *ep;
                const C::Expr* target = nullptr;
                const std::string name = CalleeName(call, target);
                if (name.empty()) return 0;

                if (!target) {
                    for (const FuncSig& f : m_g.Functions()) {
                        if (f.name != name) continue;
                        const bool value = f.returns != "void";
                        if (value != wantValue) return 0;
                        const int id = NewNode(value ? "Call.Value" : "Call.Do", json{ { "target", name } });
                        // bind by the function's parameter names (the nodes vector can grow while binding: keep the desc, not the node)
                        const std::shared_ptr<const NodeDesc> desc = m_g.Find(id)->desc;
                        std::set<std::string> bound;
                        size_t pi = 0;
                        for (size_t i = 0; i + 1 < call.kids.size(); ++i) {
                            const PinDesc* pin = nullptr;
                            if (call.argNames[i].empty()) { if (pi < desc->inputs.size()) pin = &desc->inputs[pi++]; }
                            else for (const PinDesc& p : desc->inputs) if (p.name == call.argNames[i]) pin = &p;
                            if (!pin || !bound.insert(pin->name).second) { RemoveWithInputs(id); return 0; }
                            Bind(id, pin->name, call.kids[i + 1]);
                        }
                        for (const PinDesc& p : desc->inputs) if (!p.optional && !bound.count(p.name)) { RemoveWithInputs(id); return 0; }
                        return id;
                    }
                }
                const NodeDesc* d = FindCallDesc(name, target != nullptr);
                if (!d || (!target && d->hasTarget && false)) return 0;
                if (target && !d->hasTarget) return 0;
                if (wantValue && d->kind != NodeKind::Value) return 0;
                if (!wantValue && d->kind == NodeKind::Value) return 0;
                const int id = NewNode(d->type.c_str());
                if (!BindArgs(id, call)) { RemoveWithInputs(id); return 0; }
                if (target) {
                    C::ExprP t;   // the receiver as its own expression tree
                    t = call.kids[0]->kids[0];
                    Bind(id, "target", t);
                }
                return id;
            }

            void RemoveWithInputs(int id) {
                std::vector<int> upstream;
                for (const GraphLink& l : m_g.links) if (l.to == id && l.toPin != kFlowInPin) upstream.push_back(l.from);
                for (const int u : upstream) RemoveWithInputs(u);
                m_g.RemoveNode(id);
            }

            int RawValue(const C::Expr& e) {
                const int id = NewNode("Expr.Raw");
                m_g.SetValue(id, "code", e.text);
                return id;
            }

            // An expression as a value node. Never 0 (anything it cannot map is an Expression node).
            int ValueNode(const C::ExprP& ep) {
                using K = C::Expr::Kind;
                const C::Expr* e = Strip(ep.get());
                if (!e) return 0;
                C::ExprP sp;
                for (C::ExprP x = ep; x; ) { if (x->kind == K::Paren && x->kids.size() == 1) x = x->kids[0]; else { sp = x; break; } }
                switch (e->kind) {
                case K::Name: {
                    const int id = NewNode("Var.Get");
                    m_g.SetValue(id, "name", e->op);
                    return id;
                }
                case K::Member:
                    if (PureNames(*e)) return RawValue(*e);
                    if (!e->conditional && e->kids.size() == 1) {
                        const int id = NewNode("Expr.Member");
                        m_g.SetValue(id, "name", e->op);
                        Bind(id, "target", e->kids[0]);
                        return id;
                    }
                    return RawValue(*e);
                case K::Call: {
                    const int id = CallNode(sp, true);
                    return id ? id : RawValue(*e);
                }
                case K::Binary: {
                    if (e->kids.size() != 2) return RawValue(*e);
                    const std::string& op = e->op;
                    const char* type = nullptr;
                    if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%") type = "Op.Math";
                    else if (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=") type = "Op.Compare";
                    else if (op == "&&" || op == "||") type = "Op.Logic";
                    if (!type) return RawValue(*e);
                    const int id = NewNode(type);
                    m_g.SetValue(id, "op", op);
                    Bind(id, "a", e->kids[0]);
                    Bind(id, "b", e->kids[1]);
                    return id;
                }
                case K::Unary:
                    if (e->kids.size() == 1 && e->op == "!") { const int id = NewNode("Op.Not"); Bind(id, "a", e->kids[0]); return id; }
                    if (e->kids.size() == 1 && e->op == "-") { const int id = NewNode("Op.Negate"); Bind(id, "a", e->kids[0]); return id; }
                    return RawValue(*e);
                case K::Cond: {
                    if (e->kids.size() != 3) return RawValue(*e);
                    const int id = NewNode("Op.Select");
                    Bind(id, "condition", e->kids[0]);
                    Bind(id, "a", e->kids[1]);
                    Bind(id, "b", e->kids[2]);
                    return id;
                }
                case K::Cast: {
                    static const std::set<std::string> ok = { "int", "float", "double", "long", "uint", "byte", "bool", "string" };
                    if (e->kids.size() != 1 || !ok.count(e->op)) return RawValue(*e);
                    const int id = NewNode("Op.Cast");
                    m_g.SetValue(id, "type", e->op);
                    Bind(id, "value", e->kids[0]);
                    return id;
                }
                case K::New:
                    if (e->op == "Vector2" && e->kids.size() == 2 && e->argNames[0].empty() && e->argNames[1].empty()) {
                        const int id = NewNode("Vector2.Make");
                        Bind(id, "x", e->kids[0]);
                        Bind(id, "y", e->kids[1]);
                        return id;
                    }
                    return RawValue(*e);
                default:
                    return RawValue(*e);
                }
            }

            // ---- statements ----
            std::string RawText(size_t begin, size_t end) const { return Dedented(m_s, begin, end, StmtIndent(begin)); }

            int CodeNode(size_t begin, size_t end) {
                const int id = NewNode("Code.Statement");
                m_g.SetValue(id, "code", RawText(begin, end));
                return id;
            }

            std::vector<C::StmtP> BodyOf(const C::StmtP& body) {
                if (!body) return {};
                if (body->kind == C::Stmt::Kind::Block) return body->stmts;
                return { body };
            }

            int Body(int owner, const char* pin, const C::StmtP& body, size_t after) {
                if (!body) return 0;
                const bool block = body->kind == C::Stmt::Kind::Block;
                const int first = Chain(BodyOf(body), block ? body->begin : after, block ? body->end - 1 : C::npos);
                if (first) m_g.Connect(owner, pin, first, kFlowInPin);
                if (!block) {
                    if (GraphNode* n = m_g.Find(owner)) {
                        n->bare = true;
                        if (first && !body->stmts.size()) {
                            // same line as the header: if (x) y();
                            const size_t from = std::min(after, body->begin);
                            bool sameLine = true;
                            for (size_t k = from; k < body->begin; ++k) if (m_s[k] == '\n') sameLine = false;
                            (void)sameLine;
                        }
                        const size_t headEnd = m_s.rfind(')', body->begin);
                        bool sameLine = headEnd != std::string::npos;
                        for (size_t k = headEnd == std::string::npos ? 0 : headEnd; k < body->begin; ++k) if (m_s[k] == '\n') sameLine = false;
                        if (sameLine) n->config["inline"] = true;
                    }
                }
                return first;
            }

            int Statement(const C::Stmt& st, size_t prevEnd, bool havePrev) {
                using K = C::Stmt::Kind;
                const std::string lead = TakeLead(prevEnd, st.begin, havePrev);
                int id = 0;
                bool leaf = true;
                switch (st.kind) {
                case K::Local: {
                    id = NewNode("Var.Declare");
                    m_g.SetValue(id, "type", st.type);
                    m_g.SetValue(id, "name", st.name);
                    if (st.expr) Bind(id, "value", st.expr); else m_g.SetValue(id, "value", MakeExprValue(""));
                    break;
                }
                case K::ExprS: id = ExpressionStatement(st); break;
                case K::If: {
                    leaf = false;
                    id = NewNode("Flow.If");
                    Bind(id, "Condition", st.expr);
                    Body(id, "True", st.body, st.begin);
                    if (st.elseBody) {
                        if (st.elseBody->kind == K::If) {
                            const int e = Statement(*st.elseBody, st.body ? st.body->end : st.begin, false);
                            if (e) m_g.Connect(id, "False", e, kFlowInPin);
                        }
                        else {
                            const bool block = st.elseBody->kind == K::Block;
                            const int first = Chain(BodyOf(st.elseBody), block ? st.elseBody->begin : st.body->end, block ? st.elseBody->end - 1 : C::npos);
                            if (first) m_g.Connect(id, "False", first, kFlowInPin);
                        }
                    }
                    break;
                }
                case K::While: case K::DoWhile: {
                    leaf = false;
                    id = NewNode(st.kind == K::While ? "Flow.While" : "Flow.DoWhile");
                    Bind(id, "Condition", st.expr);
                    Body(id, "Body", st.body, st.begin);
                    break;
                }
                case K::For: { leaf = false; id = ForStatement(st); break; }
                case K::ForEach: {
                    leaf = false;
                    id = NewNode("Flow.ForEach");
                    m_g.SetValue(id, "type", st.type);
                    m_g.SetValue(id, "name", st.name);
                    Bind(id, "collection", st.expr);
                    Body(id, "Body", st.body, st.begin);
                    break;
                }
                case K::Switch: {
                    leaf = false;
                    json cases = json::array();
                    for (const C::SwitchSection& sec : st.sections) cases.push_back(sec.labels);
                    id = NewNode("Flow.Switch", json{ { "cases", cases } });
                    Bind(id, "value", st.expr);
                    for (size_t i = 0; i < st.sections.size(); ++i) {
                        const C::SwitchSection& sec = st.sections[i];
                        const int first = Chain(sec.body, sec.begin, C::npos);
                        if (first) m_g.Connect(id, "case" + std::to_string(i), first, kFlowInPin);
                    }
                    break;
                }
                case K::Return: {
                    id = NewNode("Flow.Return", json{ { "hasValue", st.expr != nullptr } });
                    if (st.expr) Bind(id, "value", st.expr);
                    break;
                }
                case K::Break: id = NewNode("Flow.Break"); break;
                case K::Continue: id = NewNode("Flow.Continue"); break;
                case K::Throw: {
                    if (!st.expr) { id = CodeNode(st.begin, st.end); break; }
                    id = NewNode("Flow.Throw");
                    Bind(id, "exception", st.expr);
                    break;
                }
                default: id = CodeNode(st.begin, st.end); break;
                }
                GraphNode* n = m_g.Find(id);
                if (!n) return 0;
                n->lead = lead;
                n->trail = TakeTrail(st.end);
                spans[id] = { st.begin, st.end };
                if (n->type != "Code.Statement") {
                    n->raw = RawText(st.begin, st.end);
                    n->rawHash = HashText(m_g.NodeText(id));
                }
                (void)leaf;
                return id;
            }

            int ExpressionStatement(const C::Stmt& st) {
                using K = C::Expr::Kind;
                const C::Expr* e = st.expr.get();
                if (e->kind == K::Assign) {
                    static const std::set<std::string> ok = { "=", "+=", "-=", "*=", "/=", "%=" };
                    if (ok.count(e->op) && e->kids.size() == 2) {
                        const int id = NewNode("Var.Set");
                        m_g.SetValue(id, "target", e->kids[0]->text);
                        m_g.SetValue(id, "op", e->op);
                        Bind(id, "value", e->kids[1]);
                        return id;
                    }
                }
                if ((e->kind == K::Postfix || (e->kind == K::Unary && (e->op == "++" || e->op == "--"))) && e->kids.size() == 1) {
                    const int id = NewNode("Var.Set");
                    m_g.SetValue(id, "target", e->kids[0]->text);
                    m_g.SetValue(id, "op", e->op);
                    return id;
                }
                if (e->kind == K::Call) {
                    if (const int id = CallNode(st.expr, false)) return id;
                    if (const int v = CallNode(st.expr, true)) {
                        const int ev = NewNode("Eval.Do");
                        std::string why;
                        if (m_g.Connect(v, "value", ev, "value", &why)) return ev;
                        m_g.RemoveNode(ev);
                        RemoveWithInputs(v);
                    }
                }
                return CodeNode(st.begin, st.end);
            }

            int ForStatement(const C::Stmt& st) {
                using K = C::Expr::Kind;
                // canonical: for (int i = a; i < b; i++)  /  i += s  /  i > b; i--  /  i -= s
                bool canonical = false;
                std::string counter;
                long long step = 1;
                const C::Expr* cond = st.cond.get();
                const C::Expr* incr = st.incr.get();
                if (st.init && st.init->kind == C::Stmt::Kind::Local && st.init->type == "int" && st.init->expr && cond && incr &&
                    cond->kind == K::Binary && (cond->op == "<" || cond->op == ">") && cond->kids.size() == 2 &&
                    cond->kids[0]->kind == K::Name && cond->kids[0]->op == st.init->name) {
                    counter = st.init->name;
                    const bool down = cond->op == ">";
                    bool okStep = false;
                    if ((incr->kind == K::Postfix || incr->kind == K::Unary) && incr->kids.size() == 1 && incr->kids[0]->kind == K::Name && incr->kids[0]->op == counter) {
                        if (incr->op == "++" && !down) { step = 1; okStep = true; }
                        if (incr->op == "--" && down) { step = -1; okStep = true; }
                    }
                    else if (incr->kind == K::Assign && incr->kids.size() == 2 && incr->kids[0]->kind == K::Name && incr->kids[0]->op == counter &&
                             incr->kids[1]->kind == K::Number && (incr->op == "+=" || incr->op == "-=")) {
                        bool real; double v;
                        if (ParseNumber(incr->kids[1]->text, real, v) && !real && v > 1) {
                            if (incr->op == "+=" && !down) { step = static_cast<long long>(v); okStep = true; }
                            if (incr->op == "-=" && down) { step = -static_cast<long long>(v); okStep = true; }
                        }
                    }
                    canonical = okStep;
                }
                int id;
                if (canonical) {
                    id = NewNode("Flow.For");
                    m_g.SetValue(id, "counter", counter);
                    Bind(id, "from", st.init->expr);
                    Bind(id, "to", cond->kids[1]);
                    m_g.SetValue(id, "step", step);
                }
                else {
                    id = NewNode("Flow.ForRaw");
                    // the header: between the ( after "for" and its matching )
                    const C::Lexed lx = C::Lex(m_s, st.begin, st.end);
                    size_t open = C::npos, close = C::npos;
                    int depth = 0;
                    for (const C::Token& t : lx.tokens) {
                        if (t.kind != C::Token::Kind::Punct) continue;
                        const char c = m_s[t.begin];
                        if (c == '(') { if (depth++ == 0 && open == C::npos) open = t.end; }
                        else if (c == ')') { if (--depth == 0) { close = t.begin; break; } }
                    }
                    m_g.SetValue(id, "header", open != C::npos && close != C::npos ? C::SliceTrim(m_s, open, close) : "");
                }
                Body(id, "Body", st.body, st.begin);
                return id;
            }

            // The statements of a block. `closeAt`: where the block ends (comments left before it become Code nodes).
            int Chain(const std::vector<C::StmtP>& stmts, size_t boundary, size_t closeAt) {
                int first = 0, prev = 0;
                size_t prevEnd = boundary;
                bool havePrev = false;
                for (const C::StmtP& st : stmts) {
                    const int id = Statement(*st, prevEnd, havePrev);
                    if (id) {
                        if (prev) m_g.Connect(prev, kNext, id, kFlowInPin); else first = id;
                        prev = id;
                    }
                    prevEnd = st->end;
                    havePrev = true;
                }
                if (closeAt != C::npos) {   // comments after the last statement
                    for (size_t i = 0; i < m_comments.size(); ++i) {
                        const C::Comment& c = m_comments[i];
                        if (m_used[i] || c.begin < prevEnd || c.end > closeAt) continue;
                        m_used[i] = true;
                        const int id = NewNode("Code.Statement");
                        m_g.SetValue(id, "code", Dedented(m_s, c.begin, c.end, StmtIndent(c.begin)));
                        spans[id] = { c.begin, c.end };
                        if (prev) m_g.Connect(prev, kNext, id, kFlowInPin); else first = id;
                        prev = id;
                    }
                }
                return first;
            }
        };

        json ParseJson(const std::string& text) {
            if (text.empty()) return json();
            return json::parse(text, nullptr, false);
        }

    } // namespace

    // ================================================================================================================
    //  Read
    // ================================================================================================================
    ScriptSource::ReadResult ScriptSource::Read(const std::string& cs, const std::string& className, const std::string& layoutJson) {
        ReadResult res;
        ScriptGraph& g = res.graph;
        g.name = className;
        const C::ClassInfo ci = C::ScanClass(cs, className);
        if (!ci.found) return res;
        res.foundClass = true;
        if (g.name.empty()) g.name = ci.name;

        // variables
        for (const C::Member& m : ci.members) {
            if (m.kind != C::Member::Kind::Field || m.multi) continue;
            Variable v;
            v.name = m.name; v.type = m.type; v.mods = m.mods;
            if (m.initBegin != C::npos) v.init = C::SliceTrim(cs, m.initBegin, m.initEnd);
            v.doc = Dedented(cs, m.begin, m.declBegin, ci.indent);
            while (!v.doc.empty() && (v.doc.back() == ' ' || v.doc.back() == '\t')) v.doc.pop_back();
            v.raw = cs.substr(m.begin, m.end - m.begin);
            v.rawHash = HashText(ScriptGraph::VariableDecl(v, ""));
            g.knownVariables.push_back(v.name);
            g.variables.push_back(std::move(v));
        }

        // pass 1: a hat for every method the graph can show (so calls between methods find each other)
        const std::vector<size_t> managed = ManagedMethods(cs, ci);
        std::map<size_t, int> hatOf;
        for (const size_t idx : managed) {
            const C::Member& m = ci.members[idx];
            json config = json::object();
            config["mods"] = m.mods;
            std::string doc = Dedented(cs, m.begin, m.declBegin, ci.indent);
            while (!doc.empty() && (doc.back() == ' ' || doc.back() == '\t')) doc.pop_back();
            if (!doc.empty()) config["doc"] = doc;
            config["orig"] = m.name;
            if (m.bodyOpen == C::npos) config["exprBody"] = true;
            const bool entityHit = m.name == "Hit" && m.params.size() == 1 && m.params[0].type == "Entity" && m.params[0].name == "other" && m.type == "void";
            const bool event = m.type == "void" && ((IsEventName(m.name) && m.params.empty()) || entityHit);
            int id;
            if (event) id = g.AddNode("Event." + m.name, 0, 0, config);
            else {
                std::vector<FuncSig::Param> ps;
                for (const C::Param& p : m.params) ps.push_back({ p.name, p.type, p.defaultValue });
                json fc = MakeFuncConfig(m.name, m.type, ps, m.mods);
                for (auto it = config.begin(); it != config.end(); ++it) if (it.key() != "mods") fc[it.key()] = it.value();
                if (m.bodyOpen == C::npos) fc["exprBody"] = true;
                id = g.AddNode("Func.Define", 0, 0, fc);
            }
            hatOf[idx] = id;
            g.knownMethods.push_back(m.name);
        }
        for (size_t i = 0; i < ci.members.size(); ++i) {
            const C::Member& m = ci.members[i];
            if (m.kind != C::Member::Kind::Method || hatOf.count(i)) continue;
            if (!m.paramsOk || m.generic) continue;
            FuncSig f; f.name = m.name; f.returns = m.type; f.mods = m.mods; f.inGraph = false;
            for (const C::Param& p : m.params) f.params.push_back({ p.name, p.type, p.defaultValue });
            g.externalFuncs.push_back(std::move(f));
        }

        // pass 2: the bodies
        Reader reader(cs, g, ci.indent, res.warnings);
        for (const size_t idx : managed) reader.FillBody(hatOf[idx], ci.members[idx]);
        for (const auto& [idx, hat] : hatOf) {
            GraphNode* h = g.Find(hat);
            h->config["gen"] = HashText(g.GenerateMethod(hat, ci.indent));
            (void)idx;
        }
        for (const auto& [id, span] : reader.spans) {
            std::vector<int>& lines = res.nodeLines[id];
            const int a = LineOf(cs, span.first), b = LineOf(cs, span.second > span.first ? span.second - 1 : span.first);
            for (int l = a; l <= b; ++l) lines.push_back(l);
        }

        // layout
        const json layout = ParseJson(layoutJson);
        std::vector<int> needLayout;
        float bottomY = 0.0f;
        for (const auto& [idx, hat] : hatOf) {
            const C::Member& m = ci.members[idx];
            bool placed = false;
            if (layout.is_object() && layout.value("version", 0) == 3 && layout.contains("methods") && layout["methods"].is_object()) {
                const json& methods = layout["methods"];
                const auto it = methods.find(m.name);
                if (it != methods.end() && it->is_object() && it->value("hash", std::string()) == HashText(cs.substr(m.begin, m.end - m.begin)) &&
                    it->contains("pos") && (*it)["pos"].is_array()) {
                    const std::vector<int> order = g.CanonicalOrder(hat);
                    const json& pos = (*it)["pos"];
                    if (pos.size() == order.size()) {
                        for (size_t k = 0; k < order.size(); ++k) {
                            GraphNode* n = g.Find(order[k]);
                            if (pos[k].is_array() && pos[k].size() == 2 && pos[k][0].is_number() && pos[k][1].is_number()) { n->x = pos[k][0].get<float>(); n->y = pos[k][1].get<float>(); bottomY = std::max(bottomY, n->y + NodeMetrics::Height(*n->desc)); }
                        }
                        placed = true;
                    }
                }
            }
            if (!placed) needLayout.push_back(hat);
        }
        if (!needLayout.empty()) g.AutoLayoutHats(needLayout, bottomY > 0.0f ? bottomY + 130.0f : 0.0f);
        return res;
    }

    std::string ScriptSource::MakeLayout(const ScriptGraph& graph, const std::string& cs) {
        json methods = json::object();
        const C::ClassInfo ci = C::ScanClass(cs, ClassNameFor(graph.name));
        if (ci.found) {
            const std::vector<size_t> managed = ManagedMethods(cs, ci);
            for (const int hat : graph.Hats()) {
                const std::string name = graph.MethodName(hat);
                for (const size_t idx : managed) {
                    const C::Member& m = ci.members[idx];
                    if (m.name != name) continue;
                    json pos = json::array();
                    for (const int id : graph.CanonicalOrder(hat))
                        if (const GraphNode* n = graph.Find(id)) pos.push_back(json::array({ std::round(n->x), std::round(n->y) }));
                    methods[name] = json{ { "hash", HashText(cs.substr(m.begin, m.end - m.begin)) }, { "pos", std::move(pos) } };
                    break;
                }
            }
        }
        return json{ { "version", 3 }, { "methods", std::move(methods) } }.dump(1);
    }

    // ================================================================================================================
    //  Write
    // ================================================================================================================
    ScriptSource::WriteResult ScriptSource::Write(const std::string& cs, const ScriptGraph& graph) {
        WriteResult res;
        const C::ClassInfo ci = C::ScanClass(cs, ClassNameFor(graph.name));
        if (!ci.found) { res.error = "The class " + ClassNameFor(graph.name) + " was not found in the file."; return res; }

        res.diagnostics = graph.Diagnose();
        std::set<std::string> varNames;
        for (const Variable& v : graph.variables) {
            if (v.name.empty() || std::isdigit(static_cast<unsigned char>(v.name[0])) || C::IsKeyword(v.name))
                res.diagnostics.push_back({ Diagnostic::Severity::Error, 0, "'" + v.name + "' is not a valid variable name." });
            else if (!varNames.insert(v.name).second)
                res.diagnostics.push_back({ Diagnostic::Severity::Error, 0, "There are two variables called " + v.name + "." });
        }
        if (res.HasErrors()) {
            for (const Diagnostic& d : res.diagnostics) if (d.severity == Diagnostic::Severity::Error) { res.error = d.message; break; }
            return res;
        }

        struct Edit { size_t begin = 0, end = 0; std::string text; };
        std::vector<Edit> edits;
        const std::vector<size_t> managed = ManagedMethods(cs, ci);
        std::set<size_t> matched;
        std::vector<std::string> newMethods;
        const std::string& indent = ci.indent;

        for (const int hat : graph.Hats()) {
            const GraphNode& n = *graph.Find(hat);
            const std::string name = n.type == "Func.Define" ? n.config.value("orig", n.config.value("name", std::string())) : graph.MethodName(hat);
            size_t found = C::npos;
            for (const size_t idx : managed) if (!matched.count(idx) && ci.members[idx].name == name) { found = idx; break; }
            const std::string text = graph.GenerateMethod(hat, indent);
            if (found == C::npos) { newMethods.push_back(text); continue; }
            matched.insert(found);
            const C::Member& m = ci.members[found];
            if (n.config.value("gen", std::string()) == HashText(text)) continue;   // nothing changed: keep the file's text
            edits.push_back({ LineStart(cs, m.begin), m.end, text });
        }
        // methods the graph used to show and no longer has
        std::set<std::string> known(graph.knownMethods.begin(), graph.knownMethods.end());
        std::vector<Edit> deletions;
        for (const size_t idx : managed)
            if (!matched.count(idx) && known.count(ci.members[idx].name)) {
                const C::Member& m = ci.members[idx];
                size_t end = LineEnd(cs, m.end);
                if (end < cs.size() && C::Trim(cs.substr(end, LineEnd(cs, end) - end)).empty()) end = LineEnd(cs, end);   // one blank line with it
                edits.push_back({ LineStart(cs, m.begin), end, "" });
            }

        // variables
        std::map<std::string, size_t> fieldAt;
        size_t lastField = C::npos;
        for (size_t i = 0; i < ci.members.size(); ++i)
            if (ci.members[i].kind == C::Member::Kind::Field && !ci.members[i].multi) { fieldAt.emplace(ci.members[i].name, i); lastField = i; }
        std::set<std::string> kv(graph.knownVariables.begin(), graph.knownVariables.end());
        std::string newVars;
        std::set<std::string> present;
        for (const Variable& v : graph.variables) {
            present.insert(v.name);
            const std::string decl = ScriptGraph::VariableDecl(v, indent);
            const auto it = fieldAt.find(v.name);
            if (it == fieldAt.end()) { newVars += decl + "\n"; continue; }
            if (!v.raw.empty() && v.rawHash == HashText(ScriptGraph::VariableDecl(v, ""))) continue;
            const C::Member& m = ci.members[it->second];
            edits.push_back({ LineStart(cs, m.begin), m.end, decl });
        }
        for (const auto& [name, idx] : fieldAt)
            if (!present.count(name) && kv.count(name)) {
                const C::Member& m = ci.members[idx];
                edits.push_back({ LineStart(cs, m.begin), LineEnd(cs, m.end), "" });
            }
        if (!newVars.empty()) {
            const size_t at = lastField != C::npos ? LineEnd(cs, ci.members[lastField].end) : LineEnd(cs, ci.open);
            edits.push_back({ at, at, newVars });
        }
        if (!newMethods.empty()) {
            std::string text;
            for (const std::string& m : newMethods) text += "\n" + m + "\n";
            const size_t at = LineStart(cs, ci.close);
            std::string before = cs.substr(0, at);
            if (before.size() >= 2 && before[before.size() - 1] == '\n' && before[before.size() - 2] == '{') text.erase(0, 1);   // no blank line right after the brace
            edits.push_back({ at, at, text });
        }

        std::stable_sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.begin > b.begin; });
        res.text = cs;
        for (const Edit& e : edits) res.text.replace(e.begin, e.end - e.begin, e.text);

        // where each node ended up
        const C::ClassInfo after = C::ScanClass(res.text, ClassNameFor(graph.name));
        const std::vector<size_t> now = ManagedMethods(res.text, after);
        for (const int hat : graph.Hats()) {
            const std::string name = graph.MethodName(hat);
            for (const size_t idx : now) {
                const C::Member& m = after.members[idx];
                if (m.name != name) continue;
                const GeneratedMethod body = graph.GenerateBody(hat);
                const int base = m.bodyOpen != C::npos ? LineOf(res.text, m.bodyOpen) + 1 : LineOf(res.text, m.declBegin);
                res.nodeLines[hat].push_back(LineOf(res.text, m.declBegin));
                for (const auto& [id, lines] : body.nodeLines) for (const int l : lines) res.nodeLines[id].push_back(base + l);
                break;
            }
        }
        res.layout = MakeLayout(graph, res.text);
        res.ok = true;
        return res;
    }

    // ================================================================================================================
    //  Which class is the script?
    // ================================================================================================================
    bool ScriptSource::DerivesFromScript(const std::string& cs) { return !FirstScriptClass(cs).empty(); }

    std::string ScriptSource::FirstScriptClass(const std::string& cs) {
        for (const C::ClassInfo& c : C::ScanClasses(cs))
            for (const std::string& b : c.bases) if (b == "Script" || b == "Sage.Script") return c.name;
        return "";
    }

} // namespace Sage
