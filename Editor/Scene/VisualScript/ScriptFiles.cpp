// Put this file in Editor/Scene/VisualScript/ScriptFiles.cpp  (replaces the old one)
#include "Scene/VisualScript/ScriptFiles.h"

#include "Scene/VisualScript/CSharpSyntax.h"
#include "Scene/VisualScript/ScriptGraph.h"

#include <fstream>
#include <sstream>

namespace Sage {

    namespace fs = std::filesystem;

    namespace {
        std::string Utf8(const fs::path& p) { const std::u8string s = p.u8string(); return std::string(s.begin(), s.end()); }

        bool ReadAll(const fs::path& p, std::string& out) {
            std::ifstream in(p, std::ios::binary);
            if (!in) return false;
            std::stringstream ss; ss << in.rdbuf();
            out = ss.str();
            return true;
        }

        bool WriteAll(const fs::path& p, const std::string& text) {
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
            std::ofstream out(p, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            out << text;
            return static_cast<bool>(out);
        }

        std::string ReplaceWord(const std::string& text, const std::string& from, const std::string& to) {
            std::string out;
            size_t at = 0;
            while (true) {
                const size_t k = text.find(from, at);
                if (k == std::string::npos) { out += text.substr(at); break; }
                const bool leftOk = k == 0 || !(std::isalnum(static_cast<unsigned char>(text[k - 1])) || text[k - 1] == '_');
                const size_t e = k + from.size();
                const bool rightOk = e >= text.size() || !(std::isalnum(static_cast<unsigned char>(text[e])) || text[e] == '_');
                out += text.substr(at, k - at) + (leftOk && rightOk ? to : from);
                at = e;
            }
            return out;
        }
    }

    std::string ScriptFiles::NewScriptText(const std::string& name, int kind) {
        if (kind == 0)
            return "public sealed class " + name + " : Script\n{\n    void Start()\n    {\n    }\n\n    void Update()\n    {\n    }\n}\n";
        return "public sealed class " + name + " : Script\n{\n"
            "    public float speed = 5f;\n\n"
            "    void Start()\n    {\n        Print(\"" + name + " started\");\n    }\n\n"
            "    void Update()\n    {\n"
            "        if (Pressed(\"Space\"))\n        {\n            AddVelocity(0f, Boost(speed));\n        }\n    }\n\n"
            "    float Boost(float amount)\n    {\n        return amount * 2f;\n    }\n}\n";
    }

    fs::path ScriptFiles::CodePath(const fs::path& dir, const std::string& name) { return dir / (name + ".cs"); }
    fs::path ScriptFiles::LayoutPath(const fs::path& dir, const std::string& name) { return dir / "Layout" / (name + ".layout.json"); }

    std::string ScriptFiles::CheckNewName(const fs::path& dir, const std::string& name) {
        if (name.empty()) return "Type a name.";
        if (name != ClassNameFor(name)) return "Use letters, digits and _ only, not starting with a digit, and not a C# word or an engine name (Script, Api, Entity ...).";
        std::error_code ec;
        if (fs::exists(CodePath(dir, name), ec)) return "There is already a script called " + name + ".";
        return "";
    }

    ScriptFiles::Result ScriptFiles::Create(const fs::path& dir, const std::string& name, int kind) {
        Result r;
        r.error = CheckNewName(dir, name);
        if (!r.error.empty()) return r;
        if (!WriteAll(CodePath(dir, name), NewScriptText(name, kind))) { r.error = "Cannot write " + Utf8(CodePath(dir, name)); return r; }
        r.changed.push_back(name + ".cs");
        r.ok = true;
        return r;
    }

    ScriptFiles::Result ScriptFiles::Duplicate(const fs::path& dir, const std::string& from, const std::string& to) {
        Result r;
        r.error = CheckNewName(dir, to);
        if (!r.error.empty()) return r;
        std::string text;
        if (!ReadAll(CodePath(dir, from), text)) { r.error = "Cannot read " + from + ".cs"; return r; }
        text = ReplaceWord(text, from, to);
        if (!WriteAll(CodePath(dir, to), text)) { r.error = "Cannot write " + to + ".cs"; return r; }
        r.changed.push_back(to + ".cs");
        r.ok = true;
        return r;
    }

    ScriptFiles::Result ScriptFiles::Rename(const fs::path& dir, const std::string& from, const std::string& to) {
        Result r;
        r.error = CheckNewName(dir, to);
        if (!r.error.empty()) return r;
        std::string text;
        if (!ReadAll(CodePath(dir, from), text)) { r.error = "Cannot read " + from + ".cs"; return r; }
        text = ReplaceWord(text, from, to);
        if (!WriteAll(CodePath(dir, to), text)) { r.error = "Cannot write " + to + ".cs"; return r; }
        std::error_code ec;
        fs::remove(CodePath(dir, from), ec);
        fs::remove(LayoutPath(dir, from), ec);   // the nodes are arranged again
        r.changed = { from + ".cs", to + ".cs" };
        r.ok = true;
        return r;
    }

    ScriptFiles::Result ScriptFiles::Delete(const fs::path& dir, const std::string& name) {
        Result r;
        std::error_code ec;
        if (!fs::remove(CodePath(dir, name), ec) || ec) { r.error = "Cannot delete " + name + ".cs"; return r; }
        fs::remove(LayoutPath(dir, name), ec);
        r.changed.push_back(name + ".cs");
        r.ok = true;
        return r;
    }

} // namespace Sage
