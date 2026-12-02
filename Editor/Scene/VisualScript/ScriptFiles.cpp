// Put this file in Editor/Scene/VisualScript/ScriptFiles.cpp
#include "Scene/VisualScript/ScriptFiles.h"
#include "Scene/VisualScript/ScriptGraph.h"
#include "Scene/VisualScript/ScriptSource.h"

#include <cctype>
#include <fstream>
#include <map>
#include <sstream>

namespace Sage {

    namespace fs = std::filesystem;

    namespace {

        std::string Read(const fs::path& p) {
            std::ifstream in(p, std::ios::binary);
            std::stringstream ss;
            ss << in.rdbuf();
            return ss.str();
        }

        bool Write(const fs::path& p, const std::string& text) {
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
            std::ofstream out(p, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            out << text;
            return static_cast<bool>(out);
        }

        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

    } // namespace

    const char* ScriptFiles::DefaultScriptTemplate() {
        return
            "using Sage;\n"
            "using static Sage.Api;\n"
            "using System.Numerics;\n"
            "\n"
            "public sealed partial class $SCRIPTNAME$ : Script\n"
            "{\n"
            "    // Start is called once, before the first frame update\n"
            "    void Start()\n"
            "    {\n"
            "\n"
            "    }\n"
            "\n"
            "    // Update is called once per frame\n"
            "    void Update()\n"
            "    {\n"
            "\n"
            "    }\n"
            "}\n";
    }

    std::string ScriptFiles::ApplyTemplate(const std::string& templateText, const std::string& className) {
        const std::string token = "$SCRIPTNAME$";
        std::string s = templateText.empty() ? DefaultScriptTemplate() : templateText;
        for (size_t at = s.find(token); at != std::string::npos; at = s.find(token, at + className.size()))
            s.replace(at, token.size(), className);
        return s;
    }

    fs::path ScriptFiles::HandPath(const fs::path& dir, const std::string& name) { return dir / (name + ".cs"); }
    fs::path ScriptFiles::BlueprintPath(const fs::path& dir, const std::string& name) { return dir / "Blueprints" / (name + ".blueprint"); }
    fs::path ScriptFiles::GeneratedPath(const fs::path& dir, const std::string& name) { return dir / "Blueprints" / (name + ".g.cs"); }

    std::string ScriptFiles::CheckNewName(const fs::path& dir, const std::string& name) {
        if (name.empty() || ScriptGraph::ClassNameFor(name) != name)
            return "Use letters, digits and _ only (not starting with a digit, not a C# keyword).";
        std::error_code ec;
        if (fs::exists(HandPath(dir, name), ec) || fs::exists(BlueprintPath(dir, name), ec) || fs::exists(GeneratedPath(dir, name), ec))
            return "A script with that name already exists.";
        // the same name in another case would be a different file on Linux and the same one on Windows / macOS
        const std::string lower = Lower(name);
        for (const fs::path& folder : { dir, dir / "Blueprints" }) {
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                std::string stem = it->path().filename().string();
                for (const char* ext : { ".g.cs", ".blueprint", ".cs" })
                    if (stem.size() > std::char_traits<char>::length(ext) && stem.compare(stem.size() - std::char_traits<char>::length(ext), std::string::npos, ext) == 0) {
                        stem.resize(stem.size() - std::char_traits<char>::length(ext));
                        break;
                    }
                if (Lower(stem) == lower) return "A script with that name already exists (" + it->path().filename().string() + ").";
            }
            ec.clear();
        }
        return "";
    }

    fs::path ScriptFiles::LayoutPath(const fs::path& dir, const std::string& name) { return dir / "Layout" / (name + ".layout.json"); }

    ScriptFiles::Result ScriptFiles::Create(const fs::path& dir, const std::string& name, bool example, const std::string& templateText) {
        Result r;
        r.error = CheckNewName(dir, name);
        if (!r.error.empty()) return r;

        std::string text = ApplyTemplate(templateText, name), layout;
        if (example) {
            const ScriptSource::WriteResult w = ScriptSource::Write(text, ScriptGraph::MakeJumpExample(name));
            if (w.ok) { text = w.text; layout = w.layout; }
        }
        const fs::path path = HandPath(dir, name);
        if (!Write(path, text)) { r.error = "Could not write " + path.string(); return r; }
        if (!layout.empty()) Write(LayoutPath(dir, name), layout);
        r.created.push_back(path.filename().string());
        r.ok = true;
        return r;
    }

    ScriptFiles::Result ScriptFiles::MigrateLegacy(const fs::path& dir, const std::string& name) {
        Result r;
        std::error_code ec;
        const fs::path bp = BlueprintPath(dir, name), gen = GeneratedPath(dir, name), hand = HandPath(dir, name);
        if (!fs::exists(bp, ec)) return r;   // nothing to migrate

        const nlohmann::json doc = nlohmann::json::parse(Read(bp), nullptr, false);
        ScriptGraph g;
        std::string error;
        if (doc.is_discarded() || !ScriptGraph::FromJson(doc, g, &error)) { r.error = "Blueprint " + name + " could not be read: " + error; return r; }
        g.name = name;

        EnsureCodeHalf(dir, name);
        std::string text = Read(hand);
        if (text.empty()) { r.error = "Could not read " + hand.string(); return r; }

        // the blueprint's code goes first in every event, like when the two halves ran one after the other
        const GeneratedCode code = g.GenerateCSharp();
        std::map<std::string, std::vector<std::string>> lines;
        for (const auto& [method, body] : code.bodies) lines[method] = body.lines;
        text = ScriptSource::PrependToMethods(text, name, lines);

        if (text.find("using static Sage.Api;") == std::string::npos) text = "using static Sage.Api;\n" + text;

        // read it back as a graph and write that, so the layout file is there
        const ScriptSource::ReadResult read = ScriptSource::Read(text, name);
        const ScriptSource::WriteResult w = ScriptSource::Write(text, read.graph);
        if (w.ok) text = w.text;
        if (!Write(hand, text)) { r.error = "Could not write " + hand.string(); return r; }
        if (w.ok) Write(LayoutPath(dir, name), w.layout);

        fs::rename(bp, fs::path(bp.string() + ".migrated"), ec);
        if (fs::exists(gen, ec)) fs::rename(gen, fs::path(gen.string() + ".migrated"), ec);   // two classes with the same methods would not compile
        r.created.push_back(hand.filename().string());
        r.ok = true;
        return r;
    }

    bool ScriptFiles::EnsureCodeHalf(const fs::path& dir, const std::string& name, const std::string& templateText) {
        const fs::path hand = HandPath(dir, name);
        std::error_code ec;
        if (fs::exists(hand, ec)) return false;
        return Write(hand, ApplyTemplate(templateText, name));
    }

} // namespace Sage