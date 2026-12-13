#pragma once

// Put this file in Editor/UI/ScriptingPanel.h  (replaces ScriptingPanel.h and VisualScriptPanel.h/.cpp)
//
// The "Scripting" panel: ONE place for the game's C# scripts (Scripts/GameScripts/**/*.cs).
//   * the file list on the left: New script, Rename, Duplicate, Delete (right-click a script), engine API files (read only)
//   * every script is ONE .cs file. Per tab you pick how to look at it:  Code | Split | Nodes
//       Code   a C# editor: colored, hover a name for help, Ctrl+click (Cmd+click on a Mac) goes to its definition
//       Nodes  the same code as blocks (see UI/ScriptGraphView.h): functions with inputs and outputs, variables, If / For /
//              Switch, every engine function as a node. Edit either side: the other follows.
//       Split  both, one above the other
//   * "Runs on" says which objects run the script (a script that is on no object does nothing)
// Code edits are saved with Ctrl+S; node edits are saved by themselves a moment after the last change (it is the same file).
// "Build scripts" compiles them and the running game hot reloads the new DLL.
// Needs UI/CodeEditor, UI/CodeIndex, UI/ScriptGraphView and Scene/VisualScript/*.

#include "Core/Log.h"
#include "UI/CodeEditor.h"
#include "UI/CodeIndex.h"
#include "Scene/VisualScript/CodeFormat.h"
#include "Scene/VisualScript/ApiNodes.h"
#include "Scene/VisualScript/ScriptFiles.h"
#include "Scene/VisualScript/ScriptSource.h"
#include "UI/ScriptGraphView.h"

