// Put this file in Editor/UI/EditorPanels.cpp
#include "UI/EditorPanels.h"

#include "Scene/Components.h"
#include "Scene/Reflection.h"
#include "UI/ReflectionUI.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <set>

namespace Sage {

    namespace {

        const char* DisplayName(flecs::entity e) {
            const Name* n = e.try_get<Name>();
            return (n && !n->value.empty()) ? n->value.c_str() : "(unnamed)";
        }

        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        nlohmann::json ComponentJson(const ComponentInfo& info, flecs::entity e) {
            nlohmann::json value;
            if (!info.toJson(e, value)) value = nlohmann::json::object();
            return value;
        }

    } // namespace

    // ============================================================================
    //  Hierarchy
    // ============================================================================
    namespace {

        struct HierarchyState {
            Guid renaming;
            char renameBuffer[128] = {};
            bool focusRename = false;
            char filter[64] = {};
        };
        HierarchyState g_hier;

        void BeginRename(flecs::entity e, const Guid& guid) {
            g_hier.renaming = guid;
            std::strncpy(g_hier.renameBuffer, DisplayName(e), sizeof(g_hier.renameBuffer) - 1);
            g_hier.renameBuffer[sizeof(g_hier.renameBuffer) - 1] = '\0';
            if (std::strcmp(g_hier.renameBuffer, "(unnamed)") == 0) g_hier.renameBuffer[0] = '\0';
            g_hier.focusRename = true;
        }

        void DrawHierarchyNode(EditorContext& ctx, flecs::entity e, std::function<void()>& deferred, const std::string& filter) {
            Scene& scene = *ctx.scene;
            const Guid guid = scene.GetGuid(e);
            const std::vector<flecs::entity> children = scene.Children(e);

            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
            if (children.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
            if (guid == ctx.selected) flags |= ImGuiTreeNodeFlags_Selected;

            ImGui::PushID(static_cast<int>(std::hash<Guid>{}(guid) & 0x7fffffff));

            bool open = false;
            if (g_hier.renaming == guid) {
                open = ImGui::TreeNodeEx("##rename", flags);
                ImGui::SameLine();
                if (g_hier.focusRename) { ImGui::SetKeyboardFocusHere(); g_hier.focusRename = false; }
                ImGui::SetNextItemWidth(-1.0f);
                const bool commit = ImGui::InputText("##name", g_hier.renameBuffer, sizeof(g_hier.renameBuffer),
                    ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
                if (commit || ImGui::IsItemDeactivated()) {
                    if (commit || ImGui::IsItemDeactivatedAfterEdit()) {
                        const ComponentInfo* info = ComponentRegistry::Get().Find("Name");
                        if (info) {
                            const nlohmann::json before = ComponentJson(*info, e);
                            nlohmann::json after = before;
                            after["value"] = std::string(g_hier.renameBuffer);
                            ctx.SetComponent(guid, "Name", before, after, "Rename");
                            EndEditorGesture();
                        }
                    }
                    g_hier.renaming = Guid{};
                }
            }
            else {
                open = ImGui::TreeNodeEx("##node", flags, "%s", DisplayName(e));

                if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) ctx.selected = guid;
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && ctx.Editing()) BeginRename(e, guid);

                if (ImGui::BeginPopupContextItem("node_menu")) {
                    if (ImGui::MenuItem("Create Child")) {
                        deferred = [&ctx, guid] {
                            Guid created;
                            ctx.Structural("Create Entity", [&] {
                                flecs::entity parent = ctx.scene->FindByGuid(guid);
                                created = ctx.scene->GetGuid(ctx.scene->CreateEntity("New Entity", parent));
                                });
                            if (created.IsValid()) ctx.selected = created;
                            };
                    }
                    if (ImGui::MenuItem("Rename", "F2", false, ctx.Editing())) BeginRename(e, guid);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Delete", "Del", false, ctx.Editing())) {
                        deferred = [&ctx, guid] {
                            ctx.Structural("Delete Entity", [&] { ctx.scene->DestroyEntity(ctx.scene->FindByGuid(guid)); });
                            if (!ctx.scene->FindByGuid(ctx.selected).id()) ctx.selected = Guid{};
                            };
                    }
                    ImGui::EndPopup();
                }

                if (ctx.Editing() && ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                    ImGui::SetDragDropPayload("SAGE_ENTITY", &guid, sizeof(Guid));
                    ImGui::TextUnformatted(DisplayName(e));
                    ImGui::EndDragDropSource();
                }
                if (ctx.Editing() && ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SAGE_ENTITY")) {
                        const Guid dropped = *static_cast<const Guid*>(payload->Data);
                        deferred = [&ctx, dropped, guid] {
                            ctx.Structural("Reparent", [&] {
                                flecs::entity child = ctx.scene->FindByGuid(dropped);
                                flecs::entity parent = ctx.scene->FindByGuid(guid);
                                if (child.id() && parent.id() && child.id() != parent.id()) ctx.scene->SetParent(child, parent);
                                });
                            };
                    }
                    ImGui::EndDragDropTarget();
                }
            }

