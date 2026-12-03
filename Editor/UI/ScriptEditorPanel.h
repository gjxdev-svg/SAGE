#pragma once

// Put this file in Editor/UI/ScriptEditorPanel.h  (replaces the existing one)
//
// A code editor for the game's C# scripts (Scripts/GameScripts/**/*.cs): file list, tabs, save, build.
//   * colored C#
//   * hold the mouse over a name to see what it is and what it does (engine API, your scripts, Actions.<Name>)
//   * Ctrl+click (Cmd+click on a Mac) goes to where it is defined; engine API files open read only, input actions open
//     the Input Actions window (controls.input belongs to the engine and is not edited here)
// Edits are written to disk; "Build" compiles them and the running game hot reloads the new DLL.
// Needs UI/CodeEditor.h/.cpp and UI/CodeIndex.h/.cpp.

#include "Core/Log.h"
#include "UI/CodeEditor.h"
#include "UI/CodeIndex.h"
#include "Scene/VisualScript/CodeFormat.h"
#include "Scene/VisualScript/ScriptFiles.h"

#include "imgui.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace Sage {

    class ScriptEditorPanel {
    public:
        std::function<void()> onBuild;          // the Build button
        std::function<bool()> isBuilding;       // disables the button while true
        std::function<void(const std::string& action)> onOpenInput;   // Ctrl+click on an input action: show where it is set up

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
        }

        explicit ScriptEditorPanel(std::filesystem::path scriptsDir)
            : m_dir(std::move(scriptsDir)), m_apiDir(m_dir.parent_path() / "SageScriptCore") {
            if (ImGui::GetCurrentContext()) {   // a monospace font for the code (built into Dear ImGui)
                ImFontAtlas* fonts = ImGui::GetIO().Fonts;
                if (fonts->Fonts.empty()) fonts->AddFontDefault();   // keep the rest of the editor on the normal font
                m_font = fonts->AddFontDefaultVector();
            }
            Refresh();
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
            DrawFileList(u * 11.0f);

            ImGui::SameLine();
            ImGui::BeginGroup();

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
                std::string label = Utf8(std::filesystem::relative(file, base, ec));
                std::replace(label.begin(), label.end(), '\\', '/');
                for (const auto& d : m_docs) {
                    std::error_code ec2;
                    if (d->dirty && std::filesystem::equivalent(d->path, file, ec2)) label += " *";
                }
                if (ImGui::Selectable((label + "##" + Utf8(file)).c_str(), false)) toOpen = file;
                };

            ImGui::BeginChild("##scriptfiles", ImVec2(width, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX);
            if (ImGui::Button("Refresh")) { Refresh(); m_signature = 0; m_lastPoll = -10.0; }
            ImGui::SameLine();
            if (ImGui::Button("New script")) { m_newName[0] = 0; m_newError.clear(); m_openNew = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Makes a new script: one file, Name.cs. Open it in Visual Scripting to see and edit the same code as nodes.");
            ImGui::SameLine();
            ImGui::TextDisabled("%zu files", m_files.size());
            DrawNewScriptPopup(toOpen);
            ImGui::Separator();
            if (m_files.empty()) ImGui::TextWrapped("No .cs files in %s", Utf8(m_dir).c_str());
            for (const std::filesystem::path& file : m_files) entry(file, m_dir);
            ImGui::Spacing();
            if (ImGui::TreeNodeEx("Engine API (read only)", ImGuiTreeNodeFlags_SpanAvailWidth)) {
                for (const std::filesystem::path& file : m_apiFiles) entry(file, m_apiDir);
                ImGui::TreePop();
            }
            ImGui::EndChild();
            if (!toOpen.empty()) Open(toOpen);
        }

        // "New script": one file, Name.cs. It opens, ready to type in; Visual Scripting shows the same code as nodes.
        void DrawNewScriptPopup(std::filesystem::path& toOpen) {
            if (m_openNew) { ImGui::OpenPopup("New script##scriptnew"); m_openNew = false; }
            if (!ImGui::BeginPopup("New script##scriptnew")) return;
            ImGui::TextUnformatted("Name of the new script");
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            bool go = ImGui::InputText("##newscriptname", m_newName, sizeof(m_newName), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            go |= ImGui::Button("Create");
            if (!m_newError.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", m_newError.c_str());
            if (go) {
                const ScriptFiles::Result made = ScriptFiles::Create(m_dir, m_newName);
                if (!made.ok) {
                    m_newError = made.error;
                }
                else {
                    for (const std::string& f : made.created) SAGE_LOG_INFO("[script] created %s", f.c_str());
                    m_status = std::string("Created ") + m_newName + ".cs";
                    Refresh();
                    toOpen = ScriptFiles::HandPath(m_dir, m_newName);
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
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
            std::error_code ec;
            d.mtime = std::filesystem::last_write_time(d.path, ec);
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

        void DrawDoc(Doc& d) {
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

            std::vector<int> mark;
            if (d.markLine > 0) mark.push_back(d.markLine);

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
        }

        void Refresh() {
            m_files = FilesIn(m_dir);
            m_apiFiles = FilesIn(m_apiDir);
        }

        std::filesystem::path              m_dir;
        std::filesystem::path              m_apiDir;
        std::vector<std::filesystem::path> m_files;
        std::vector<std::filesystem::path> m_apiFiles;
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
    };

} // namespace Sage