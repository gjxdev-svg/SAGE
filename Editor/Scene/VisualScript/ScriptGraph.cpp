// Put this file in Editor/Scene/VisualScript/ScriptGraph.cpp  (replaces the old one)
#include "Scene/VisualScript/ScriptGraph.h"

#include "Scene/VisualScript/CSharpSyntax.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>

namespace Sage {

    using nlohmann::json;

    // ============================================================================================================
    //  Small helpers
    // ============================================================================================================
    const char* PinTypeName(PinType t) {
        switch (t) {
        case PinType::Flow:    return "Flow";
        case PinType::Bool:    return "Bool";
        case PinType::Float:   return "Float";
        case PinType::Int:     return "Int";
        case PinType::String:  return "String";
        case PinType::Vector2: return "Vector2";
        case PinType::Entity:  return "Entity";
        case PinType::Any:     return "Any";
        }
        return "?";
    }

    PinType PinTypeOfCs(const std::string& t) {
        if (t == "float" || t == "double" || t == "Single" || t == "decimal") return PinType::Float;
        if (t == "int" || t == "long" || t == "uint" || t == "short" || t == "byte" || t == "ulong" || t == "ushort" || t == "sbyte") return PinType::Int;
        if (t == "bool") return PinType::Bool;
        if (t == "string") return PinType::String;
        if (t == "Vector2" || t == "System.Numerics.Vector2") return PinType::Vector2;
        if (t == "Entity") return PinType::Entity;
        return PinType::Any;
    }

    std::string CsTypeOf(PinType t) {
        switch (t) {
        case PinType::Bool:    return "bool";
        case PinType::Float:   return "float";
        case PinType::Int:     return "int";
        case PinType::String:  return "string";
        case PinType::Vector2: return "Vector2";
        case PinType::Entity:  return "Entity";
        default:               return "var";
        }
    }

    bool IsExprValue(const json& v) { return v.is_object() && v.contains("expr") && v["expr"].is_string(); }
    json MakeExprValue(const std::string& text) { return json{ { "expr", text } }; }

    bool PinTypesCompatible(PinType from, PinType to) {
        if (from == PinType::Flow || to == PinType::Flow) return from == to;
        if (from == to || from == PinType::Any || to == PinType::Any) return true;
        return from == PinType::Int && to == PinType::Float;
    }

    bool PinAccepts(PinType from, const PinDesc& pin) {
        if (pin.acceptsAny && from != PinType::Flow) return true;
        return PinTypesCompatible(from, pin.type);
    }

    std::string PinHelpText(PinType type, bool isOutput) {
        if (type == PinType::Flow)
            return isOutput ? "Flow output. Plugs into the white arrow at the top of the node that should run next."
                            : "Flow input. Takes the white arrow of the node that runs before this one.";
        const std::string name = PinTypeName(type);
        if (type == PinType::Any) return isOutput ? "Any output. Plugs into any value input." : "Any input. Takes any value.";
        return isOutput ? name + " output. Plugs into a " + name + " input" + (type == PinType::Int ? " (or a Float one)." : ".")
                        : name + " input. Takes " + (type == PinType::Float ? "a Float or an Int value." : "a " + name + " value.");
    }

    std::string HashText(const std::string& text) {
        unsigned long long h = 1469598103934665603ULL;
        for (const char c : text) { h ^= static_cast<unsigned char>(c); h *= 1099511628211ULL; }
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%016llx", h);
        return buf;
    }

    std::string ClassNameFor(const std::string& name) {
        std::string s;
        for (const char ch : name) {
            const unsigned char c = static_cast<unsigned char>(ch);
            s += (std::isalnum(c) && c < 0x80) || c == '_' ? ch : '_';
        }
        if (s.empty()) return "NewScript";
        if (std::isdigit(static_cast<unsigned char>(s[0]))) s.insert(s.begin(), '_');
        static const std::set<std::string> reserved = { "Script", "Api", "Actions", "Entity", "Native", "BodyType", "Blueprint" };
        if (Cs::IsKeyword(s) || reserved.count(s)) s += "Script";
        return s;
    }

    json MakeFuncConfig(const std::string& name, const std::string& returns, const std::vector<FuncSig::Param>& params, const std::string& mods) {
        json c = json::object();
        c["name"] = name;
        c["returns"] = returns;
        c["mods"] = mods;
        json ps = json::array();
        for (const FuncSig::Param& p : params) {
            json o = json::object();
            o["name"] = p.name; o["type"] = p.type;
            if (!p.defaultValue.empty()) o["default"] = p.defaultValue;
            ps.push_back(std::move(o));
        }
        c["params"] = std::move(ps);
        return c;
    }

    json MakeSwitchConfig(const std::vector<std::vector<std::string>>& cases) {
        json c = json::object();
        json arr = json::array();
        for (const auto& labels : cases) arr.push_back(labels);
        c["cases"] = std::move(arr);
        return c;
    }

    // ============================================================================================================
    //  The node library
    // ============================================================================================================
    namespace {

        using DescP = std::shared_ptr<const NodeDesc>;

        PinDesc In(const char* name, PinType type, json def) {
            PinDesc p; p.name = name; p.type = type; p.defaultValue = std::move(def);
            return p;
        }
        PinDesc Raw(const char* name, const char* def, const char* suggest = "") {
            PinDesc p; p.name = name; p.type = PinType::String; p.defaultValue = def; p.rawText = true; p.suggest = suggest;
            return p;
        }
        PinDesc AnyIn(const char* name, json def) {
            PinDesc p = In(name, PinType::Any, std::move(def));
            p.acceptsAny = true;
            return p;
        }
        PinDesc Choice(const char* name, std::vector<std::string> choices) {
            PinDesc p; p.name = name; p.type = PinType::String; p.choices = std::move(choices); p.defaultValue = p.choices.front();
            return p;
        }
        PinDesc Out(PinType type, const char* name = "value") {
            PinDesc p; p.name = name; p.type = type;
            return p;
        }

        NodeDesc Hat(const char* type, const char* title, const char* subtitle, const char* method, const char* doc) {
            NodeDesc d;
            d.type = type; d.title = title; d.category = "Events"; d.kind = NodeKind::Event;
            d.subtitle = subtitle; d.doc = doc; d.flowOuts = { kNext }; d.flowOutLabels = { "" }; d.emit = method;
            return d;
        }