            if (open) {
                for (flecs::entity c : children) DrawHierarchyNode(ctx, c, deferred, filter);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }

        void DrawFilteredList(EditorContext& ctx, const std::string& filter) {
            Scene& scene = *ctx.scene;
            for (flecs::entity e : scene.AllEntities()) {
                if (Lower(DisplayName(e)).find(filter) == std::string::npos) continue;
                const Guid guid = scene.GetGuid(e);
                ImGui::PushID(static_cast<int>(std::hash<Guid>{}(guid) & 0x7fffffff));
                if (ImGui::Selectable(DisplayName(e), guid == ctx.selected)) ctx.selected = guid;
                ImGui::PopID();
            }
        }

    } // namespace

    void DrawHierarchyPanel(EditorContext& ctx) {
        if (!ctx.scene) return;
        std::function<void()> deferred;   // structural changes run after the tree is drawn (the tree holds entity handles)

        const bool editing = ctx.Editing();
        if (!editing) ImGui::BeginDisabled();
        if (ImGui::Button("+ Entity")) {
            deferred = [&ctx] {
                Guid created;
                ctx.Structural("Create Entity", [&] {
                    flecs::entity parent = ctx.scene->FindByGuid(ctx.selected);
                    created = ctx.scene->GetGuid(ctx.scene->CreateEntity("New Entity", parent));   // child of the selection, or a root
                    });
                if (created.IsValid()) ctx.selected = created;
                };
        }
        ImGui::SameLine();
        const bool hasSelection = ctx.scene->FindByGuid(ctx.selected).id() != 0;
        if (!hasSelection) ImGui::BeginDisabled();
        if (ImGui::Button("Delete")) {
            deferred = [&ctx] {
                ctx.Structural("Delete Entity", [&] { ctx.scene->DestroyEntity(ctx.scene->FindByGuid(ctx.selected)); });
                ctx.selected = Guid{};
                };
        }
        if (!hasSelection) ImGui::EndDisabled();
        if (!editing) ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##filter", "Search", g_hier.filter, sizeof(g_hier.filter));
        ImGui::TextDisabled("%zu entities", ctx.scene->EntityCount());
        ImGui::Separator();

        if (ImGui::BeginChild("tree", ImVec2(0, 0), ImGuiChildFlags_None)) {
            const std::string filter = Lower(g_hier.filter);
            if (!filter.empty()) {
                DrawFilteredList(ctx, filter);
            }
            else {
                // Drop target that turns an entity back into a root.
                if (editing) {
                    ImGui::Selectable("(scene root)", false, ImGuiSelectableFlags_None, ImVec2(0, 0));
                    if (ImGui::BeginDragDropTarget()) {
                        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SAGE_ENTITY")) {
                            const Guid dropped = *static_cast<const Guid*>(payload->Data);
                            deferred = [&ctx, dropped] {
                                ctx.Structural("Unparent", [&] {
                                    flecs::entity child = ctx.scene->FindByGuid(dropped);
                                    if (child.id()) ctx.scene->SetParent(child, flecs::entity{});
                                    });
                                };
                        }
                        ImGui::EndDragDropTarget();
                    }
                }
                for (flecs::entity root : ctx.scene->Roots()) DrawHierarchyNode(ctx, root, deferred, filter);
            }

            // Keyboard: F2 renames, Delete deletes (only while this panel is focused and nothing is being typed)
            if (editing && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && hasSelection) {
                if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) BeginRename(ctx.scene->FindByGuid(ctx.selected), ctx.selected);
                if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                    deferred = [&ctx] {
                        ctx.Structural("Delete Entity", [&] { ctx.scene->DestroyEntity(ctx.scene->FindByGuid(ctx.selected)); });
                        ctx.selected = Guid{};
                        };
                }
            }
        }
        ImGui::EndChild();

        if (deferred) deferred();
    }

    // ============================================================================
    //  Inspector
    // ============================================================================
    void DrawInspectorPanel(EditorContext& ctx) {
        if (!ctx.scene) return;
        flecs::entity e = ctx.scene->FindByGuid(ctx.selected);
        if (e.id() == 0) {
            ImGui::TextDisabled("Select an entity in the Hierarchy or the Scene View.");
            return;
        }

        if (!ctx.Editing()) ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Play mode: changes are discarded when you press Stop.");
        ImGui::TextDisabled("GUID %s", ctx.selected.ToString().c_str());
        ImGui::Separator();

        ComponentRegistry& registry = ComponentRegistry::Get();
        std::function<void()> deferred;

        for (const ComponentInfo& info : registry.All()) {
            if (!info.has(e)) continue;

            const bool core = (info.name == "Name" || info.name == "Transform");   // always present, cannot be removed
            ImGui::PushID(info.name.c_str());

            bool keep = true;
            const bool expanded = core ? ImGui::CollapsingHeader(info.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)
                : ImGui::CollapsingHeader(info.name.c_str(), &keep, ImGuiTreeNodeFlags_DefaultOpen);

            if (!keep) {   // the X on the header
                const nlohmann::json saved = ComponentJson(info, e);
                const std::string name = info.name;
                const Guid target = ctx.selected;
                deferred = [&ctx, name, saved, target, &info] {
                    if (ctx.Editing() && ctx.commands) {
                        ctx.commands->Execute(std::make_unique<ComponentPresenceCommand>(*ctx.scene, target, name, false, saved, "Remove " + name));
                    }
                    else if (flecs::entity en = ctx.scene->FindByGuid(target); en.id() && info.remove) {
                        info.remove(en);
                    }
                    };
            }
            else if (expanded) {
                void* data = info.access(e);
                const nlohmann::json before = ComponentJson(info, e);
                bool changed = false;
                for (const FieldDesc& field : info.fields) {
                    changed |= DrawFieldEditor(field, data);
                    if (ImGui::IsItemDeactivatedAfterEdit()) EndEditorGesture();
                }
                if (changed) ctx.SetComponent(ctx.selected, info.name, before, ComponentJson(info, e), "Edit " + info.name);
            }
            ImGui::PopID();
        }

        ImGui::Spacing();
        if (ImGui::Button("Add Component", ImVec2(-1.0f, 0.0f))) ImGui::OpenPopup("add_component");
        if (ImGui::BeginPopup("add_component")) {
            bool any = false;
            for (const ComponentInfo& info : registry.All()) {
                if (info.has(e)) continue;
                any = true;
                if (ImGui::MenuItem(info.name.c_str())) {
                    const std::string name = info.name;
                    const Guid target = ctx.selected;
                    deferred = [&ctx, name, target, &info] {
                        if (ctx.Editing() && ctx.commands) {
                            ctx.commands->Execute(std::make_unique<ComponentPresenceCommand>(*ctx.scene, target, name, true, nlohmann::json::object(), "Add " + name));
                        }
                        else if (flecs::entity en = ctx.scene->FindByGuid(target); en.id()) {
                            info.fromJson(en, nlohmann::json::object());
                        }
                        };
                }
            }
            if (!any) ImGui::TextDisabled("Every component is already on this entity.");
            ImGui::EndPopup();
        }

        if (const WorldTransform* w = e.try_get<WorldTransform>())
            ImGui::TextDisabled("World position  %.2f  %.2f", w->matrix[3][0], w->matrix[3][1]);

        if (deferred) deferred();
    }

    // ============================================================================
    //  Asset browser
    // ============================================================================
    void DrawAssetBrowserPanel(EditorContext& ctx) {
        if (!ctx.assets) return;

        static std::string currentFolder;   // relative to Assets/, forward slashes, "" = root
        static char filter[64] = {};
        static Guid selectedAsset;

        ImGui::SetNextItemWidth(220.0f);
        ImGui::InputTextWithHint("##assetfilter", "Search assets", filter, sizeof(filter));
        ImGui::SameLine();
        ImGui::TextDisabled("%zu assets in %s", ctx.assets->AssetCount(), ctx.assets->Root().string().c_str());
        ImGui::Separator();

        const std::string needle = Lower(filter);
        const std::vector<AssetInfo> all = ctx.assets->List();

        auto openAsset = [&](const AssetInfo& a) {
            const std::string ext = Lower(a.path.extension().string());
            if (ext == ".scene" && ctx.openScene) ctx.openScene(a.path);
            };

        auto drawFile = [&](const AssetInfo& a, const std::string& label) {
            ImGui::PushID(a.guid.ToString().c_str());
            if (ImGui::Selectable(label.c_str(), a.guid == selectedAsset, ImGuiSelectableFlags_AllowDoubleClick)) {
                selectedAsset = a.guid;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openAsset(a);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::Text("%s", a.path.generic_string().c_str());
                ImGui::TextDisabled("GUID %s", a.guid.ToString().c_str());
                if (Lower(a.path.extension().string()) == ".scene") ImGui::TextDisabled("Double click to open");
                ImGui::EndTooltip();
            }
            ImGui::PopID();
            };

        if (ImGui::BeginChild("assets", ImVec2(0, 0), ImGuiChildFlags_None)) {
            if (!needle.empty()) {
                for (const AssetInfo& a : all) {
                    const std::string path = a.path.generic_string();
                    if (Lower(path).find(needle) != std::string::npos) drawFile(a, path);
                }
            }
            else {
                if (!currentFolder.empty()) {
                    if (ImGui::Selectable(("[..]  " + currentFolder).c_str())) {
                        const size_t slash = currentFolder.find_last_of('/');
                        currentFolder = (slash == std::string::npos) ? std::string() : currentFolder.substr(0, slash);
                    }
                }

                const std::string prefix = currentFolder.empty() ? std::string() : currentFolder + "/";
                std::set<std::string> folders;
                std::vector<const AssetInfo*> files;
                for (const AssetInfo& a : all) {
                    const std::string path = a.path.generic_string();
                    if (path.compare(0, prefix.size(), prefix) != 0) continue;
                    const std::string rest = path.substr(prefix.size());
                    const size_t slash = rest.find('/');
                    if (slash == std::string::npos) files.push_back(&a);
                    else folders.insert(rest.substr(0, slash));
                }

                for (const std::string& folder : folders) {
                    if (ImGui::Selectable(("[+]  " + folder).c_str())) currentFolder = prefix + folder;
                }
                for (const AssetInfo* a : files) drawFile(*a, a->path.filename().generic_string());
            }
        }
        ImGui::EndChild();
    }

    // ============================================================================
    //  Console
    // ============================================================================
    void ConsoleLog::Add(LogLevel level, const std::string& line) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lines.push_back({ level, line });
        while (m_lines.size() > 2000) m_lines.pop_front();
    }

    void ConsoleLog::Clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lines.clear();
    }

    void ConsoleLog::Draw() {
        if (ImGui::Button("Clear")) Clear();
        ImGui::SameLine();
        ImGui::Checkbox("Info", &m_showInfo);
        ImGui::SameLine();
        ImGui::Checkbox("Warn", &m_showWarn);
        ImGui::SameLine();
        ImGui::Checkbox("Error", &m_showError);
        ImGui::SameLine();
        ImGui::Checkbox("Auto-scroll", &m_autoScroll);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(180.0f);
        ImGui::InputTextWithHint("##consolefilter", "Filter", m_filter, sizeof(m_filter));
        ImGui::Separator();

        const std::string needle = Lower(m_filter);
        if (ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (const Line& line : m_lines) {
                if (line.level == LogLevel::Info && !m_showInfo) continue;
                if (line.level == LogLevel::Warn && !m_showWarn) continue;
                if (line.level == LogLevel::Error && !m_showError) continue;
                if (!needle.empty() && Lower(line.text).find(needle) == std::string::npos) continue;

                ImVec4 color(0.85f, 0.85f, 0.85f, 1.0f);
                if (line.level == LogLevel::Warn)  color = ImVec4(1.0f, 0.8f, 0.3f, 1.0f);
                if (line.level == LogLevel::Error) color = ImVec4(1.0f, 0.4f, 0.35f, 1.0f);
                ImGui::TextColored(color, "%s", line.text.c_str());
            }
            if (m_autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

} // namespace Sage