#include "imgui.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

    class ScriptingPanel {
    public:
        std::function<void()> onBuild;          // the Build button
        std::function<bool()> isBuilding;       // disables the button while true
        std::function<void(const std::filesystem::path& file)> onSelectFile;   // a file was clicked in the list (the Inspector shows it)

        // The script classes the game has: one per .cs file (file name without the extension).
        std::vector<std::string> ScriptNames() const {
            std::vector<std::string> names;
            for (const auto& f : m_files) names.push_back(Utf8(f.stem()));
            return names;
        }
        std::function<void(const std::string& action)> onOpenInput;   // Ctrl+click on an input action: show where it is set up

        // Which objects run a script class, and changing that.
        struct RunTarget { std::string name; bool spawned = false; };   // spawned: the game creates it while playing
        struct Result { bool ok = true; std::string message; };
        std::function<std::vector<RunTarget>(const std::string& className)>     runsOn;
        std::function<Result(const std::string& className)>                     onAddToGame;
        std::function<Result(const std::string& className)>                     onAttach;        // to the selected object
        std::function<Result(const std::string& className, const RunTarget&)>   onDetach;
        std::function<std::string()>                                            selectionName;   // "" = nothing selected
        std::function<bool()>                                                   isPlaying;

        // Saves every edited file (before a build). A file that also changed on disk is left for the user to sort out.
        void SaveAll() {
            for (auto& d : m_docs) {
                if (!d->dirty || d->readOnly) continue;
                std::error_code ec;
                const auto t = std::filesystem::last_write_time(d->path, ec);
                if (!ec && t != d->mtime) {
                    SAGE_LOG_WARN("%s was not saved: it changed on disk while you were editing it (Script Editor: Save or Revert)",
                        d->name.c_str());
                    continue;
                }
                if (!Save(*d)) SAGE_LOG_ERROR("Could not save %s", d->name.c_str());
            }
            for (auto& d : m_docs) if (d->layoutDirty) SaveLayout(*d);
        }

        explicit ScriptingPanel(std::filesystem::path scriptsDir, std::filesystem::path apiDir)
            : m_dir(std::move(scriptsDir)), m_apiDir(std::move(apiDir)) {
            if (ImGui::GetCurrentContext()) {   // a monospace font for the code (built into Dear ImGui)
                ImFontAtlas* fonts = ImGui::GetIO().Fonts;
                if (fonts->Fonts.empty()) fonts->AddFontDefault();   // keep the rest of the editor on the normal font
                m_font = fonts->AddFontDefaultVector();
            }
            LoadSuggestions();
            Refresh();
            ReloadApi();
        }

        // Opens a file in a tab (or selects its tab).
        void Open(const std::filesystem::path& file) { OpenAt(file, 0); }
        void Open(const std::filesystem::path& file, int line) { OpenAt(file, line); }   // the Console jumps to an error

        // The file changed on disk (for example the Visual Scripting panel regenerated it).
        void Reload(const std::filesystem::path& file) {
            for (auto& d : m_docs) {
                std::error_code ec;
                if (std::filesystem::equivalent(d->path, file, ec) && !d->dirty) Load(*d);
            }
            Refresh();
        }

        void Draw() {
            PollExternalChanges();

            const float u = ImGui::GetFrameHeight();
            if (m_showFiles) {
                DrawFileList(u * 11.0f);
                ImGui::SameLine();
            }
            ImGui::BeginGroup();

            if (ImGui::Button(m_showFiles ? "Hide files" : "Files")) m_showFiles = !m_showFiles;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Shows or hides the list of scripts and engine API files.");
            ImGui::SameLine();

            const bool building = isBuilding && isBuilding();
            const bool canBuild = onBuild && !building;
            if (!canBuild) ImGui::BeginDisabled();
            if (ImGui::Button(building ? "Building..." : "Build scripts") && canBuild) onBuild();
            if (!canBuild) ImGui::EndDisabled();
            ImGui::SameLine();
            const std::string hint = std::string("Hover a name for help. ") + ClickName() + " goes to its code. Ctrl+S saves.";
            ImGui::TextDisabled("%s", m_status.empty() ? hint.c_str() : m_status.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", m_status.empty() ? hint.c_str() : m_status.c_str());

            if (m_docs.empty()) {
                ImGui::Spacing();
                ImGui::TextDisabled("Click a file on the left to open it.");
            }
            else if (ImGui::BeginTabBar("##scriptdocs", ImGuiTabBarFlags_FittingPolicyScroll)) {
                int closeIndex = -1;
                for (size_t i = 0; i < m_docs.size(); ++i) {
                    Doc& d = *m_docs[i];
                    ImGuiTabItemFlags flags = d.dirty ? ImGuiTabItemFlags_UnsavedDocument : ImGuiTabItemFlags_None;
                    if (d.focus) { flags |= ImGuiTabItemFlags_SetSelected; d.focus = false; }
                    bool keepOpen = true;
                    if (ImGui::BeginTabItem((d.name + "###" + Utf8(d.path)).c_str(), &keepOpen, flags)) {
                        DrawDoc(d);
                        ImGui::EndTabItem();
                    }
                    if (!keepOpen) {
                        if (d.dirty) m_status = d.name + " has unsaved changes: save it (Ctrl+S) or Revert first";
                        else closeIndex = static_cast<int>(i);
                    }
                }
                ImGui::EndTabBar();
                if (closeIndex >= 0) m_docs.erase(m_docs.begin() + closeIndex);
            }
            ImGui::EndGroup();

            if (!m_goTo.empty()) {   // opened after the tabs are drawn: opening changes the list of tabs
                const std::filesystem::path file = m_goTo;
                m_goTo.clear();
                OpenAt(file, m_goToLine);
            }
        }

    private:
        struct Doc {
            std::filesystem::path path;
            std::string           name;
            std::string           text;
            bool                  dirty = false;
            bool                  crlf = false;
            bool                  bom = false;
            bool                  focus = false;
            bool                  readOnly = false;    // engine API files
            bool                  markArrived = false;
            int                   markLine = 0;        // the line Ctrl+click went to
            int                   version = 0;         // raised on every change of the text
            int                   revision = 0;        // raised when the text is replaced from disk (or formatted)
            std::string           beforeFormat;        // the text as it was before the last Format, for "Undo format" (empty = none)
            CodeEditor            editor;
            std::filesystem::file_time_type mtime{};

            // scripts (a class that derives from Script): the same file as nodes
            bool                  isScript = false;
            std::string           className;
            ScriptGraph           graph;
            bool                  graphReady = false;
            int                   graphVersion = -1;       // the text version the graph shows
            std::string           graphText;               // the text the graph was read from / written to
            std::vector<Diagnostic> diags;
            std::unordered_map<int, std::vector<int>> nodeLines;
            ScriptGraphView       gview;
            int                   view = 1;                // 0 Code, 1 Split, 2 Nodes
            float                 split = 0.62f;
            double                lastTextEdit = 0.0;      // typing in the code editor (the graph waits for a pause)
            bool                  graphDriven = false;     // the last change of the text came from the nodes
            bool                  layoutDirty = false;
            double                autosaveAt = 0.0;
            int                   jumpedNode = 0;
            std::vector<RunTarget> runs;
            double                runsAt = -10.0;
        };

        // What the mouse is on, remembered so it is only looked up when it changes.
        struct Hover {
            const Doc* doc = nullptr;
            int                     offset = -1, version = -1, index = -1;
            size_t                  begin = 0, end = 0;
            std::vector<CodeSymbol> symbols;
        };

        static std::string Utf8(const std::filesystem::path& p) {
            const std::u8string s = p.u8string();
            return std::string(s.begin(), s.end());
        }

        // Input actions come from controls.input, which only the engine reads and writes.
        static bool IsInputSymbol(const CodeSymbol& s) { return s.file.extension() == ".input"; }

        static const char* ClickName() {
            return ImGui::GetIO().ConfigMacOSXBehaviors ? "Cmd+click" : "Ctrl+click";
        }

        static bool ReadText(const std::filesystem::path& file, std::string& out) {
            std::ifstream in(file, std::ios::binary);
            if (!in) return false;
            std::stringstream ss;
            ss << in.rdbuf();
            out = ss.str();
            if (out.rfind("\xEF\xBB\xBF", 0) == 0) out.erase(0, 3);
            return true;
        }

        // Every file with this extension under a folder, without the build output.
        static std::vector<std::filesystem::path> FilesIn(const std::filesystem::path& folder) {
            std::vector<std::filesystem::path> out;
            std::error_code ec;
            for (std::filesystem::recursive_directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, ec), end;
                !ec && it != end; it.increment(ec)) {
                const std::filesystem::path& p = it->path();
                std::error_code ec2;
                if (it->is_directory(ec2)) {
                    const std::string name = Utf8(p.filename());
                    if (name == "bin" || name == "obj") it.disable_recursion_pending();
                    continue;
                }
                if (p.extension() == ".cs") out.push_back(p);
            }
            std::sort(out.begin(), out.end());
            return out;
        }

        bool IsEngineFile(const std::filesystem::path& file) const {
            std::error_code ec;
            const std::filesystem::path relative = std::filesystem::relative(file, m_apiDir, ec);
            return !ec && !relative.empty() && *relative.begin() != "..";
        }

        void OpenAt(const std::filesystem::path& file, int line) {
            Doc* doc = nullptr;
            for (auto& d : m_docs) {
                std::error_code ec;
                if (std::filesystem::equivalent(d->path, file, ec)) { doc = d.get(); break; }
            }
            if (!doc) {
                auto fresh = std::make_unique<Doc>();
                fresh->path = file;
                fresh->name = Utf8(file.filename());
                fresh->readOnly = IsEngineFile(file);
                if (!Load(*fresh)) { m_status = "Cannot open " + Utf8(file); return; }
                InitScript(*fresh);
                doc = fresh.get();
                m_docs.push_back(std::move(fresh));
                Refresh();
            }
            doc->focus = true;
            if (line > 0) {
                doc->editor.JumpTo(line);
                doc->markLine = line;
                doc->markArrived = false;
            }
        }

        void DrawFileList(float width) {
            std::filesystem::path toOpen;   // opened after the loops: Open() rebuilds the lists
            auto entry = [&](const std::filesystem::path& file, const std::filesystem::path& base) {
                std::error_code ec;
                std::string label = Utf8(file.filename());   // just the file name, no Api/ folder prefix
                for (const auto& d : m_docs) {
                    std::error_code ec2;
                    if (d->dirty && std::filesystem::equivalent(d->path, file, ec2)) label += " *";
                }
                if (ImGui::Selectable((label + "##" + Utf8(file)).c_str(), false)) { toOpen = file; if (onSelectFile) onSelectFile(file); }
                if (base == m_dir && file.parent_path() == m_dir && ImGui::BeginPopupContextItem()) {
                    ImGui::TextDisabled("%s", Utf8(file.stem()).c_str());
                    if (ImGui::MenuItem("Rename...")) { m_ctxFile = file; m_ctxAction = 1; m_ctxName = Utf8(file.stem()); m_ctxError.clear(); m_openCtx = true; }
                    if (ImGui::MenuItem("Duplicate...")) { m_ctxFile = file; m_ctxAction = 2; m_ctxName = Utf8(file.stem()) + "Copy"; m_ctxError.clear(); m_openCtx = true; }
                    if (ImGui::MenuItem("Delete...")) { m_ctxFile = file; m_ctxAction = 3; m_ctxError.clear(); m_openCtx = true; }
                    ImGui::EndPopup();
                }
                };

            ImGui::BeginChild("##scriptfiles", ImVec2(width, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX);
            if (ImGui::Button("Refresh")) { Refresh(); m_signature = 0; m_lastPoll = -10.0; }
            ImGui::SameLine();
            if (ImGui::Button("New script")) { m_newName[0] = 0; m_newError.clear(); m_openNew = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Makes a new script: one file, Name.cs. Open it in Visual Scripting to see and edit the same code as nodes.");
            ImGui::SameLine();
            ImGui::TextDisabled("%zu files", m_files.size());
            DrawNewScriptPopup(toOpen);
            DrawFileActionPopup(toOpen);
            ImGui::Separator();
            if (m_files.empty()) ImGui::TextWrapped("No .cs files in %s", Utf8(m_dir).c_str());
            for (const std::filesystem::path& file : m_files) entry(file, m_dir);
            ImGui::Spacing();
            if (ImGui::TreeNodeEx("Engine API (read only)", ImGuiTreeNodeFlags_SpanAvailWidth)) {
                // One folder per area, in the same layout as Scripts/SageScriptCore/Api.
                std::map<std::string, std::vector<std::filesystem::path>> groups;
                for (const std::filesystem::path& file : m_apiFiles) {
                    const std::string name = Utf8(file.filename());
                    if (name == "Native.cs" || name == "Script.cs" || name == "ScriptRuntime.cs") continue;   // engine internals
                    std::error_code ec;
                    const std::filesystem::path rel = std::filesystem::relative(file.parent_path(), m_apiDir, ec);
                    std::string group = (ec || rel == ".") ? std::string() : Utf8(rel);
                    for (char& c : group) if (c == '\\') c = '/';
                    if (group.rfind("Api/", 0) == 0) group.erase(0, 4);
                    else if (group == "Api") group.clear();
                    groups[group].push_back(file);
                }
                for (const auto& [group, files] : groups) {
                    if (group.empty()) { for (const auto& f : files) entry(f, m_apiDir); continue; }
                    if (ImGui::TreeNodeEx(group.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
                        for (const auto& f : files) entry(f, m_apiDir);
                        ImGui::TreePop();
                    }
                }
                ImGui::TreePop();
            }
            ImGui::EndChild();
            if (!toOpen.empty()) Open(toOpen);
        }

        // "New script": one file, Name.cs. It opens, ready to type in; Nodes shows the same code as blocks.
        void DrawNewScriptPopup(std::filesystem::path& toOpen) {
            if (m_openNew) { ImGui::OpenPopup("New script##scriptnew"); m_openNew = false; }
            if (!ImGui::BeginPopup("New script##scriptnew")) return;
            ImGui::TextUnformatted("Name of the new script");
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            bool go = ImGui::InputText("##newscriptname", m_newName, sizeof(m_newName), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            go |= ImGui::Button("Create");
            ImGui::Checkbox("With a small example", &m_newExample);
            if (!m_newError.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", m_newError.c_str());
            if (go) {
                const ScriptFiles::Result made = ScriptFiles::Create(m_dir, m_newName, m_newExample ? 1 : 0);
                if (!made.ok) m_newError = made.error;
                else {
                    for (const std::string& f : made.changed) SAGE_LOG_INFO("[script] created %s", f.c_str());
                    m_status = std::string("Created ") + m_newName + ".cs";
                    Refresh();
                    toOpen = ScriptFiles::CodePath(m_dir, m_newName);
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
        }

        // Rename / Duplicate / Delete of a script in the scripts folder.
        void DrawFileActionPopup(std::filesystem::path& toOpen) {
            if (m_openCtx) { ImGui::OpenPopup("##scriptfileaction"); m_openCtx = false; }
            if (!ImGui::BeginPopup("##scriptfileaction")) return;
            const std::string stem = Utf8(m_ctxFile.stem());
            if (m_ctxAction == 3) {
                ImGui::Text("Delete %s.cs?", stem.c_str());
                ImGui::TextDisabled("The file and its node layout are removed. This cannot be undone.");
                if (ImGui::Button("Delete")) {
                    CloseDoc(m_ctxFile);
                    const ScriptFiles::Result r = ScriptFiles::Delete(m_dir, stem);
                    if (!r.ok) m_ctxError = r.error;
                    else { m_status = "Deleted " + stem + ".cs"; Refresh(); ImGui::CloseCurrentPopup(); }
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            }
            else {
                ImGui::TextUnformatted(m_ctxAction == 1 ? "New name" : "Name of the copy");
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%s", m_ctxName.c_str());
                bool go = ImGui::InputText("##ctxname", buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue);
                m_ctxName = buf;
                ImGui::SameLine();
                go |= ImGui::Button(m_ctxAction == 1 ? "Rename" : "Duplicate");
                if (go) {
                    bool refused = false;
                    for (auto& d : m_docs) if (m_ctxAction == 1 && d->dirty && SamePath(d->path, m_ctxFile)) { m_ctxError = "Save " + d->name + " first (it has unsaved edits)."; refused = true; }
                    if (!refused) {
                        if (m_ctxAction == 1) CloseDoc(m_ctxFile);
                        const ScriptFiles::Result r = m_ctxAction == 1 ? ScriptFiles::Rename(m_dir, stem, m_ctxName) : ScriptFiles::Duplicate(m_dir, stem, m_ctxName);
                        if (!r.ok) m_ctxError = r.error;
                        else { m_status = (m_ctxAction == 1 ? "Renamed to " : "Created ") + m_ctxName + ".cs"; Refresh(); toOpen = ScriptFiles::CodePath(m_dir, m_ctxName); ImGui::CloseCurrentPopup(); }
                    }
                }
            }
            if (!m_ctxError.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", m_ctxError.c_str());
            ImGui::EndPopup();
        }

        static bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b) {
            std::error_code ec;
            return std::filesystem::equivalent(a, b, ec);
        }

        void CloseDoc(const std::filesystem::path& file) {
            for (size_t i = 0; i < m_docs.size(); ++i) if (SamePath(m_docs[i]->path, file)) { m_docs.erase(m_docs.begin() + static_cast<long>(i)); break; }
        }

        bool Load(Doc& d) {
            std::string text;
            std::ifstream in(d.path, std::ios::binary);
            if (!in) return false;
            std::stringstream ss;
            ss << in.rdbuf();
            text = ss.str();
            d.bom = text.rfind("\xEF\xBB\xBF", 0) == 0;
            if (d.bom) text.erase(0, 3);
            d.crlf = text.find("\r\n") != std::string::npos;
            if (d.crlf) {
                std::string lf;
                lf.reserve(text.size());
                for (size_t i = 0; i < text.size(); ++i)
                    if (!(text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')) lf += text[i];
                text = std::move(lf);
            }
            d.text = std::move(text);
            d.dirty = false;
            ++d.version;
            ++d.revision;
            d.lastTextEdit = 0.0;
            d.graphDriven = false;
            std::error_code ec;
            d.mtime = std::filesystem::last_write_time(d.path, ec);
            InitScript(d);
            return true;
        }

        bool Save(Doc& d) {
            std::string out = d.bom ? "\xEF\xBB\xBF" : "";
            if (d.crlf) {
                out.reserve(d.text.size() + d.text.size() / 20);
                for (char c : d.text) { if (c == '\n') out += '\r'; out += c; }
            }
            else {
                out += d.text;
            }
            std::ofstream file(d.path, std::ios::binary | std::ios::trunc);
            if (!file) { m_status = "Cannot write " + Utf8(d.path); return false; }
            file << out;
            file.close();
            d.dirty = false;
            std::error_code ec;
            d.mtime = std::filesystem::last_write_time(d.path, ec);
            m_lastPoll = -10.0;   // read the new declarations soon
            m_status = "Saved " + d.name + ". Press Build scripts to compile.";
            if (d.isScript) SaveLayout(d);
            return true;
        }

        // Fixes the indentation and spacing of the whole file. The cursor stays on the same line.
        void Format(Doc& d) {
            if (d.readOnly) return;
            const std::string formatted = FormatCSharp(d.text);
            if (formatted == d.text) { m_status = d.name + " is already formatted."; return; }
            const int line = d.editor.Line();
            d.beforeFormat = d.text;
            d.text = formatted;
            d.dirty = true;
            d.markLine = 0;
            ++d.version;
            ++d.revision;      // the text box starts over with the new text (its own undo history is gone: use "Undo format")
            d.editor.JumpTo(line);
            m_status = "Formatted " + d.name + ". Not saved yet (Ctrl+S).";
        }

        // ---- one tab: toolbar, then the code and / or the nodes ----
        void DrawDoc(Doc& d) {
            DrawDocToolbar(d);
            if (!d.isScript) { DrawCodeBody(d); return; }
            SyncGraph(d);
            DrawScriptBar(d);
            RunAutosave(d);
            if (d.view == 0 || !d.graphReady) { DrawCodeBody(d); return; }
            if (d.view == 2) { DrawGraphBody(d); return; }

            const ImVec2 avail = ImGui::GetContentRegionAvail();
            const float splitter = 7.0f;
            const float h1 = std::clamp(avail.y * d.split, 90.0f, std::max(91.0f, avail.y - 90.0f - splitter));
            ImGui::BeginChild("##graphpane", ImVec2(0.0f, h1), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            DrawGraphBody(d);
            ImGui::EndChild();
            ImGui::InvisibleButton("##splitter", ImVec2(std::max(1.0f, avail.x), splitter));
            if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            if (ImGui::IsItemActive() && avail.y > 1.0f) d.split = std::clamp(d.split + ImGui::GetIO().MouseDelta.y / avail.y, 0.2f, 0.85f);
            {
                const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x, (a.y + b.y) * 0.5f - 1.0f), ImVec2(b.x, (a.y + b.y) * 0.5f + 1.0f), IM_COL32(120, 125, 140, 160));
            }
            ImGui::BeginChild("##codepane", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
            DrawCodeBody(d);
            ImGui::EndChild();
        }

        void DrawGraphBody(Doc& d) {
            const bool stale = d.graphVersion != d.version;   // the code is being typed: wait before editing nodes
            const ScriptGraphView::Result r = d.gview.Draw(d.graph, ImGui::GetContentRegionAvail(), d.diags, stale);
            if (!stale) ApplyGraphEdit(d, r);
            const std::set<int>& sel = d.gview.Selection();
            const int one = sel.size() == 1 ? *sel.begin() : 0;
            if (one != d.jumpedNode) {
                d.jumpedNode = one;
                const auto it = d.nodeLines.find(one);
                if (one && d.view == 1 && it != d.nodeLines.end() && !it->second.empty()) d.editor.JumpTo(it->second.front() + 1);
            }
        }

        void DrawScriptBar(Doc& d) {
            if (ImGui::RadioButton("Code", d.view == 0)) d.view = 0;
            ImGui::SameLine();
            if (ImGui::RadioButton("Split", d.view == 1)) d.view = 1;
            ImGui::SameLine();
            if (ImGui::RadioButton("Nodes", d.view == 2)) d.view = 2;
            ImGui::SameLine();
            int errors = 0, warnings = 0;
            for (const Diagnostic& g : d.diags) (g.severity == Diagnostic::Severity::Error ? errors : warnings)++;
            if (errors) ImGui::TextColored(ImVec4(1, 0.5f, 0.45f, 1), "%d error%s", errors, errors == 1 ? "" : "s");
            else if (warnings) ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%d warning%s", warnings, warnings == 1 ? "" : "s");
            else ImGui::TextDisabled("class %s", d.className.c_str());
            if (errors && ImGui::IsItemHovered()) ImGui::SetTooltip("The nodes have errors: the file is not changed until they are fixed (see the Problems tab).");
            DrawRunsOn(d);
        }

        void DrawRunsOn(Doc& d) {
            if (!runsOn || d.className.empty()) return;
            const double now = ImGui::GetTime();
            if (now - d.runsAt > 0.5) { d.runs = runsOn(d.className); d.runsAt = now; }
            ImGui::TextDisabled("Runs on:");
            ImGui::SameLine();
            if (d.runs.empty()) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.4f, 1.0f), "no object yet, so it does not run");
            else for (size_t i = 0; i < d.runs.size(); ++i) {
                if (i) ImGui::SameLine(0.0f, 4.0f);
                ImGui::Text("%s%s%s", d.runs[i].name.c_str(), d.runs[i].spawned ? " (spawned)" : "", i + 1 < d.runs.size() ? "," : "");
            }
            const bool playing = isPlaying && isPlaying();
            if (playing) ImGui::BeginDisabled();
            auto report = [&](const Result& r) { if (!r.message.empty()) m_status = r.message; d.runsAt = -10.0; };
            const std::string sel = selectionName ? selectionName() : std::string();
            if (!sel.empty() && onAttach) { ImGui::SameLine(); if (ImGui::SmallButton(("Attach to " + sel).c_str())) report(onAttach(d.className)); }
            if (onAddToGame) { ImGui::SameLine(); if (ImGui::SmallButton("Add to game")) report(onAddToGame(d.className)); }
            if (!d.runs.empty() && onDetach) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove from...")) ImGui::OpenPopup("##detachpopup");
                if (ImGui::BeginPopup("##detachpopup")) {
                    for (const RunTarget& t : d.runs) if (ImGui::Selectable(t.name.c_str())) report(onDetach(d.className, t));
                    ImGui::EndPopup();
                }
            }
            if (playing) ImGui::EndDisabled();
        }

        // ---- the graph is a view of the text ----
        void InitScript(Doc& d) {
            d.isScript = !d.readOnly && ScriptSource::DerivesFromScript(d.text);
            d.className = d.isScript ? ScriptSource::FirstScriptClass(d.text) : std::string();
            d.graphVersion = -1;
            d.gview.SetSuggestions(m_actions, m_keys);
            if (!d.isScript) d.graphReady = false;
        }

        std::filesystem::path LayoutFile(const Doc& d) const { return ScriptFiles::LayoutPath(m_dir, Utf8(d.path.stem())); }

        void SyncGraph(Doc& d) {
            if (d.graphVersion == d.version) return;
            const double now = ImGui::GetTime();
            if (d.graphReady && d.lastTextEdit > 0.0 && now - d.lastTextEdit < 0.4) return;   // still typing
            const std::string cls = ScriptSource::FirstScriptClass(d.text);
            if (cls.empty()) { d.graphReady = false; d.graphVersion = d.version; d.diags.clear(); d.className.clear(); return; }
            std::string layout;
            if (d.graphReady && !d.graphText.empty()) layout = ScriptSource::MakeLayout(d.graph, d.graphText);   // keeps the places of methods that did not change
            else ReadText(LayoutFile(d), layout);
            ScriptSource::ReadResult r = ScriptSource::Read(d.text, cls, layout);
            const bool first = !d.graphReady || d.className != cls;
            d.className = cls;
            d.graph = std::move(r.graph);
            d.graph.name = cls;
            d.nodeLines = std::move(r.nodeLines);
            d.graphText = d.text;
            d.graphVersion = d.version;
            d.diags = d.graph.Diagnose();
            d.graphReady = true;
            if (first) d.gview.Reset(d.graph, true); else d.gview.Rebased(d.graph);
        }

        void ApplyGraphEdit(Doc& d, const ScriptGraphView::Result& r) {
            const double now = ImGui::GetTime();
            if (r.codeChanged) {
                ScriptSource::WriteResult w = ScriptSource::Write(d.text, d.graph);
                d.diags = w.diagnostics;
                if (w.ok) {
                    if (w.text != d.text) {
                        d.text = std::move(w.text);
                        d.dirty = true;
                        ++d.version;
                        ++d.revision;           // the code editor starts over with the new text
                        d.beforeFormat.clear();
                        d.graphDriven = true;
                        d.autosaveAt = now + 1.0;
                    }
                    d.graphText = d.text;
                    d.graphVersion = d.version;
                    d.nodeLines = std::move(w.nodeLines);
                    d.layoutDirty = true;
                    d.autosaveAt = std::max(d.autosaveAt, now + 1.0);
                }
                else m_status = "Not written to " + d.name + ": " + w.error;
            }
            else if (r.layoutChanged) { d.layoutDirty = true; d.autosaveAt = now + 1.0; }
        }

        // Changes made with the nodes are saved a moment after the last one (the file is the script).
        void RunAutosave(Doc& d) {
            if (!d.layoutDirty && !(d.dirty && d.graphDriven)) return;
            if (ImGui::GetTime() < d.autosaveAt) return;
            if (d.dirty && d.graphDriven) {
                std::error_code ec;
                const auto t = std::filesystem::last_write_time(d.path, ec);
                if (!ec && t != d.mtime) { d.autosaveAt = ImGui::GetTime() + 5.0; m_status = d.name + " changed on disk: save or revert it before the nodes can save"; return; }
                Save(d);
            }
            if (d.layoutDirty) SaveLayout(d);
        }

        void SaveLayout(Doc& d) {
            d.layoutDirty = false;
            if (!d.isScript || !d.graphReady) return;
            const std::string text = ScriptSource::MakeLayout(d.graph, d.graphText);
            std::error_code ec;
            std::filesystem::create_directories(LayoutFile(d).parent_path(), ec);
            std::ofstream out(LayoutFile(d), std::ios::binary | std::ios::trunc);
            if (out) out << text;
        }

        // The actions of controls.input and the keys offered for Pressed("...") and friends.
        void LoadSuggestions() {
            m_keys = { "Space", "Enter", "Esc", "Tab", "Shift", "Ctrl", "Alt", "Left", "Right", "Up", "Down" };
            for (char c = 'A'; c <= 'Z'; ++c) m_keys.push_back(std::string(1, c));
            m_keys.insert(m_keys.end(), { "LeftClick", "RightClick", "MiddleClick" });
            m_actions.clear();
            std::string text;
            if (!ReadText(m_dir / "controls.input", text)) return;
            std::istringstream in(text);
            std::string line;
            while (std::getline(in, line)) {
                const size_t a = line.find_first_not_of(" \t");
                if (a == std::string::npos || line[a] == '#' || line[a] == '[') continue;
                const size_t eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string name = line.substr(a, eq - a);
                const size_t stop = name.find_first_of(" (\t");
                if (stop != std::string::npos) name = name.substr(0, stop);
                if (!name.empty()) m_actions.push_back(name);
            }
            for (auto& d : m_docs) d->gview.SetSuggestions(m_actions, m_keys);
        }

        // The nodes of the engine API come from the C# source, so a new [Blueprint] function shows up by itself.
        void ReloadApi() {
            ApiNodes::LoadFolder(m_apiDir);
            for (auto& d : m_docs) d->graphVersion = -1;
        }

        void DrawDocToolbar(Doc& d) {
            const ImGuiIO& io = ImGui::GetIO();
            if (d.readOnly) {
                ImGui::TextDisabled("Engine API file (read only)");
            }
            else {
                if (ImGui::Button("Save")) Save(d);
                ImGui::SameLine();
                const bool dirty = d.dirty;
                if (!dirty) ImGui::BeginDisabled();
                if (ImGui::Button("Revert")) Load(d);
                if (!dirty) ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Format")) Format(d);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fix the indentation and spacing of the whole file (Shift+Alt+F).\nYour braces, strings and comments stay as they are.");
                if (!d.beforeFormat.empty()) {
                    ImGui::SameLine();
                    if (ImGui::Button("Undo format")) {
                        d.text = std::move(d.beforeFormat);
                        d.beforeFormat.clear();
                        d.dirty = true;
                        ++d.version;
                        ++d.revision;
                    }
                }
            }
            ImGui::SameLine();
            ImGui::TextDisabled("Line %d  %s", d.editor.Line(), Utf8(d.path).c_str());
        }

        void DrawCodeBody(Doc& d) {
            const ImGuiIO& io = ImGui::GetIO();
            std::vector<int> mark;
            if (d.markLine > 0) mark.push_back(d.markLine);
            if (d.isScript && d.graphReady && d.graphVersion == d.version)   // the lines of the selected nodes
                for (const int id : d.gview.Selection()) {
                    const auto it = d.nodeLines.find(id);
                    if (it != d.nodeLines.end()) for (const int line : it->second) mark.push_back(line + 1);
                }

            CodeEditor::Options options;
            options.font = m_font;
            options.readOnly = d.readOnly;
            options.highlight = &mark;
            // underline the word under the mouse while Ctrl / Cmd is held (found on the previous frame)
            if (io.KeyCtrl && m_hover.doc == &d && !m_hover.symbols.empty() && m_hover.version == d.version) {
                options.linkBegin = static_cast<int>(m_hover.begin);
                options.linkEnd = static_cast<int>(m_hover.end);
            }
            const std::string id = Utf8(d.path) + "#" + std::to_string(d.revision);
            const ImVec2 size = ImGui::GetContentRegionAvail();
            if (d.editor.Draw(id.c_str(), d.text, ImVec2(std::max(size.x, 50.0f), std::max(size.y, 50.0f)), options)) {
                d.dirty = true;
                d.lastTextEdit = ImGui::GetTime();
                d.graphDriven = false;
                d.markLine = 0;
                ++d.version;
                d.beforeFormat.clear();   // "Undo format" only goes back to the text it formatted
            }
            if (d.markLine > 0) {   // the mark goes away when the cursor leaves the line
                if (d.editor.Line() == d.markLine) d.markArrived = true;
                else if (d.markArrived) d.markLine = 0;
            }

            if (!d.readOnly && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && io.KeyCtrl &&
                ImGui::IsKeyPressed(ImGuiKey_S, false))
                Save(d);
            if (!d.readOnly && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && io.KeyShift && io.KeyAlt &&
                ImGui::IsKeyPressed(ImGuiKey_F, false))
                Format(d);

            HandleMouse(d);
        }

        void HandleMouse(Doc& d) {
            const ImGuiIO& io = ImGui::GetIO();
            const int offset = d.editor.Hovered();
            if (offset < 0) {
                if (m_hover.doc == &d) m_hover = Hover{};
                return;
            }
            if (m_hover.doc != &d || m_hover.offset != offset || m_hover.version != d.version || m_hover.index != m_indexVersion) {
                const bool sameWord = m_hover.doc == &d && m_hover.version == d.version && m_hover.index == m_indexVersion &&
                    static_cast<size_t>(offset) >= m_hover.begin && static_cast<size_t>(offset) < m_hover.end;
                if (!sameWord) {
                    m_hover = Hover{};
                    m_hover.symbols = m_index.Resolve(d.path, d.text, static_cast<size_t>(offset), &m_hover.begin, &m_hover.end);
                    m_hoverSince = ImGui::GetTime();
                }
                m_hover.doc = &d;
                m_hover.offset = offset;
                m_hover.version = d.version;
                m_hover.index = m_indexVersion;
            }
            if (m_hover.symbols.empty()) return;

            if (io.KeyCtrl) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_pressed = static_cast<int>(m_hover.begin);
            }
            if (m_pressed >= 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {   // on release, so nothing gets selected there
                if (m_pressed == static_cast<int>(m_hover.begin)) {
                    const CodeSymbol& target = m_hover.symbols.front();
                    if (IsInputSymbol(target)) {
                        if (onOpenInput) onOpenInput(target.kind == CodeSymbol::Kind::Action ? target.name : std::string());
                    }
                    else {
                        m_goTo = target.file;
                        m_goToLine = target.line;
                    }
                }
                m_pressed = -1;
            }

            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && (io.KeyCtrl || ImGui::GetTime() - m_hoverSince > 0.35))
                DrawTooltip();
        }

        void DrawTooltip() {
            const float wrap = ImGui::GetFontSize() * 32.0f;
            ImGui::BeginTooltip();
            const size_t shown = std::min<size_t>(m_hover.symbols.size(), 4);
            for (size_t i = 0; i < shown; ++i) {
                const CodeSymbol& s = m_hover.symbols[i];
                if (i > 0) ImGui::Separator();
                if (m_font) ImGui::PushFont(m_font, 0.0f);
                ImGui::PushTextWrapPos(wrap);
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(150, 215, 255, 255));
                ImGui::TextUnformatted(s.signature.c_str());
                ImGui::PopStyleColor();
                ImGui::PopTextWrapPos();
                if (m_font) ImGui::PopFont();
                if (!s.container.empty() && s.container != "Api" && s.kind != CodeSymbol::Kind::Action)
                    ImGui::TextDisabled("part of %s", s.container.c_str());
                if (!s.doc.empty()) {
                    ImGui::PushTextWrapPos(wrap);
                    ImGui::TextUnformatted(s.doc.c_str());
                    ImGui::PopTextWrapPos();
                }
            }
            if (m_hover.symbols.size() > shown) ImGui::TextDisabled("+ %zu more", m_hover.symbols.size() - shown);
            const CodeSymbol& first = m_hover.symbols.front();
            if (IsInputSymbol(first)) ImGui::TextDisabled("Set up in Input Actions (%s opens it)", ClickName());
            else ImGui::TextDisabled("%s: %s, line %d", ClickName(), Utf8(first.file.filename()).c_str(), first.line);
            ImGui::EndTooltip();
        }

        // Files changed by something else (Visual Studio, git, the visual scripting panel) are reloaded, unless they have
        // edits here; the names used for hover help are read again when any source file changed.
        void PollExternalChanges() {
            const double now = ImGui::GetTime();
            if (now - m_lastPoll < 1.0) return;
            m_lastPoll = now;
            for (auto& d : m_docs) {
                std::error_code ec;
                const auto t = std::filesystem::last_write_time(d->path, ec);
                if (ec || t == d->mtime) continue;
                if (!d->dirty) Load(*d);
                else m_status = d->name + " changed on disk, but you have unsaved edits";
            }

            Refresh();
            {
                std::uint64_t api = 1;
                for (const auto& f : m_apiFiles) {
                    std::error_code ec;
                    const auto t = std::filesystem::last_write_time(f, ec);
                    api = api * 1099511628211ull + std::filesystem::hash_value(f);
                    if (!ec) api = api * 1099511628211ull + static_cast<std::uint64_t>(t.time_since_epoch().count());
                }
                if (api != m_apiSignature) { if (m_apiSignature != 0) ReloadApi(); m_apiSignature = api; }
            }
            std::uint64_t signature = 1;
            auto add = [&](const std::filesystem::path& file) {
                std::error_code ec;
                const auto t = std::filesystem::last_write_time(file, ec);
                signature = signature * 1099511628211ull + std::filesystem::hash_value(file);
                if (!ec) signature = signature * 1099511628211ull + static_cast<std::uint64_t>(t.time_since_epoch().count());
                };
            for (const auto& f : m_apiFiles) add(f);
            for (const auto& f : m_files) add(f);
            add(m_dir / "controls.input");
            if (signature == m_signature) return;
            m_signature = signature;

            m_index.Clear();
            std::string text;
            for (const auto& f : m_apiFiles)
                if (ReadText(f, text)) m_index.AddSource(f, text, true);
            for (const auto& f : m_files)
                if (ReadText(f, text)) m_index.AddSource(f, text, false);
            if (ReadText(m_dir / "controls.input", text)) m_index.AddControls(m_dir / "controls.input", text);
            ++m_indexVersion;
            LoadSuggestions();
        }

        void Refresh() {
            m_files = FilesIn(m_dir);
            m_apiFiles = FilesIn(m_apiDir);
        }

        std::filesystem::path              m_dir;
        std::filesystem::path              m_apiDir;
        std::vector<std::filesystem::path> m_files;
        std::vector<std::filesystem::path> m_apiFiles;
        bool                               m_showFiles = true;   // the script list on the left can be hidden
        std::vector<std::unique_ptr<Doc>>  m_docs;
        std::string                        m_status;
        bool                               m_openNew = false;
        char                               m_newName[64] = {};
        std::string                        m_newError;
        double                             m_lastPoll = -10.0;

        ImFont* m_font = nullptr;
        CodeIndex             m_index;
        std::uint64_t         m_signature = 0;
        int                   m_indexVersion = 0;
        Hover                 m_hover;
        double                m_hoverSince = 0.0;
        int                   m_pressed = -1;
        std::filesystem::path m_goTo;
        int                   m_goToLine = 0;

        // file actions, suggestions, API
        std::filesystem::path m_ctxFile;
        int                   m_ctxAction = 0;     // 1 rename, 2 duplicate, 3 delete
        std::string           m_ctxName, m_ctxError;
        bool                  m_openCtx = false;
        bool                  m_newExample = true;
        std::vector<std::string> m_actions, m_keys;
        std::uint64_t         m_apiSignature = 0;
    };

} // namespace Sage