        NodeDesc Stmt(const char* type, const char* title, const char* category, const char* doc, std::vector<PinDesc> inputs) {
            NodeDesc d;
            d.type = type; d.title = title; d.category = category; d.kind = NodeKind::Action;
            d.doc = doc; d.flowIn = true; d.flowOuts = { kNext }; d.flowOutLabels = { "" };
            d.inputs = std::move(inputs);
            return d;
        }

        NodeDesc Block(const char* type, const char* title, const char* doc, std::vector<PinDesc> inputs,
            std::vector<std::string> bodies, std::vector<std::string> labels) {
            NodeDesc d = Stmt(type, title, "Control", doc, std::move(inputs));
            d.kind = NodeKind::Flow;
            d.flowOuts = std::move(bodies);
            d.flowOutLabels = std::move(labels);
            d.flowOuts.push_back(kNext);
            d.flowOutLabels.push_back("Next");
            return d;
        }

        NodeDesc Val(const char* type, const char* title, const char* category, const char* doc, std::vector<PinDesc> inputs, PinType result) {
            NodeDesc d;
            d.type = type; d.title = title; d.category = category; d.kind = NodeKind::Value;
            d.doc = doc; d.inputs = std::move(inputs); d.outputs = { Out(result) };
            return d;
        }

        std::vector<NodeDesc> BuildLanguage() {
            using T = PinType;
            std::vector<NodeDesc> v;

            // ---- events: methods the engine calls ----
            v.push_back(Hat("Event.Start", "Start", "Once, when the script starts", "Start", "Runs once, when the script is created."));
            v.push_back(Hat("Event.Update", "Update", "Every frame", "Update", "Runs every frame. Check \"pressed\" input here."));
            v.push_back(Hat("Event.FixedUpdate", "FixedUpdate", "60 times a second", "FixedUpdate", "Runs at a fixed 60 Hz, right after the physics step."));
            {
                NodeDesc d = Hat("Event.Hit", "Hit", "When it touches something", "Hit", "Runs when this object starts touching another one. Needs physics and a collider.");
                PinDesc other = Out(T::Entity, "other");
                other.csType = "Entity";
                d.outputs = { other };
                v.push_back(std::move(d));
            }
            v.push_back(Hat("Event.Draw", "Draw", "Screen pass", "Draw", "Runs in the screen pass: DrawText works only here."));
            v.push_back(Hat("Event.End", "End", "When it is removed", "End", "Runs when the script is removed."));

            // ---- functions you write ----
            {
                NodeDesc d = Hat("Func.Define", "Function", "Your own method", "", "A method of your own. Give it inputs (parameters) and an output (return type); call it from any event or function.");
                d.category = "Functions";
                v.push_back(std::move(d));
            }
            {
                NodeDesc d = Stmt("Call.Do", "Call", "Functions", "Runs one of your functions. Its inputs are the function's parameters.", {});
                v.push_back(std::move(d));
            }
            {
                NodeDesc d = Val("Call.Value", "Call", "Functions", "Calls one of your functions and gives what it returns.", {}, T::Any);
                d.pure = false;
                v.push_back(std::move(d));
            }

            // ---- control ----
            v.push_back(Block("Flow.If", "If", "Runs True when the condition is true, otherwise False. Next runs after either.",
                { In("Condition", T::Bool, false) }, { "True", "False" }, { "True", "False" }));
            {
                NodeDesc d = Block("Flow.For", "For", "Repeats Body for every whole number from `from` up to (not including) `to`. A negative step counts down. The counter is a variable with the name you give it.",
                    { Raw("counter", "i"), In("from", T::Int, 0), In("to", T::Int, 10), In("step", T::Int, 1) }, { "Body" }, { "Body" });
                v.push_back(std::move(d));
            }
            v.push_back(Block("Flow.ForRaw", "For (custom)", "A for loop written as C#: the three parts between the parentheses, for example  int i = 0; i < n; i += 2",
                { Raw("header", "int i = 0; i < 10; i++") }, { "Body" }, { "Body" }));
            v.push_back(Block("Flow.ForEach", "For Each", "Repeats Body for every item of a list, array or other collection. The item is a variable with the name you give it.",
                { Raw("type", "var"), Raw("name", "item"), AnyIn("collection", MakeExprValue("items")) }, { "Body" }, { "Body" }));
            v.push_back(Block("Flow.While", "While", "Repeats Body for as long as the condition is true. Make sure something in Body can make it false.",
                { In("Condition", T::Bool, false) }, { "Body" }, { "Body" }));
            v.push_back(Block("Flow.DoWhile", "Do While", "Runs Body once, then again for as long as the condition is true.",
                { In("Condition", T::Bool, false) }, { "Body" }, { "Body" }));
            {
                NodeDesc d = Block("Flow.Switch", "Switch", "Runs the case whose value matches. End every case with Break (or Return).",
                    { AnyIn("value", MakeExprValue("x")) }, {}, {});
                v.push_back(std::move(d));   // case pins come from the config
            }
            {
                NodeDesc d = Stmt("Flow.Break", "Break", "Control", "Leaves the loop or switch it is in.", {});
                d.flowOuts.clear(); d.flowOutLabels.clear();
                v.push_back(std::move(d));
            }
            {
                NodeDesc d = Stmt("Flow.Continue", "Continue", "Control", "Skips to the next round of the loop it is in.", {});
                d.flowOuts.clear(); d.flowOutLabels.clear();
                v.push_back(std::move(d));
            }
            {
                NodeDesc d = Stmt("Flow.Return", "Return", "Control", "Ends the function here. In a function that gives a value, plug the value in.", {});
                d.flowOuts.clear(); d.flowOutLabels.clear();
                v.push_back(std::move(d));   // the value pin comes from the config
            }
            {
                NodeDesc d = Stmt("Flow.Throw", "Throw", "Control", "Throws an exception: the script stops here for this frame and the Console shows the error with a stack trace.",
                    { AnyIn("exception", MakeExprValue("new Exception(\"Something went wrong\")")) });
                d.flowOuts.clear(); d.flowOutLabels.clear();
                v.push_back(std::move(d));
            }

            // ---- variables ----
            v.push_back(Stmt("Var.Declare", "Declare", "Variables", "Makes a variable that lives until the end of the block it is in. Type can be var, int, float, bool, string, Vector2, Entity ... Leave the value empty to start with the type's default.",
                { Raw("type", "var"), Raw("name", "value"), AnyIn("value", 0) }));
            {
                NodeDesc d = Stmt("Var.Set", "Set", "Variables", "Changes a variable: = sets it, += adds to it, ++ adds one ...",
                    { Raw("target", "value", "vars"), Choice("op", { "=", "+=", "-=", "*=", "/=", "%=", "++", "--" }), AnyIn("value", 0) });
                v.push_back(std::move(d));
            }
            v.push_back(Val("Var.Get", "Get", "Variables", "The value of a variable, a parameter or a field.", { Raw("name", "value", "vars") }, T::Any));
            v.push_back(Stmt("Eval.Do", "Evaluate", "Variables", "Runs a value just for what it does and throws the result away. Plug in a call that returns something.",
                { AnyIn("value", MakeExprValue("")) }));

            // ---- operators ----
            {
                NodeDesc d = Val("Op.Math", "Math", "Operators", "a + b, a - b, a * b, a / b or a % b (the rest after dividing).",
                    { AnyIn("a", 0), Choice("op", { "+", "-", "*", "/", "%" }), AnyIn("b", 0) }, T::Any);
                v.push_back(std::move(d));
            }
            v.push_back(Val("Op.Compare", "Compare", "Operators", "True when the comparison holds: == != < > <= >=",
                { AnyIn("a", 0), Choice("op", { "==", "!=", "<", ">", "<=", ">=" }), AnyIn("b", 0) }, T::Bool));
            v.push_back(Val("Op.Logic", "And / Or", "Operators", "&& is true when both are true, || when at least one is.",
                { In("a", T::Bool, false), Choice("op", { "&&", "||" }), In("b", T::Bool, false) }, T::Bool));
            v.push_back(Val("Op.Not", "Not", "Operators", "Turns true into false and false into true.", { In("a", T::Bool, false) }, T::Bool));
            v.push_back(Val("Op.Negate", "Negate", "Operators", "Changes the sign of a number.", { AnyIn("a", 0) }, T::Any));
            v.push_back(Val("Op.Select", "Choose", "Operators", "condition ? a : b - gives a when the condition is true, otherwise b.",
                { In("condition", T::Bool, false), AnyIn("a", 0), AnyIn("b", 0) }, T::Any));
            v.push_back(Val("Op.Cast", "Convert", "Operators", "Turns a value into another type, for example (int)3.7f gives 3.",
                { Choice("type", { "int", "float", "double", "long", "uint", "byte", "bool", "string" }), AnyIn("value", 0) }, T::Any));
            v.push_back(Val("Vector2.Make", "Vector2", "Operators", "A point or direction made of two numbers.",
                { In("x", T::Float, 0.0), In("y", T::Float, 0.0) }, T::Vector2));
            v.push_back(Val("Expr.Member", "Member", "Operators", "A part of a value: position.X, list.Count, player.Id ...",
                { AnyIn("target", MakeExprValue("")), Raw("name", "X") }, T::Any));

            // ---- code: anything the nodes cannot say ----
            v.push_back(Stmt("Code.Statement", "Code", "Code", "Your own C# statement. It is written to the script exactly as typed.",
                { Raw("code", "// your code") }));
            v.push_back(Val("Expr.Raw", "Expression", "Code", "Your own C# expression, for example  items.Count + 1  or  Actions.Jump.Pressed.",
                { Raw("code", "0") }, T::Any));
            v.back().pure = false;   // unknown: never duplicated
            return v;
        }

