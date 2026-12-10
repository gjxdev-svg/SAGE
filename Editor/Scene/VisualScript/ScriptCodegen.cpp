// Put this file in Editor/Scene/VisualScript/ScriptCodegen.cpp
// Graph -> C#. Part of ScriptGraph (see ScriptGraph.h).
#include "Scene/VisualScript/CSharpSyntax.h"
#include "Scene/VisualScript/ScriptGraph.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace Sage {

    using nlohmann::json;

    bool GeneratedMethod::HasErrors() const {
        for (const Diagnostic& d : diagnostics) if (d.severity == Diagnostic::Severity::Error) return true;
        return false;
    }

    namespace {

        constexpr int kPrimary = 100;

        struct Ex { std::string text; int prec = kPrimary; };

        std::string FormatFloat(double v) {
            if (!std::isfinite(v)) v = 0.0;
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%.7g", v);
            std::string s = buf;
            std::replace(s.begin(), s.end(), ',', '.');
            return s + "f";
        }

        std::string FormatString(const std::string& text) {
            std::string r = "\"";
            for (const char ch : text) {
                switch (ch) {
                case '"':  r += "\\\""; break;
                case '\\': r += "\\\\"; break;
                case '\n': r += "\\n"; break;
                case '\r': r += "\\r"; break;
                case '\t': r += "\\t"; break;
                default:
                    if (static_cast<unsigned char>(ch) < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(ch))); r += b; }
                    else r += ch;
                }
            }
            return r + "\"";
        }

        // Is this text one operand (a name, call, member chain, literal, parenthesized or new ...)?
        bool Atomic(const std::string& text) {
            if (text.empty()) return true;
            const Cs::ExprP e = Cs::ParseExpression(text, 0, text.size());
            if (!e) return false;
            using K = Cs::Expr::Kind;
            switch (e->kind) {
            case K::Number: return text[0] != '-';
            case K::String: case K::Char: case K::Bool: case K::Null: case K::Name: case K::Member: case K::Call: case K::Index:
            case K::Paren: case K::New: case K::Postfix: return true;
            default: return false;
            }
        }

        int OpPrec(const std::string& op) {
            if (op == "?:") return 1;
            if (op == "||") return 3;
            if (op == "&&") return 4;
            if (op == "==" || op == "!=") return 7;
            if (op == "<" || op == ">" || op == "<=" || op == ">=") return 8;
            if (op == "+" || op == "-") return 10;
            return 11;   // * / %
        }

        std::string StrOf(const json& v) { return v.is_string() ? v.get<std::string>() : ""; }

        class Gen {
        public:
            Gen(const ScriptGraph& g, int hat, bool preserveRaw) : m_g(g), m_hat(hat), m_preserve(preserveRaw) {}

            GeneratedMethod out;

            void Body() {
                const GraphNode* h = m_g.Find(m_hat);
                if (!h || !h->desc) return;
                for (const int t : m_g.FlowTargets(m_hat, kNext)) Chain(t, 2);
                // the lines after the last statement (a comment at the end of the method)
                if (!h->trail.empty()) AddRaw(m_hat, 2, h->trail);
            }

            void SingleNode(int id) {
                const GraphNode* n = m_g.Find(id);
                if (!n) return;
                m_preserve = false;
                m_plain = true;
                Statement(*n, 0);
            }

        private:
            const ScriptGraph& m_g;
            int  m_hat;
            bool m_preserve;
            bool m_plain = false;   // NodeText: no comments, no hoisted lines
            std::set<int> m_visiting;
            std::map<int, std::string> m_hoisted;
            std::vector<std::pair<std::string, int>> m_pre;   // lines to put before the statement being built
            std::vector<std::pair<int, int>> m_marks;         // node, line

            static std::string Indent(int level) { return std::string(static_cast<size_t>(level) * 4, ' '); }

            void Diag(Diagnostic::Severity sev, int node, const std::string& msg) {
                for (const Diagnostic& d : out.diagnostics) if (d.node == node && d.message == msg) return;
                out.diagnostics.push_back({ sev, node, msg });
            }

            void Add(int node, int level, const std::string& text) {
                out.lines.push_back(Indent(level) + text);
                if (node) out.nodeLines[node].push_back(static_cast<int>(out.lines.size()) - 1);
            }

            void AddRaw(int node, int level, const std::string& text) {   // text may hold several lines, already dedented
                size_t at = 0;
                while (at <= text.size()) {
                    const size_t nl = text.find('\n', at);
                    std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    out.lines.push_back(line.empty() ? "" : Indent(level) + line);
                    if (node) out.nodeLines[node].push_back(static_cast<int>(out.lines.size()) - 1);
                    if (nl == std::string::npos) break;
                    at = nl + 1;
                }
            }

            // ---- values ----
            Ex Literal(const PinDesc& pin, const json& v) {
                if (IsExprValue(v)) { const std::string t = v["expr"].get<std::string>(); return { t, Atomic(t) ? kPrimary : 0 }; }
                if (pin.rawText && v.is_string()) { const std::string t = v.get<std::string>(); return { t, Atomic(t) ? kPrimary : 0 }; }
                if (v.is_boolean()) return { v.get<bool>() ? "true" : "false", kPrimary };
                if (v.is_string()) return { pin.choices.empty() ? FormatString(v.get<std::string>()) : v.get<std::string>(), kPrimary };
                if (v.is_number()) {
                    const bool asInt = pin.type == PinType::Int || (pin.type == PinType::Any && v.is_number_integer());
                    const double d = v.get<double>();
                    std::string t = asInt ? std::to_string(static_cast<long long>(std::llround(d))) : FormatFloat(d);
                    return { t, d < 0 ? 12 : kPrimary };
                }
                if (v.is_array() && v.size() == 2 && v[0].is_number() && v[1].is_number())
                    return { "new Vector2(" + FormatFloat(v[0].get<double>()) + ", " + FormatFloat(v[1].get<double>()) + ")", kPrimary };
                return { "default", kPrimary };
            }

            Ex Operand(Ex e, int minPrec) {
                if (e.prec < minPrec) return { "(" + e.text + ")", kPrimary };
                return e;
            }

            // the value of one input pin: a wired node or the typed-in value
            Ex Input(const GraphNode& n, const PinDesc& pin) {
                if (const GraphLink* l = m_g.LinkIntoInput(n.id, pin.name)) {
                    const GraphNode* src = m_g.Find(l->from);
                    if (src && src->desc) return FromNode(*src, l->fromPin, n.id);
                }
                return Literal(pin, m_g.GetValue(n, pin));
            }

            std::string ArgsOf(const GraphNode& n, bool skipTarget) {
                const NodeDesc& d = *n.desc;
                std::string args;
                bool skipped = false;
                for (const PinDesc& pin : d.inputs) {
                    if (skipTarget && pin.name == "target") continue;
                    const bool linked = m_g.LinkIntoInput(n.id, pin.name) != nullptr;
                    const json v = m_g.GetValue(n, pin);
                    if (!linked && pin.optional && v == pin.defaultValue && d.variadic.empty()) { skipped = true; continue; }
                    Ex e = Input(n, pin);
                    if (!args.empty()) args += ", ";
                    if (skipped) args += pin.name + ": ";
                    args += e.text;
                }
                return args;
            }

            Ex CallText(const GraphNode& n) {
                const NodeDesc& d = *n.desc;
                if (n.type == "Call.Do" || n.type == "Call.Value") {
                    const std::string target = StrOf(n.config.value("target", json("")));
                    bool known = false;
                    for (const FuncSig& f : m_g.Functions()) if (f.name == target) known = true;
                    if (!known) Diag(Diagnostic::Severity::Error, n.id, "The function '" + target + "' does not exist.");
                    return { target + "(" + ArgsOf(n, false) + ")", kPrimary };
                }
                if (d.hasTarget) {
                    const PinDesc& tp = d.inputs[0];
                    const bool linked = m_g.LinkIntoInput(n.id, tp.name) != nullptr;
                    const Ex t = Input(n, tp);
                    const bool self = !linked && (t.text.empty() || t.text == "ThisObject");
                    if (self && d.emit == "shortcut") return { d.call + "(" + ArgsOf(n, true) + ")", kPrimary };
                    const std::string target = t.text.empty() ? "ThisObject" : Operand(t, kPrimary).text;
                    return { target + "." + d.call + "(" + ArgsOf(n, true) + ")", kPrimary };
                }
                return { d.call + "(" + ArgsOf(n, false) + ")", kPrimary };
            }

            std::string Hoist(const GraphNode& n, const std::string& text) {
                std::string base = n.desc->title;
                for (char& c : base) if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
                if (!base.empty()) base[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(base[0])));
                const std::string local = base + std::to_string(n.id);
                m_hoisted[n.id] = local;
                m_pre.push_back({ "var " + local + " = " + text + ";", n.id });
                return local;
            }

            Ex FromNode(const GraphNode& n, const std::string& pin, int consumer) {
                const NodeDesc& d = *n.desc;
                if (d.IsHat()) {   // a parameter of the method
                    if (n.id != m_hat) Diag(Diagnostic::Severity::Error, consumer, "'" + pin + "' is a parameter of another method: it can only be used inside " + m_g.MethodName(n.id) + ".");
                    return { pin, kPrimary };
                }
                if (const auto it = m_hoisted.find(n.id); it != m_hoisted.end()) return { it->second, kPrimary };
                if (!m_visiting.insert(n.id).second) { Diag(Diagnostic::Severity::Error, n.id, "A value depends on itself."); return { "default", kPrimary }; }
                Ex e = ValueExpr(n);
                m_visiting.erase(n.id);
                if (!d.pure && m_g.ConsumerCount(n.id) > 1 && !m_noHoist) return { Hoist(n, e.text), kPrimary };
                return e;
            }

            bool m_noHoist = false;

            std::string Choice(const GraphNode& n, const char* pin) {
                const auto it = n.values.find(pin);
                if (it != n.values.end() && it->second.is_string()) return it->second.get<std::string>();
                for (const PinDesc& p : n.desc->inputs) if (p.name == pin && p.defaultValue.is_string()) return p.defaultValue.get<std::string>();
                return "";
            }

            std::string RawPin(const GraphNode& n, const char* pin) {
                const PinDesc* pd = nullptr;
                for (const PinDesc& p : n.desc->inputs) if (p.name == pin) pd = &p;
                if (!pd) return "";
                const json v = m_g.GetValue(n, *pd);
                return v.is_string() ? v.get<std::string>() : IsExprValue(v) ? v["expr"].get<std::string>() : "";
            }

            const PinDesc& PinOf(const GraphNode& n, const char* pin) {
                for (const PinDesc& p : n.desc->inputs) if (p.name == pin) return p;
                static PinDesc none;
                return none;
            }

            Ex ValueExpr(const GraphNode& n) {
                const std::string& t = n.type;
                if (t == "Var.Get") return { RawPin(n, "name"), kPrimary };
                if (t == "Expr.Raw") { const std::string c = RawPin(n, "code"); return { c, Atomic(c) ? kPrimary : 0 }; }
                if (t == "Op.Math" || t == "Op.Compare" || t == "Op.Logic") {
                    const std::string op = Choice(n, "op");
                    const int p = OpPrec(op);
                    const Ex a = Operand(Input(n, PinOf(n, "a")), p);
                    const Ex b = Operand(Input(n, PinOf(n, "b")), p + 1);
                    return { a.text + " " + op + " " + b.text, p };
                }
                if (t == "Op.Not") return { "!" + Operand(Input(n, PinOf(n, "a")), 12).text, 12 };
                if (t == "Op.Negate") return { "-" + Operand(Input(n, PinOf(n, "a")), 12).text, 12 };
                if (t == "Op.Select") {
                    const Ex c = Operand(Input(n, PinOf(n, "condition")), 2);
                    const Ex a = Operand(Input(n, PinOf(n, "a")), 2);
                    const Ex b = Operand(Input(n, PinOf(n, "b")), 1);
                    return { c.text + " ? " + a.text + " : " + b.text, 1 };
                }
                if (t == "Op.Cast") return { "(" + Choice(n, "type") + ")" + Operand(Input(n, PinOf(n, "value")), 12).text, 12 };
                if (t == "Vector2.Make") return { "new Vector2(" + Input(n, PinOf(n, "x")).text + ", " + Input(n, PinOf(n, "y")).text + ")", kPrimary };
                if (t == "Expr.Member") {
                    const Ex target = Operand(Input(n, PinOf(n, "target")), kPrimary);
                    return { target.text + "." + RawPin(n, "name"), kPrimary };
                }
                return CallText(n);
            }

            // ---- statements ----
            bool IsLeaf(const NodeDesc& d) const {
                for (const std::string& o : d.flowOuts) if (o != kNext) return false;
                return true;
            }

            // The statement text of a leaf node, without ";".
            std::string LeafText(const GraphNode& n, bool& semicolon) {
                semicolon = true;
                const std::string& t = n.type;
                if (t == "Var.Declare") {
                    const std::string type = RawPin(n, "type"), name = RawPin(n, "name");
                    const Ex v = Input(n, PinOf(n, "value"));
                    return v.text.empty() ? type + " " + name : type + " " + name + " = " + v.text;
                }
                if (t == "Var.Set") {
                    const std::string target = RawPin(n, "target"), op = Choice(n, "op");
                    if (op == "++" || op == "--") return target + op;
                    return target + " " + op + " " + Input(n, PinOf(n, "value")).text;
                }
                if (t == "Eval.Do") {
                    const Ex v = Input(n, PinOf(n, "value"));
                    if (v.text.empty()) { Diag(Diagnostic::Severity::Warning, n.id, "Evaluate has nothing plugged in."); semicolon = false; return "// (nothing to run)"; }
                    return v.text;
                }
                if (t == "Code.Statement") {
                    std::string c = RawPin(n, "code");
                    while (!c.empty() && std::isspace(static_cast<unsigned char>(c.back()))) c.pop_back();
                    if (c.empty()) { semicolon = false; return "// (empty code)"; }
                    const size_t ls = c.rfind('\n');
                    const std::string last = Cs::Trim(ls == std::string::npos ? c : c.substr(ls + 1));
                    if (c.back() == ';' || c.back() == '}' || last.rfind("//", 0) == 0 || c.back() == '/') semicolon = false;
                    return c;
                }
                if (t == "Flow.Break") return "break";
                if (t == "Flow.Continue") return "continue";
                if (t == "Flow.Return") return n.desc->inputs.empty() ? "return" : "return " + Input(n, n.desc->inputs[0]).text;
                if (t == "Flow.Throw") return "throw " + Input(n, PinOf(n, "exception")).text;
                return CallText(n).text;
            }

            void Chain(int first, int level) {
                int cur = first;
                while (cur) {
                    const GraphNode* n = m_g.Find(cur);
                    if (!n || !n->desc) break;
                    if (!m_emitted.insert(cur).second) { Diag(Diagnostic::Severity::Error, cur, "This node is reached twice (two flow links lead into it)."); break; }
                    Statement(*n, level);
                    const std::vector<int> next = m_g.FlowTargets(cur, kNext);
                    if (next.empty()) break;
                    for (size_t k = 1; k < next.size(); ++k) Chain(next[k], level);
                    cur = next[0];
                }
            }
            std::set<int> m_emitted;

            // The lines of the body behind one flow pin. `bare`: one simple statement without braces.
            void Body(const GraphNode& n, const std::string& pin, int level, bool allowBare) {
                const std::vector<int> targets = m_g.FlowTargets(n.id, pin);
                if (allowBare && n.bare && targets.size() == 1) {
                    const GraphNode* only = m_g.Find(targets[0]);
                    if (only && only->desc && IsLeaf(*only->desc) && m_g.FlowTargets(only->id, kNext).empty()) {
                        const bool inlineIt = n.config.value("inline", false) && only->lead.empty() && out.lines.size() > 0;
                        const size_t header = out.lines.size() - 1, child = out.lines.size();
                        Chain(targets[0], level + 1);
                        if (inlineIt && out.lines.size() == child + 1) {
                            out.lines[header] += " " + Cs::Trim(out.lines[child]);
                            out.lines.pop_back();
                            for (auto& [id, ls] : out.nodeLines)
                                for (int& ln : ls) if (ln == static_cast<int>(child)) ln = static_cast<int>(header);
                        }
                        return;
                    }
                }
                Add(0, level, "{");
                for (const int t : targets) Chain(t, level + 1);
                Add(0, level, "}");
            }

            void Statement(const GraphNode& n, int level) {
                auto outerPre = std::move(m_pre);   // hoisted lines of the statement that contains this one
                m_pre.clear();
                if (!m_plain && !n.lead.empty()) {
                    std::string lead = n.lead;
                    if (lead[0] == '\n') { out.lines.push_back(""); lead.erase(0, 1); }
                    if (!lead.empty()) AddRaw(0, level, lead);
                }

                // The statement is built in a scratch method: the lines it hoists must go in front of it.
                GeneratedMethod keep = std::move(out);
                out = GeneratedMethod{};
                emitStatementBody(n, level);
                GeneratedMethod made = std::move(out);
                out = std::move(keep);

                if (!m_plain) for (const auto& [text, node] : m_pre) Add(node, level, text);
                m_pre = std::move(outerPre);
                const int base = static_cast<int>(out.lines.size());
                for (const std::string& l : made.lines) out.lines.push_back(l);
                for (const auto& [id, ls] : made.nodeLines) for (const int ln : ls) out.nodeLines[id].push_back(base + ln);
                for (const Diagnostic& dg : made.diagnostics) Diag(dg.severity, dg.node, dg.message);
                if (made.lines.empty()) return;

                // the node's own text: raw preserved while nothing changed
                if (m_preserve && !n.raw.empty()) {
                    std::string text;
                    for (size_t i = 0; i < made.lines.size(); ++i) {
                        const std::string& l = made.lines[i];
                        text += (i ? "\n" : "") + (l.size() >= static_cast<size_t>(level) * 4 ? l.substr(static_cast<size_t>(level) * 4) : Cs::Trim(l));
                    }
                    if (HashText(text) == n.rawHash) {
                        std::set<int> inside;
                        for (const auto& [id, ls] : made.nodeLines) { (void)ls; inside.insert(id); }
                        for (const int id : inside) {
                            auto& v = out.nodeLines[id];
                            v.erase(std::remove_if(v.begin(), v.end(), [&](int ln) { return ln >= base; }), v.end());
                        }
                        out.lines.resize(static_cast<size_t>(base));
                        const int s = static_cast<int>(out.lines.size());
                        AddRaw(0, level, n.raw);
                        const int e = static_cast<int>(out.lines.size());
                        for (const int id : inside) for (int ln = s; ln < e; ++ln) out.nodeLines[id].push_back(ln);
                    }
                }
                if (!m_plain && !n.trail.empty()) {
                    // after the first line of a leaf, after the header of a block
                    const size_t at = static_cast<size_t>(base);
                    if (at < out.lines.size()) out.lines[at] += (n.trail.front() == ' ' || n.trail.front() == '\t') ? n.trail : " " + n.trail;
                }
            }

            void emitStatementBody(const GraphNode& n, int level) {
                const NodeDesc& d = *n.desc;
                const std::string& t = n.type;
                if (d.kind == NodeKind::Flow) {
                    m_noHoist = (t == "Flow.While" || t == "Flow.DoWhile");
                    if (t == "Flow.If") { EmitIf(n, level, false); m_noHoist = false; return; }
                    if (t == "Flow.For") {
                        const std::string c = RawPin(n, "counter");
                        const Ex from = Input(n, PinOf(n, "from")), to = Input(n, PinOf(n, "to"));
                        std::string step, cmp = "<";
                        const PinDesc& sp = PinOf(n, "step");
                        const bool linked = m_g.LinkIntoInput(n.id, "step") != nullptr;
                        const json sv = m_g.GetValue(n, sp);
                        if (linked) step = c + " += " + Input(n, sp).text;
                        else {
                            const long long s = sv.is_number() ? static_cast<long long>(std::llround(sv.get<double>())) : 1;
                            if (s == 1) step = c + "++";
                            else if (s == -1) { step = c + "--"; cmp = ">"; }
                            else if (s > 0) step = c + " += " + std::to_string(s);
                            else { step = c + " -= " + std::to_string(-s); cmp = ">"; }
                        }
                        Add(n.id, level, "for (int " + c + " = " + from.text + "; " + c + " " + cmp + " " + Operand(to, 9).text + "; " + step + ")");
                    }
                    else if (t == "Flow.ForRaw") Add(n.id, level, "for (" + RawPin(n, "header") + ")");
                    else if (t == "Flow.ForEach") Add(n.id, level, "foreach (" + RawPin(n, "type") + " " + RawPin(n, "name") + " in " + Input(n, PinOf(n, "collection")).text + ")");
                    else if (t == "Flow.While") Add(n.id, level, "while (" + Input(n, PinOf(n, "Condition")).text + ")");
                    else if (t == "Flow.DoWhile") {
                        Add(n.id, level, "do");
                        Body(n, "Body", level, false);
                        Add(n.id, level, "while (" + Input(n, PinOf(n, "Condition")).text + ");");
                        m_noHoist = false;
                        return;
                    }
                    else if (t == "Flow.Switch") {
                        Add(n.id, level, "switch (" + Input(n, PinOf(n, "value")).text + ")");
                        Add(0, level, "{");
                        const json& cases = n.config.contains("cases") ? n.config["cases"] : json::array();
                        int i = 0;
                        for (const json& c : cases) {
                            if (c.is_array())
                                for (const json& l : c) {
                                    const std::string label = StrOf(l);
                                    Add(n.id, level + 1, label == "default" ? "default:" : "case " + label + ":");
                                }
                            for (const int target : m_g.FlowTargets(n.id, "case" + std::to_string(i))) Chain(target, level + 2);
                            ++i;
                        }
                        Add(0, level, "}");
                        m_noHoist = false;
                        return;
                    }
                    Body(n, "Body", level, true);
                    m_noHoist = false;
                    return;
                }
                bool semi = true;
                const std::string text = LeafText(n, semi);
                size_t at = 0;
                std::string full = text + (semi ? ";" : "");
                while (at <= full.size()) {   // code with several lines
                    const size_t nl = full.find('\n', at);
                    Add(n.id, level, full.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
                    if (nl == std::string::npos) break;
                    at = nl + 1;
                }
                (void)d;
            }

            void EmitIf(const GraphNode& n, int level, bool elseIf) {
                Add(n.id, level, std::string(elseIf ? "else if (" : "if (") + Input(n, PinOf(n, "Condition")).text + ")");
                Body(n, "True", level, true);
                const std::vector<int> f = m_g.FlowTargets(n.id, "False");
                if (f.empty()) return;
                const GraphNode* only = f.size() == 1 ? m_g.Find(f[0]) : nullptr;
                if (only && only->type == "Flow.If" && m_g.FlowTargets(only->id, kNext).empty() && only->lead.empty() && only->trail.empty() &&
                    m_emitted.insert(only->id).second) {
                    EmitIf(*only, level, true);
                    return;
                }
                Add(0, level, "else");
                Body(n, "False", level, true);
            }
        };

        std::string TypeOfPin(const PinDesc& p) { return p.csType.empty() ? CsTypeOf(p.type) : p.csType; }

    } // namespace

    // ============================================================================================================
    //  Public
    // ============================================================================================================
    GeneratedMethod ScriptGraph::GenerateBody(int hat) const {
        Gen g(*this, hat, true);
        g.Body();
        return std::move(g.out);
    }

    std::string ScriptGraph::NodeText(int node) const {
        Gen g(*this, OwnerHat(node), false);
        g.SingleNode(node);
        std::string text;
        for (size_t i = 0; i < g.out.lines.size(); ++i) text += (i ? "\n" : "") + g.out.lines[i];
        return text;
    }

    std::string ScriptGraph::MethodName(int hat) const {
        const GraphNode* n = Find(hat);
        if (!n || !n->desc) return "";
        if (n->type == "Func.Define") return n->config.value("name", std::string("MyFunction"));
        return n->desc->emit;
    }

    std::string ScriptGraph::Signature(int hat) const {
        const GraphNode* n = Find(hat);
        if (!n || !n->desc) return "";
        std::string s = n->config.value("mods", std::string());
        if (!s.empty()) s += " ";
        s += n->type == "Func.Define" ? n->config.value("returns", std::string("void")) : std::string("void");
        s += " " + MethodName(hat) + "(";
        bool first = true;
        for (const PinDesc& p : n->desc->outputs) {
            if (!first) s += ", ";
            first = false;
            s += TypeOfPin(p) + " " + p.name;
            if (p.defaultValue.is_object() && IsExprValue(p.defaultValue) && !p.defaultValue["expr"].get<std::string>().empty() && p.optional)
                s += " = " + p.defaultValue["expr"].get<std::string>();
        }
        return s + ")";
    }

    std::string ScriptGraph::VariableDecl(const Variable& v, const std::string& indent) {
        std::string s;
        if (!v.doc.empty()) {
            size_t at = 0;
            while (at <= v.doc.size()) {
                const size_t nl = v.doc.find('\n', at);
                s += indent + v.doc.substr(at, nl == std::string::npos ? std::string::npos : nl - at) + "\n";
                if (nl == std::string::npos) break;
                at = nl + 1;
            }
        }
        s += indent + (v.mods.empty() ? "" : v.mods + " ") + v.type + " " + v.name;
        if (!v.init.empty()) s += " = " + v.init;
        return s + ";";
    }

    std::string ScriptGraph::GenerateMethod(int hat, const std::string& indent, GeneratedMethod* bodyOut) const {
        const GraphNode* n = Find(hat);
        if (!n || !n->desc) return "";
        GeneratedMethod body = GenerateBody(hat);
        const std::string unit = indent.find('\t') != std::string::npos ? "\t" : "    ";

        std::string text;
        const std::string doc = n->config.value("doc", std::string());
        auto emitLines = [&](const std::string& block) {
            size_t at = 0;
            while (at <= block.size()) {
                const size_t nl = block.find('\n', at);
                const std::string line = block.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                text += line.empty() ? "\n" : indent + line + "\n";
                if (nl == std::string::npos) break;
                at = nl + 1;
            }
            };
        if (!doc.empty()) emitLines(doc);
        const std::string attrs = n->config.value("attrs", std::string());
        if (!attrs.empty()) emitLines(attrs);

        // expression-bodied: one Return with a value
        if (n->config.value("exprBody", false) && body.lines.size() == 1 && Cs::Trim(body.lines[0]).find("//") == std::string::npos) {
            std::string e = Cs::Trim(body.lines[0]);
            if (e.rfind("return ", 0) == 0) e = e.substr(7);
            if (!e.empty() && e.back() == ';') e.pop_back();
            text += indent + Signature(hat) + " => " + e + ";";
            if (bodyOut) *bodyOut = std::move(body);
            return text;
        }

        text += indent + Signature(hat) + "\n" + indent + "{\n";
        const int firstBody = 0;
        for (const std::string& l : body.lines) {
            if (l.empty()) { text += "\n"; continue; }
            const std::string stripped = l.size() >= 8 ? l.substr(8) : Cs::Trim(l);
            text += indent + unit + stripped + "\n";
        }
        (void)firstBody;
        text += indent + "}";
        if (bodyOut) *bodyOut = std::move(body);
        return text;
    }

    // ============================================================================================================
    //  Checks
    // ============================================================================================================
    namespace {
        bool IsIdentifier(const std::string& s) {
            if (s.empty() || std::isdigit(static_cast<unsigned char>(s[0])) || Cs::IsKeyword(s)) return false;
            for (const char c : s) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80)) return false;
            return true;
        }

        bool AlwaysEnds(const ScriptGraph& g, int first, std::set<int>& seen) {
            int cur = first;
            while (cur) {
                const GraphNode* n = g.Find(cur);
                if (!n || !n->desc || !seen.insert(cur).second) return false;
                if (n->type == "Flow.Return" || n->type == "Flow.Throw") return true;
                if (n->type == "Flow.If") {
                    const auto t = g.FlowTargets(cur, "True"), f = g.FlowTargets(cur, "False");
                    if (!t.empty() && !f.empty() && AlwaysEnds(g, t[0], seen) && AlwaysEnds(g, f[0], seen)) return true;
                }
                if (n->type == "Flow.While" || n->type == "Flow.For") {}
                const auto next = g.FlowTargets(cur, kNext);
                if (next.empty()) return false;
                cur = next[0];
            }
            return false;
        }
    }

    std::vector<Diagnostic> ScriptGraph::Diagnose() const {
        std::vector<Diagnostic> out;
        std::map<std::string, int> names;
        std::map<std::string, int> events;
        for (const GraphNode& n : nodes) {
            if (!n.desc) continue;
            if (n.type == "Func.Define") {
                const std::string name = n.config.value("name", std::string());
                if (!IsIdentifier(name)) out.push_back({ Diagnostic::Severity::Error, n.id, "'" + name + "' is not a valid function name." });
                if (names[name]++ > 0) out.push_back({ Diagnostic::Severity::Error, n.id, "There are two functions called " + name + "." });
                const std::string returns = n.config.value("returns", std::string("void"));
                std::set<int> seen;
                const auto t = FlowTargets(n.id, kNext);
                // A routine (iterator) returns its values with "yield return", not "return": nothing to check.
                const bool iterator = returns.rfind("IEnumerator", 0) == 0 || returns.rfind("IEnumerable", 0) == 0;
                if (returns != "void" && !iterator && !n.config.value("exprBody", false) && (t.empty() || !AlwaysEnds(*this, t[0], seen)))
                    out.push_back({ Diagnostic::Severity::Error, n.id, name + " returns " + returns + ", but not every path ends in Return." });
                if (n.config.contains("params") && n.config["params"].is_array()) {
                    std::set<std::string> ps;
                    for (const json& p : n.config["params"]) {
                        const std::string pn = p.value("name", std::string());
                        if (!IsIdentifier(pn)) out.push_back({ Diagnostic::Severity::Error, n.id, "'" + pn + "' is not a valid input name." });
                        else if (!ps.insert(pn).second) out.push_back({ Diagnostic::Severity::Error, n.id, "Two inputs are called " + pn + "." });
                    }
                }
            }
            else if (n.desc->IsHat() && events[n.type]++ > 0)
                out.push_back({ Diagnostic::Severity::Error, n.id, "There are two " + n.desc->title + " events: C# allows one method of each name." });

            if (n.type == "Flow.Return") {
                const int hat = OwnerHat(n.id);
                const GraphNode* h = Find(hat);
                if (h) {
                    const bool voidFn = h->type != "Func.Define" || h->config.value("returns", std::string("void")) == "void";
                    const bool hasValue = !n.desc->inputs.empty();
                    if (voidFn && hasValue) out.push_back({ Diagnostic::Severity::Error, n.id, "This method returns nothing: remove the value from Return." });
                    if (!voidFn && !hasValue) out.push_back({ Diagnostic::Severity::Error, n.id, "This function must return a value: use Return with a value." });
                }
            }
            if (!n.desc->IsHat() && OwnerHat(n.id) == 0) {
                if (n.desc->kind == NodeKind::Value && ConsumerCount(n.id) == 0)
                    out.push_back({ Diagnostic::Severity::Warning, n.id, "This value is not plugged into anything." });
                else if (n.desc->kind != NodeKind::Value)
                    out.push_back({ Diagnostic::Severity::Warning, n.id, "Not connected to an event or function: it will not run." });
            }
        }
        for (const int hat : Hats()) {
            const GeneratedMethod m = GenerateBody(hat);
            for (const Diagnostic& d : m.diagnostics) out.push_back(d);
        }
        return out;
    }

} // namespace Sage
