// Put this file in Editor/Scene/VisualScript/ApiNodes.cpp
#include "Scene/VisualScript/ApiNodes.h"

#include "Scene/VisualScript/CSharpSyntax.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace Sage {

    using nlohmann::json;

    namespace {

        std::string Summary(const std::string& doc) {
            const size_t a = doc.find("<summary>"), b = doc.find("</summary>");
            std::string body;
            if (a != std::string::npos && b != std::string::npos && b > a) body = doc.substr(a + 9, b - a - 9);
            else return "";
            // strip /// and tags
            std::string out;
            std::stringstream ss(body);
            std::string line;
            while (std::getline(ss, line)) {
                const size_t s = line.find("///");
                if (s != std::string::npos) line = line.substr(s + 3);
                out += Cs::Trim(line) + " ";
            }
            std::string clean;
            bool tag = false;
            for (size_t i = 0; i < out.size(); ++i) {
                if (out[i] == '<') { tag = true; continue; }
                if (out[i] == '>') { tag = false; continue; }
                if (!tag) clean += out[i];
            }
            // collapse spaces
            std::string r;
            for (const char c : clean) { if (c == ' ' && !r.empty() && r.back() == ' ') continue; r += c; }
            return Cs::Trim(r);
        }

        std::string Category(const std::string& attrs) {
            const size_t k = attrs.find("Blueprint(");
            if (k == std::string::npos) return "";
            const size_t a = attrs.find('"', k);
            const size_t b = a == std::string::npos ? a : attrs.find('"', a + 1);
            return b == std::string::npos ? "" : attrs.substr(a + 1, b - a - 1);
        }

        json DefaultJson(const PinDesc& pin, const std::string& text) {
            if (text.empty()) {
                switch (pin.type) {
                case PinType::Bool: return false;
                case PinType::Int: return 0;
                case PinType::String: return "";
                case PinType::Float: return 0.0;
                case PinType::Vector2: return json::array({ 0.0, 0.0 });
                default: return MakeExprValue("");
                }
            }
            Cs::ExprP e = Cs::ParseExpression(text, 0, text.size());
            if (e) {
                bool neg = false;
                if (e->kind == Cs::Expr::Kind::Unary && e->op == "-" && e->kids.size() == 1) { neg = true; e = e->kids[0]; }
                if (e->kind == Cs::Expr::Kind::Number && (pin.type == PinType::Float || pin.type == PinType::Int || pin.type == PinType::Any)) {
                    std::string num = e->text;
                    const bool real = num.find_first_of(".eE") != std::string::npos || num.back() == 'f' || num.back() == 'F';
                    while (!num.empty() && (num.back() == 'f' || num.back() == 'F' || num.back() == 'd' || num.back() == 'D')) num.pop_back();
                    try {
                        const double d = std::stod(num) * (neg ? -1.0 : 1.0);
                        if (pin.type == PinType::Int || (!real && pin.type == PinType::Any)) return static_cast<long long>(d);
                        return d;
                    }
                    catch (...) {}
                }
                if (!neg && e->kind == Cs::Expr::Kind::Bool && pin.type == PinType::Bool) return e->boolValue;
                if (!neg && e->kind == Cs::Expr::Kind::String && pin.type == PinType::String && e->text.size() >= 2 && e->op.empty() && e->text[0] == '"'
                    && e->text.find('\\') == std::string::npos) return e->text.substr(1, e->text.size() - 2);
            }
            return MakeExprValue(text);
        }

        bool Impure(const std::string& name) {
            for (const char* p : { "Spawn", "Find", "Random", "Add", "Create", "Load" })
                if (name.rfind(p, 0) == 0) return true;
            return false;
        }

    } // namespace

    std::vector<NodeDesc> ApiNodes::Scan(const std::vector<std::string>& sources) {
        struct Found { Cs::Member m; bool entity; };
        std::vector<Found> found;
        for (const std::string& text : sources)
            for (const Cs::ClassInfo& c : Cs::ScanClasses(text)) {
                if (c.name != "Api" && c.name != "Entity") continue;
                for (const Cs::Member& m : c.members)
                    if (m.kind == Cs::Member::Kind::Method && m.attrs.find("Blueprint(") != std::string::npos && m.mods.find("public") != std::string::npos)
                        found.push_back({ m, c.name == "Entity" });
            }

        std::set<std::string> entityNames;
        for (const Found& f : found) if (f.entity) entityNames.insert(f.m.name);

        std::vector<NodeDesc> out;
        for (const Found& f : found) {
            const Cs::Member& m = f.m;
            if (!f.entity && entityNames.count(m.name)) continue;   // the Entity version covers it
            if (m.generic) continue;

            // every parameter must be readable; a trailing params array becomes the variadic input
            bool ok = true;
            for (size_t i = 0; i < m.params.size(); ++i) {
                const Cs::Param& p = m.params[i];
                if (p.type.empty() || p.name.empty()) ok = false;
                if (!p.mods.empty() && !(p.mods == "params" && i + 1 == m.params.size())) ok = false;
            }
            if (!ok) continue;

            NodeDesc d;
            d.type = (f.entity ? "Entity." : "Api.") + m.name;
            d.title = m.name;
            d.category = Category(m.attrs);
            d.doc = Summary(m.doc);
            d.call = m.name;
            d.engine = true;
            d.hasTarget = f.entity;
            if (f.entity) {
                d.emit = "shortcut";
                bool hasShortcut = false;
                for (const Found& g : found) if (!g.entity && g.m.name == m.name) hasShortcut = true;
                if (!hasShortcut) d.emit = "";
                PinDesc t;
                t.name = "target"; t.type = PinType::Entity; t.csType = "Entity"; t.optional = true; t.defaultValue = MakeExprValue("ThisObject");
                d.inputs.push_back(t);
                d.subtitle = "on an object";
            }
            for (const Cs::Param& p : m.params) {
                PinDesc pin;
                const bool variadic = p.mods == "params";
                pin.name = variadic ? "values" : p.name;
                pin.csType = p.type;
                pin.type = variadic ? PinType::Any : PinTypeOfCs(p.type);
                pin.acceptsAny = pin.type == PinType::Any;
                pin.optional = !p.defaultValue.empty();
                pin.defaultValue = variadic ? json(d.category == "Input" ? "Space" : "Hello") : DefaultJson(pin, p.defaultValue);
                if (variadic) { d.variadic = "values"; d.variadicMin = 0; }
                if (d.category == "Input" && pin.type == PinType::String && (p.name == "name" || p.name == "action" || variadic)) pin.suggest = "inputs";
                d.inputs.push_back(std::move(pin));
            }
            if (!d.variadic.empty() && m.params.size() == 1) d.variadicMin = 1;

            d.flowIn = true;
            d.flowOuts = { kNext };
            d.flowOutLabels = { "" };
            const bool fluent = f.entity && m.type == "Entity";
            if (m.type == "void" || fluent) d.kind = NodeKind::Action;
            else {
                d.kind = NodeKind::Value;
                d.flowIn = false; d.flowOuts.clear(); d.flowOutLabels.clear();
                PinDesc o; o.name = "value"; o.type = PinTypeOfCs(m.type); o.csType = m.type;
                d.outputs = { o };
                d.pure = !Impure(m.name);
            }
            out.push_back(std::move(d));
        }
        return out;
    }

    size_t ApiNodes::LoadFolder(const std::filesystem::path& folder) {
        std::vector<std::string> sources;
        std::error_code ec;
        std::vector<std::filesystem::path> files;
        for (std::filesystem::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_directory(ec)) { const std::string n = it->path().filename().string(); if (n == "bin" || n == "obj") it.disable_recursion_pending(); }
            else if (it->is_regular_file(ec) && it->path().extension() == ".cs") files.push_back(it->path());
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            std::ifstream in(f, std::ios::binary);
            std::stringstream ss; ss << in.rdbuf();
            sources.push_back(ss.str());
        }
        std::vector<NodeDesc> descs = Scan(sources);
        const size_t n = descs.size();
        SetApiNodes(std::move(descs));
        return n;
    }

} // namespace Sage