        struct Library {
            std::vector<DescP>          builtins;
            std::vector<DescP>          api;
            std::vector<const NodeDesc*> all;
            std::vector<std::string>    categories;
            std::map<std::string, DescP> byType;
            std::map<std::string, DescP> callTarget, callPlain;   // by C# name
        };

        Library& Lib() {
            static Library lib = [] {
                Library l;
                for (NodeDesc& d : BuildLanguage()) {
                    DescP p = std::make_shared<const NodeDesc>(std::move(d));
                    l.builtins.push_back(p);
                    l.byType[p->type] = p;
                }
                return l;
            }();
            return lib;
        }

        void Rebuild(Library& l) {
            l.all.clear();
            l.categories = { "Events", "Functions", "Control", "Variables", "Operators" };
            std::vector<std::string> engineCats;
            for (const DescP& p : l.builtins) l.all.push_back(p.get());
            for (const DescP& p : l.api) {
                l.all.push_back(p.get());
                if (std::find(engineCats.begin(), engineCats.end(), p->category) == engineCats.end()) engineCats.push_back(p->category);
            }
            std::sort(engineCats.begin(), engineCats.end());
            for (const std::string& c : engineCats) l.categories.push_back(c);
            l.categories.push_back("Code");
            l.byType.clear();
            l.callTarget.clear();
            l.callPlain.clear();
            for (const DescP& p : l.builtins) l.byType[p->type] = p;
            for (const DescP& p : l.api) {
                l.byType[p->type] = p;
                if (p->call.empty()) continue;
                if (p->hasTarget) { l.callTarget[p->call] = p; l.callPlain[p->call] = p; }
                else l.callPlain[p->call] = p;
            }
        }

        struct LibInit { LibInit() { Rebuild(Lib()); } } g_libInit;

    } // namespace

    const NodeDesc* FindNodeDesc(const std::string& type) {
        const auto& m = Lib().byType;
        const auto it = m.find(type);
        return it == m.end() ? nullptr : it->second.get();
    }

    const std::vector<const NodeDesc*>& AllNodeDescPtrs() { return Lib().all; }
    const std::vector<std::string>&     NodeCategories() { return Lib().categories; }

    void SetApiNodes(std::vector<NodeDesc> descs) {
        Library& l = Lib();
        l.api.clear();
        for (NodeDesc& d : descs) l.api.push_back(std::make_shared<const NodeDesc>(std::move(d)));
        Rebuild(l);
    }

    const NodeDesc* FindCallDesc(const std::string& name, bool withTarget) {
        const auto& m = withTarget ? Lib().callTarget : Lib().callPlain;
        const auto it = m.find(name);
        return it == m.end() ? nullptr : it->second.get();
    }

    namespace NodeMetrics {
        int Rows(const NodeDesc& d) {
            int rows = static_cast<int>(d.inputs.size());
            if (d.kind == NodeKind::Value) return std::max(1, rows);
            rows += static_cast<int>(d.outputs.size());   // hat parameters
            if (d.flowOuts.size() > 1) rows += static_cast<int>(d.flowOuts.size());   // one "then" has its pin on the bottom edge
            return std::max(d.IsHat() || d.flowOuts.size() > 1 || rows > 0 ? 0 : 1, rows);
        }
        float Height(const NodeDesc& d) { return kHeader + kRow * static_cast<float>(Rows(d)) + 6.0f; }
    }

    // ============================================================================================================
    //  Resolving a node's shape (type + config -> NodeDesc)
    // ============================================================================================================
    namespace {

        std::string Str(const json& o, const char* key, const std::string& def = "") {
            const auto it = o.find(key);
            return it != o.end() && it->is_string() ? it->get<std::string>() : def;
        }

        PinDesc ParamPin(const std::string& name, const std::string& csType, const std::string& def) {
            PinDesc p;
            p.name = name; p.csType = csType; p.type = PinTypeOfCs(csType);
            p.acceptsAny = p.type == PinType::Any;
            if (!def.empty()) p.defaultValue = MakeExprValue(def);
            else switch (p.type) {
                case PinType::Bool:   p.defaultValue = false; break;
                case PinType::Int:    p.defaultValue = 0; break;
                case PinType::Float:  p.defaultValue = 0.0; break;
                case PinType::String: p.defaultValue = ""; break;
                case PinType::Vector2: p.defaultValue = json::array({ 0.0, 0.0 }); break;
                default:              p.defaultValue = MakeExprValue(""); break;
            }
            p.optional = !def.empty();
            return p;
        }

    } // namespace

    std::shared_ptr<const NodeDesc> ScriptGraph::Resolve(const GraphNode& n) const {
        const auto it = Lib().byType.find(n.type);
        if (it == Lib().byType.end()) return nullptr;
        const DescP& base = it->second;

        auto custom = [&] { return std::make_shared<NodeDesc>(*base); };

        if (n.type == "Func.Define") {
            auto d = custom();
            const std::string name = Str(n.config, "name", "MyFunction");
            const std::string returns = Str(n.config, "returns", "void");
            d->title = name;
            d->subtitle = returns == "void" ? "Function" : "Function  ->  " + returns;
            d->outputs.clear();
            if (n.config.contains("params") && n.config["params"].is_array())
                for (const json& p : n.config["params"]) d->outputs.push_back(ParamPin(Str(p, "name"), Str(p, "type", "float"), Str(p, "default")));
            return d;
        }
        if (n.type == "Call.Do" || n.type == "Call.Value") {
            auto d = custom();
            const std::string target = Str(n.config, "target");
            const std::vector<FuncSig> funcs = Functions();
            const FuncSig* sig = nullptr;
            for (const FuncSig& f : funcs) if (f.name == target) { sig = &f; break; }
            d->title = target.empty() ? "Call" : target;
            d->subtitle = "Call";
            d->category = "Functions";
            d->inputs.clear();
            if (!sig) { d->doc = "This function does not exist (any more)."; return d; }
            for (const FuncSig::Param& p : sig->params) d->inputs.push_back(ParamPin(p.name, p.type, p.defaultValue));
            if (n.type == "Call.Value") d->outputs = { Out(PinTypeOfCs(sig->returns)) };
            return d;
        }
        if (n.type == "Flow.Switch") {
            auto d = custom();
            d->flowOuts.clear(); d->flowOutLabels.clear();
            if (n.config.contains("cases") && n.config["cases"].is_array()) {
                int i = 0;
                for (const json& c : n.config["cases"]) {
                    std::string label;
                    if (c.is_array())
                        for (const json& l : c) {
                            const std::string t = l.is_string() ? l.get<std::string>() : "";
                            label += (label.empty() ? "" : ", ") + (t == "default" ? std::string("default") : "case " + t);
                        }
                    d->flowOuts.push_back("case" + std::to_string(i++));
                    d->flowOutLabels.push_back(label);
                }
            }
            d->flowOuts.push_back(kNext);
            d->flowOutLabels.push_back("Next");
            return d;
        }
        if (n.type == "Flow.Return") {
            auto d = custom();
            const bool hasValue = n.config.contains("hasValue") && n.config["hasValue"].is_boolean() && n.config["hasValue"].get<bool>();
            if (hasValue) d->inputs = { AnyIn("value", 0) };
            return d;
        }
        if (!base->variadic.empty()) {
            auto d = custom();
            std::vector<PinDesc> pins;
            const int count = std::max(base->variadicMin, n.config.contains("count") && n.config["count"].is_number_integer() ? n.config["count"].get<int>() : base->variadicMin);
            for (const PinDesc& p : base->inputs) {
                if (p.name != base->variadic) { pins.push_back(p); continue; }
                for (int k = 0; k < count; ++k) {
                    PinDesc q = p;
                    q.name = p.name + std::to_string(k);
                    q.label = p.name;
                    if (k > 0) q.defaultValue = json("");
                    pins.push_back(std::move(q));
                }
            }
            d->inputs = std::move(pins);
            return d;
        }
        return base;   // shared with the library
    }

    void ScriptGraph::Refresh(int id) {
        if (GraphNode* n = Find(id)) n->desc = Resolve(*n);
    }

    void ScriptGraph::RefreshAll() {
        for (GraphNode& n : nodes) n.desc = Resolve(n);
        // links to pins that no longer exist (a parameter was removed, a case deleted)
        links.erase(std::remove_if(links.begin(), links.end(), [&](const GraphLink& l) {
            const GraphNode* a = Find(l.from);
            const GraphNode* b = Find(l.to);
            if (!a || !b || !a->desc || !b->desc) return !(a && b);
            const NodeDesc& da = *a->desc; const NodeDesc& db = *b->desc;
            const bool outOk = std::find(da.flowOuts.begin(), da.flowOuts.end(), l.fromPin) != da.flowOuts.end() ||
                std::any_of(da.outputs.begin(), da.outputs.end(), [&](const PinDesc& p) { return p.name == l.fromPin; });
            const bool inOk = (l.toPin == kFlowInPin && db.flowIn) ||
                std::any_of(db.inputs.begin(), db.inputs.end(), [&](const PinDesc& p) { return p.name == l.toPin; });
            return !(outOk && inOk);
            }), links.end());
    }

    // ============================================================================================================
    //  Editing
    // ============================================================================================================
    int ScriptGraph::AddNode(const std::string& type, float x, float y, const json& config) {
        if (!FindNodeDesc(type)) return 0;
        GraphNode n;
        n.id = m_nextId++;
        n.type = type;
        n.x = x; n.y = y;
        n.config = config.is_object() ? config : json::object();
        n.desc = Resolve(n);
        nodes.push_back(std::move(n));
        return nodes.back().id;
    }

    void ScriptGraph::RemoveNode(int id) {
        nodes.erase(std::remove_if(nodes.begin(), nodes.end(), [id](const GraphNode& n) { return n.id == id; }), nodes.end());
        links.erase(std::remove_if(links.begin(), links.end(), [id](const GraphLink& l) { return l.from == id || l.to == id; }), links.end());
    }

    GraphNode* ScriptGraph::Find(int id) {
        for (GraphNode& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }
    const GraphNode* ScriptGraph::Find(int id) const {
        for (const GraphNode& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }

    const GraphLink* ScriptGraph::LinkIntoInput(int node, const std::string& pin) const {
        for (const GraphLink& l : links) if (l.to == node && l.toPin == pin) return &l;
        return nullptr;
    }

    const GraphLink* ScriptGraph::LinkFromFlowOut(int node, const std::string& pin) const {
        for (const GraphLink& l : links) if (l.from == node && l.fromPin == pin && l.toPin == kFlowInPin) return &l;
        return nullptr;
    }

    std::vector<int> ScriptGraph::FlowTargets(int node, const std::string& pin) const {
        std::vector<int> ids;
        for (const GraphLink& l : links)
            if (l.from == node && l.fromPin == pin && l.toPin == kFlowInPin && Find(l.to)) ids.push_back(l.to);
        std::sort(ids.begin(), ids.end(), [this](int a, int b) {
            const GraphNode* na = Find(a);
            const GraphNode* nb = Find(b);
            if (na->y != nb->y) return na->y < nb->y;
            if (na->x != nb->x) return na->x < nb->x;
            return a < b;
            });
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        return ids;
    }

    bool ScriptGraph::HasLinkTouching(int node, const std::string& pin) const {
        for (const GraphLink& l : links)
            if ((l.from == node && l.fromPin == pin) || (l.to == node && l.toPin == pin)) return true;
        return false;
    }

    int ScriptGraph::ConsumerCount(int valueNode) const {
        int n = 0;
        for (const GraphLink& l : links) if (l.from == valueNode && l.toPin != kFlowInPin) ++n;
        return n;
    }

    bool ScriptGraph::ReachesByData(int fromNode, int target) const {
        std::set<int> seen;
        std::vector<int> stack = { fromNode };
        while (!stack.empty()) {
            const int cur = stack.back(); stack.pop_back();
            if (!seen.insert(cur).second) continue;
            for (const GraphLink& l : links) {
                if (l.to != cur || l.toPin == kFlowInPin) continue;
                if (l.from == target) return true;
                stack.push_back(l.from);
            }
        }
        return false;
    }

    bool ScriptGraph::ReachesByFlow(int fromNode, int target) const {
        std::set<int> seen;
        std::vector<int> stack = { fromNode };
        while (!stack.empty()) {
            const int cur = stack.back(); stack.pop_back();
            if (!seen.insert(cur).second) continue;
            if (cur == target) return true;
            for (const GraphLink& l : links) if (l.from == cur && l.toPin == kFlowInPin) stack.push_back(l.to);
        }
        return false;
    }

    bool ScriptGraph::CanConnect(int from, const std::string& fromPin, int to, const std::string& toPin, std::string* why) const {
        auto fail = [&](const std::string& message) { if (why) *why = message; return false; };
        if (from == to) return fail("A node cannot connect to itself.");
        const GraphNode* a = Find(from);
        const GraphNode* b = Find(to);
        if (!a || !b || !a->desc || !b->desc) return fail("That node does not exist.");
        const NodeDesc& da = *a->desc;
        const NodeDesc& db = *b->desc;

        bool outFlow = false;
        PinType outType = PinType::Flow;
        if (std::find(da.flowOuts.begin(), da.flowOuts.end(), fromPin) != da.flowOuts.end()) outFlow = true;
        else {
            const auto it = std::find_if(da.outputs.begin(), da.outputs.end(), [&](const PinDesc& p) { return p.name == fromPin; });
            if (it == da.outputs.end()) return fail("That is not an output pin.");
            outType = it->type;
        }

        bool inFlow = false;
        const PinDesc* inPin = nullptr;
        if (toPin == kFlowInPin && db.flowIn) inFlow = true;
        else {
            for (const PinDesc& p : db.inputs) if (p.name == toPin) inPin = &p;
            if (!inPin) return fail("That is not an input pin.");
            if (!inPin->choices.empty()) return fail("That input is a drop-down: pick its value instead.");
            if (inPin->rawText && inPin->type == PinType::String && !inPin->acceptsAny) return fail("That input is a name: type it instead.");
        }

        if (outFlow != inFlow) return fail("White flow pins connect to white flow pins, value pins to value pins.");
        if (!outFlow && !PinAccepts(outType, *inPin)) return fail(std::string(PinTypeName(outType)) + " cannot plug into a " + PinTypeName(inPin->type) + " pin.");
        if (outFlow) { if (ReachesByFlow(to, from)) return fail("That would make the flow loop back on itself. Use a While or For node for loops."); }
        else if (ReachesByData(from, to)) return fail("That would make a value depend on itself.");
        return true;
    }

    bool ScriptGraph::Connect(int from, const std::string& fromPin, int to, const std::string& toPin, std::string* why) {
        if (!CanConnect(from, fromPin, to, toPin, why)) return false;
        const NodeDesc& db = *Find(to)->desc;
        const bool dataIn = !(toPin == kFlowInPin && db.flowIn);
        if (dataIn)   // a value input has one source
            links.erase(std::remove_if(links.begin(), links.end(), [&](const GraphLink& l) { return l.to == to && l.toPin == toPin; }), links.end());
        GraphLink link{ from, fromPin, to, toPin };
        if (std::find(links.begin(), links.end(), link) == links.end()) links.push_back(std::move(link));
        return true;
    }

    void ScriptGraph::RemoveLink(const GraphLink& link) { links.erase(std::remove(links.begin(), links.end(), link), links.end()); }

    namespace {
        bool ValueMatches(PinType t, const json& v) {
            if (IsExprValue(v)) return true;
            switch (t) {
            case PinType::Bool:    return v.is_boolean();
            case PinType::Int:
            case PinType::Float:   return v.is_number();
            case PinType::String:  return v.is_string();
            case PinType::Vector2: return v.is_array() && v.size() == 2;
            case PinType::Any:     return !v.is_null();
            default:               return false;
            }
        }
        json TypeDefault(PinType t) {
            switch (t) {
            case PinType::Bool:    return false;
            case PinType::Int:     return 0;
            case PinType::String:  return "";
            case PinType::Vector2: return json::array({ 0.0, 0.0 });
            case PinType::Entity:  return MakeExprValue("");
            case PinType::Any:     return MakeExprValue("");
            default:               return 0.0;
            }
        }
    }

    json ScriptGraph::GetValue(const GraphNode& node, const PinDesc& pin) const {
        const auto it = node.values.find(pin.name);
        if (it != node.values.end() && ValueMatches(pin.type, it->second)) return it->second;
        if (!pin.defaultValue.is_null() && ValueMatches(pin.type, pin.defaultValue)) return pin.defaultValue;
        return TypeDefault(pin.type);
    }

    void ScriptGraph::SetValue(int node, const std::string& pin, json value) {
        if (GraphNode* n = Find(node)) n->values[pin] = std::move(value);
    }

    // ============================================================================================================
    //  Functions, names, hats
    // ============================================================================================================
    std::vector<FuncSig> ScriptGraph::Functions() const {
        std::vector<FuncSig> out;
        for (const GraphNode& n : nodes) {
            if (n.type != "Func.Define") continue;
            FuncSig f;
            f.name = Str(n.config, "name");
            f.returns = Str(n.config, "returns", "void");
            f.mods = Str(n.config, "mods");
            if (n.config.contains("params") && n.config["params"].is_array())
                for (const json& p : n.config["params"]) f.params.push_back({ Str(p, "name"), Str(p, "type", "float"), Str(p, "default") });
            if (!f.name.empty()) out.push_back(std::move(f));
        }
        for (const FuncSig& f : externalFuncs) out.push_back(f);
        return out;
    }

    std::vector<int> ScriptGraph::Hats() const {
        std::vector<int> ids;
        for (const GraphNode& n : nodes) if (n.desc && n.desc->IsHat()) ids.push_back(n.id);
        std::sort(ids.begin(), ids.end(), [this](int a, int b) {
            const GraphNode* na = Find(a); const GraphNode* nb = Find(b);
            if (na->y != nb->y) return na->y < nb->y;
            if (na->x != nb->x) return na->x < nb->x;
            return a < b;
            });
        return ids;
    }

    int ScriptGraph::OwnerHat(int node) const {
        std::set<int> seen;
        std::vector<int> stack = { node };
        while (!stack.empty()) {
            const int cur = stack.back(); stack.pop_back();
            if (!seen.insert(cur).second) continue;
            const GraphNode* n = Find(cur);
            if (!n || !n->desc) continue;
            if (n->desc->IsHat()) return cur;
            for (const GraphLink& l : links) {
                if (l.from == cur && l.toPin != kFlowInPin) stack.push_back(l.to);   // a value: who uses it
                if (l.to == cur && l.toPin == kFlowInPin) stack.push_back(l.from);   // a statement: who runs it
            }
        }
        return 0;
    }

    std::vector<std::string> ScriptGraph::VariablesInReach(int node) const {
        std::set<std::string> names;
        for (const Variable& v : variables) if (!v.name.empty()) names.insert(v.name);
        const int hat = OwnerHat(node);
        auto addFrom = [&](const GraphNode& n) {
            if (!n.desc) return;
            if (n.type == "Var.Declare" || n.type == "Flow.For" || n.type == "Flow.ForEach") {
                const char* pin = n.type == "Var.Declare" ? "name" : n.type == "Flow.For" ? "counter" : "name";
                const auto it = n.values.find(pin);
                std::string v = it != n.values.end() && it->second.is_string() ? it->second.get<std::string>() : "";
                if (v.empty()) for (const PinDesc& p : n.desc->inputs) if (p.name == pin && p.defaultValue.is_string()) v = p.defaultValue.get<std::string>();
                if (!v.empty()) names.insert(v);
            }
        };
        if (const GraphNode* h = Find(hat)) for (const PinDesc& p : h->desc->outputs) names.insert(p.name);
        for (const GraphNode& n : nodes) if (hat == 0 || OwnerHat(n.id) == hat) addFrom(n);
        return { names.begin(), names.end() };
    }

    // ============================================================================================================
    //  JSON
    // ============================================================================================================
    namespace {
        constexpr const char* kFormat = "sage.script-graph";
        double Num(const json& o, const char* key, double def) {
            const auto it = o.find(key);
            return it != o.end() && it->is_number() ? it->get<double>() : def;
        }
    }

    json ScriptGraph::ToJson() const {
        json doc = json::object();
        doc["format"] = kFormat;
        doc["version"] = 2;
        doc["name"] = name;

        json jn = json::array();
        for (const GraphNode& n : nodes) {
            json o = json::object();
            o["id"] = n.id; o["type"] = n.type; o["x"] = n.x; o["y"] = n.y;
            if (!n.config.empty()) o["config"] = n.config;
            if (!n.lead.empty())  o["lead"] = n.lead;
            if (!n.trail.empty()) o["trail"] = n.trail;
            if (!n.raw.empty())   { o["raw"] = n.raw; o["rawHash"] = n.rawHash; }
            if (n.bare)           o["bare"] = true;
            if (!n.values.empty()) {
                json vals = json::object();
                for (const auto& [k, v] : n.values) vals[k] = v;
                o["values"] = std::move(vals);
            }
            jn.push_back(std::move(o));
        }
        doc["nodes"] = std::move(jn);

        json jl = json::array();
        for (const GraphLink& l : links) jl.push_back(json{ { "from", l.from }, { "fromPin", l.fromPin }, { "to", l.to }, { "toPin", l.toPin } });
        doc["links"] = std::move(jl);

        json jv = json::array();
        for (const Variable& v : variables) {
            json o = json{ { "name", v.name }, { "type", v.type }, { "mods", v.mods } };
            if (!v.init.empty()) o["init"] = v.init;
            if (!v.doc.empty())  o["doc"] = v.doc;
            if (!v.raw.empty())  { o["raw"] = v.raw; o["rawHash"] = v.rawHash; }
            jv.push_back(std::move(o));
        }
        doc["variables"] = std::move(jv);

        json jf = json::array();
        for (const FuncSig& f : externalFuncs) {
            json ps = json::array();
            for (const FuncSig::Param& p : f.params) ps.push_back(json{ { "name", p.name }, { "type", p.type }, { "default", p.defaultValue } });
            jf.push_back(json{ { "name", f.name }, { "returns", f.returns }, { "mods", f.mods }, { "params", std::move(ps) } });
        }
        doc["external"] = std::move(jf);
        doc["known"] = json{ { "methods", knownMethods }, { "variables", knownVariables } };
        return doc;
    }

    bool ScriptGraph::FromJson(const json& doc, ScriptGraph& out, std::string* error, std::vector<std::string>* warnings) {
        auto warn = [&](const std::string& m) { if (warnings) warnings->push_back(m); };
        if (!doc.is_object() || Str(doc, "format") != kFormat) { if (error) *error = "not a SAGE script graph"; return false; }

        ScriptGraph g;
        g.name = Str(doc, "name", "NewScript");
        int maxId = 0;
        if (const auto it = doc.find("nodes"); it != doc.end() && it->is_array()) {
            for (const json& o : *it) {
                if (!o.is_object()) continue;
                GraphNode n;
                n.id = static_cast<int>(Num(o, "id", 0));
                n.type = Str(o, "type");
                n.x = static_cast<float>(Num(o, "x", 0)); n.y = static_cast<float>(Num(o, "y", 0));
                if (n.id <= 0 || n.type.empty() || g.Find(n.id)) { warn("Skipped a node with a missing or repeated id."); continue; }
                if (!FindNodeDesc(n.type)) { warn("Unknown node type '" + n.type + "' (the engine API may have changed): the node was dropped."); continue; }
                if (o.contains("config") && o["config"].is_object()) n.config = o["config"];
                n.lead = Str(o, "lead"); n.trail = Str(o, "trail"); n.raw = Str(o, "raw"); n.rawHash = Str(o, "rawHash");
                n.bare = o.contains("bare") && o["bare"].is_boolean() && o["bare"].get<bool>();
                if (const auto vt = o.find("values"); vt != o.end() && vt->is_object()) for (const auto& [k, v] : vt->items()) n.values[k] = v;
                maxId = std::max(maxId, n.id);
                g.nodes.push_back(std::move(n));
            }
        }
        g.m_nextId = maxId + 1;
        if (const auto it = doc.find("variables"); it != doc.end() && it->is_array())
            for (const json& o : *it) {
                Variable v;
                v.name = Str(o, "name"); v.type = Str(o, "type", "float"); v.mods = Str(o, "mods", "private"); v.init = Str(o, "init");
                v.doc = Str(o, "doc"); v.raw = Str(o, "raw"); v.rawHash = Str(o, "rawHash");
                if (!v.name.empty()) g.variables.push_back(std::move(v));
            }
        if (const auto it = doc.find("external"); it != doc.end() && it->is_array())
            for (const json& o : *it) {
                FuncSig f; f.name = Str(o, "name"); f.returns = Str(o, "returns", "void"); f.mods = Str(o, "mods"); f.inGraph = false;
                if (o.contains("params") && o["params"].is_array()) for (const json& p : o["params"]) f.params.push_back({ Str(p, "name"), Str(p, "type"), Str(p, "default") });
                if (!f.name.empty()) g.externalFuncs.push_back(std::move(f));
            }
        if (const auto it = doc.find("known"); it != doc.end() && it->is_object()) {
            if (it->contains("methods") && (*it)["methods"].is_array()) for (const json& m : (*it)["methods"]) if (m.is_string()) g.knownMethods.push_back(m.get<std::string>());
            if (it->contains("variables") && (*it)["variables"].is_array()) for (const json& m : (*it)["variables"]) if (m.is_string()) g.knownVariables.push_back(m.get<std::string>());
        }
        g.RefreshAll();
        if (const auto it = doc.find("links"); it != doc.end() && it->is_array())
            for (const json& o : *it) {
                const int from = static_cast<int>(Num(o, "from", 0)), to = static_cast<int>(Num(o, "to", 0));
                std::string why;
                if (!g.Find(from) || !g.Find(to)) { warn("Dropped a link to a node that does not exist."); continue; }
                if (!g.Connect(from, Str(o, "fromPin"), to, Str(o, "toPin"), &why)) warn("Dropped an invalid link: " + why);
            }
        out = std::move(g);
        return true;
    }

    // ============================================================================================================
    //  Layout: stacks go down, C-block bodies are indented, values hang to the left
    // ============================================================================================================
    float ScriptGraph::LayoutValues(int consumer, float consumerX, float y, std::set<int>& placed) {
        GraphNode* c = Find(consumer);
        if (!c || !c->desc) return y;
        float cursor = y;
        bool any = false;
        for (const PinDesc& pin : c->desc->inputs) {
            const GraphLink* l = LinkIntoInput(consumer, pin.name);
            if (!l) continue;
            GraphNode* p = Find(l->from);
            if (!p || !p->desc || p->desc->kind != NodeKind::Value || !placed.insert(p->id).second) continue;
            p->x = consumerX - NodeMetrics::kGapX - NodeMetrics::kWidth;
            p->y = cursor;
            const float below = LayoutValues(p->id, p->x, cursor, placed);
            cursor = std::max(cursor + NodeMetrics::Height(*p->desc), below) + 12.0f;
            any = true;
        }
        return any ? cursor - 12.0f : y;
    }

    int ScriptGraph::ValueLevels(int id, int depth) const {
        const GraphNode* c = Find(id);
        if (!c || !c->desc || depth > 24) return 0;
        int best = 0;
        for (const PinDesc& pin : c->desc->inputs)
            if (const GraphLink* l = LinkIntoInput(id, pin.name)) {
                const GraphNode* p = Find(l->from);
                if (p && p->desc && p->desc->kind == NodeKind::Value) best = std::max(best, 1 + ValueLevels(p->id, depth + 1));
            }
        return best;
    }

    // One method is a straight line from left to right. Values that a block uses hang below-left of it, bodies of
    // If / For / ... hang in a lane below it, and the line continues to the right of everything that hung from the block.
    void ScriptGraph::LayoutChain(int first, float x, float y, std::set<int>& placed, float& right, float& bottom) {
        const float step = NodeMetrics::kWidth + NodeMetrics::kGapX;
        int cur = first;
        float cx = x;
        while (cur) {
            GraphNode* n = Find(cur);
            if (!n || !n->desc || !placed.insert(cur).second) break;
            const int levels = ValueLevels(cur, 0);
            cx += static_cast<float>(levels) * step;
            n->x = cx; n->y = y;
            const float h = NodeMetrics::Height(*n->desc);
            const float valuesBottom = levels ? LayoutValues(cur, cx, y + h + 14.0f, placed) : y + h;
            const float rowBottom = std::max(y + h, valuesBottom);
            right = std::max(right, cx + NodeMetrics::kWidth);
            bottom = std::max(bottom, rowBottom);
            float lane = rowBottom + 26.0f;
            float bodyRight = cx + NodeMetrics::kWidth;
            for (const std::string& pin : n->desc->flowOuts) {
                if (pin == kNext) continue;
                for (const int t : FlowTargets(cur, pin)) {
                    float r = 0.0f, b = lane;
                    LayoutChain(t, cx + NodeMetrics::kWidth + NodeMetrics::kGapX * 0.75f, lane, placed, r, b);
                    lane = b + 26.0f;
                    bodyRight = std::max(bodyRight, r);
                    bottom = std::max(bottom, b);
                }
            }
            right = std::max(right, bodyRight);
            cx = bodyRight + NodeMetrics::kGapX;
            const std::vector<int> next = FlowTargets(cur, kNext);
            if (next.empty()) break;
            for (size_t k = 1; k < next.size(); ++k) {   // a second thing after this block: its own lane below
                float r = 0.0f, b = lane;
                LayoutChain(next[k], cx, lane, placed, r, b);
                lane = b + 26.0f;
                right = std::max(right, r);
                bottom = std::max(bottom, b);
            }
            cur = next[0];
        }
    }

    void ScriptGraph::AutoLayoutHats(const std::vector<int>& hats, float startY) {
        std::set<int> placed;
        float cursorY = startY;
        for (const int hat : hats) {
            const std::set<int> before = placed;
            float right = 0.0f, bottom = 0.0f;
            LayoutChain(hat, 0.0f, 0.0f, placed, right, bottom);
            float minX = 1e9f, minY = 1e9f, maxY = -1e9f;
            std::vector<GraphNode*> mine;
            for (const int id : placed) if (!before.count(id)) {
                GraphNode* n = Find(id);
                if (!n || !n->desc) continue;
                mine.push_back(n);
                minX = std::min(minX, n->x);
                minY = std::min(minY, n->y);
                maxY = std::max(maxY, n->y + NodeMetrics::Height(*n->desc));
            }
            if (mine.empty()) continue;
            const float dx = -minX, dy = cursorY - minY;
            for (GraphNode* n : mine) { n->x += dx; n->y += dy; }
            cursorY += (maxY - minY) + 130.0f;   // room for the frames' titles and borders
        }
    }

    void ScriptGraph::AutoLayout() {
        AutoLayoutHats(Hats(), 0.0f);
        // nodes that no hat reaches: a row below everything
        std::set<int> reached;
        for (const int hat : Hats()) {
            std::vector<int> stack = { hat };
            while (!stack.empty()) {
                const int c = stack.back(); stack.pop_back();
                if (!reached.insert(c).second) continue;
                for (const GraphLink& l : links) { if (l.to == c) stack.push_back(l.from); if (l.from == c && l.toPin == kFlowInPin) stack.push_back(l.to); }
            }
        }
        float maxY = 0.0f;
        for (const GraphNode& n : nodes) if (reached.count(n.id) && n.desc) maxY = std::max(maxY, n.y + NodeMetrics::Height(*n.desc));
        std::set<int> placed = reached;
        float ox = 0.0f;
        for (GraphNode& n : nodes) {
            if (placed.count(n.id) || !n.desc) continue;
            if (n.desc->kind == NodeKind::Value && ConsumerCount(n.id) > 0) continue;   // placed with its consumer
            float right = 0.0f, bottom = 0.0f;
            LayoutChain(n.id, ox, maxY + 160.0f, placed, right, bottom);
            ox = right + 100.0f;
        }
    }

    std::vector<int> ScriptGraph::CanonicalOrder(int hat) const {
        std::vector<int> order;
        std::set<int> seen;
        std::vector<int> chainStack;
        std::function<void(int)> values = [&](int id) {
            const GraphNode* n = Find(id);
            if (!n || !n->desc) return;
            for (const PinDesc& pin : n->desc->inputs)
                if (const GraphLink* l = LinkIntoInput(id, pin.name)) {
                    const GraphNode* p = Find(l->from);
                    if (p && p->desc && p->desc->kind == NodeKind::Value && seen.insert(p->id).second) { values(p->id); order.push_back(p->id); }
                }
        };
        std::function<void(int)> chain = [&](int first) {
            int cur = first;
            while (cur) {
                const GraphNode* n = Find(cur);
                if (!n || !n->desc || !seen.insert(cur).second) return;
                values(cur);
                order.push_back(cur);
                for (const std::string& pin : n->desc->flowOuts) {
                    if (pin == kNext) continue;
                    for (const int t : FlowTargets(cur, pin)) chain(t);
                }
                const std::vector<int> next = FlowTargets(cur, kNext);
                if (next.empty()) return;
                for (size_t k = 1; k < next.size(); ++k) chain(next[k]);
                cur = next[0];
            }
        };
        seen.insert(hat);
        order.push_back(hat);
        for (const int t : FlowTargets(hat, kNext)) chain(t);
        return order;
    }

    ScriptGraph ScriptGraph::MakeEmpty(const std::string& name) {
        ScriptGraph g;
        g.name = name;
        g.AddNode("Event.Update", 0.0f, 0.0f);
        return g;
    }

} // namespace Sage
