// Put this file in Editor/UI/EditorPanels.cpp
#include "Scene/Prefab.h"
#include "UI/EditorPanels.h"

#include "Scene/ComponentState.h"
#include "Scene/Components.h"
#include "Scene/Reflection.h"
#include "Scene/ScriptComponent.h"
#include "Scene/VisualScript/ScriptFiles.h"
#include "UI/ReflectionUI.h"
#include "UI/InfiniteDrag.h"
#include "UI/PanelIcons.h"
#include "UI/ThumbnailCache.h"

#include "imgui.h"
#include <stb_image.h>

#include <algorithm>
#include <filesystem>
#include <vector>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <chrono>
#include <ctime>
#include <fstream>
#include <map>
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
            std::vector<Guid> order;   // the rows drawn this frame, top to bottom (Shift-click selects a range of them)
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

        // The Create menu shared by the Hierarchy background and the node menu. `parent` may be invalid (a new root).
        void QueueCreate(EditorContext& ctx, std::function<void()>& deferred, Guid parent, const char* name, std::vector<std::string> components) {
            deferred = [&ctx, parent, name = std::string(name), components = std::move(components)] {
                Guid created;
                ctx.Structural("Create Entity", [&] {
                    flecs::entity p = ctx.scene->FindByGuid(parent);
                    flecs::entity e = ctx.scene->CreateEntity(name.c_str(), p);
                    for (const std::string& c : components)
                        if (const ComponentInfo* info = ComponentRegistry::Get().Find(c)) info->fromJson(e, nlohmann::json::object());
                    created = ctx.scene->GetGuid(e);
                    });
                if (created.IsValid()) ctx.selected = created;
                };
        }

        // A UI Canvas object: it shows a UI screen while the game runs. A UI screen only appears in the game through one of these.
        void QueueCreateCanvas(EditorContext& ctx, std::function<void()>& deferred, Guid parent, const std::string& screen) {
            deferred = [&ctx, parent, screen] {
                Guid created;
                ctx.Structural("Create UI Canvas", [&] {
                    flecs::entity p = ctx.scene->FindByGuid(parent);
                    flecs::entity e = ctx.scene->CreateEntity(screen.empty() ? "UI Canvas" : screen.c_str(), p);
                    if (const ComponentInfo* info = ComponentRegistry::Get().Find("Script")) {
                        nlohmann::json fields = nlohmann::json::object();
                        if (!screen.empty()) fields["Canvas"] = screen;
                        info->fromJson(e, nlohmann::json{ { "className", "UICanvas" }, { "fields", fields.dump() } });
                    }
                    created = ctx.scene->GetGuid(e);
                    });
                if (created.IsValid()) ctx.selected = created;
                };
        }

        // Accepts a .ui file dragged from the Project panel: it becomes a UI Canvas object under `parent`.
        void AcceptUiDrop(EditorContext& ctx, std::function<void()>& deferred, Guid parent) {
            if (!ctx.Editing() || !ImGui::BeginDragDropTarget()) return;
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SAGE_UI"))
                QueueCreateCanvas(ctx, deferred, parent, static_cast<const char*>(payload->Data));
            ImGui::EndDragDropTarget();
        }

        void DrawCreateMenu(EditorContext& ctx, std::function<void()>& deferred, Guid parent) {
            if (ImGui::BeginMenu("UI")) {
                if (ImGui::MenuItem("Canvas")) QueueCreateCanvas(ctx, deferred, parent, "");
                ImGui::TextDisabled("Or drag a .ui file from Project here.");
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Create Empty")) QueueCreate(ctx, deferred, parent, "Empty", {});
            if (ImGui::BeginMenu("2D Object")) {
                if (ImGui::MenuItem("Sprite")) QueueCreate(ctx, deferred, parent, "Sprite", { "Sprite" });
                if (ImGui::MenuItem("Physics Box")) QueueCreate(ctx, deferred, parent, "Physics Box", { "Sprite", "RigidBody2D", "BoxCollider2D" });
                if (ImGui::MenuItem("Static Collider")) QueueCreate(ctx, deferred, parent, "Static Collider", { "BoxCollider2D" });
                ImGui::EndMenu();
            }
        }

        // What an object is, for its icon: judged from the components it has.
        PanelIcons::EntityKind KindOfEntity(flecs::entity e, bool hasChildren) {
            auto has = [&](const char* name) { const ComponentInfo* i = ComponentRegistry::Get().Find(name); return i && i->has(e); };
            using K = PanelIcons::EntityKind;
            if (const Script* sc = e.try_get<Script>(); sc && sc->className == "UICanvas") return K::Canvas;
            if (has("RigidBody2D")) return K::Physics;
            if (has("Sprite")) return K::Sprite;
            if (has("AudioSource")) return K::Audio;
            if (has("BoxCollider2D") || has("CircleCollider2D")) return K::Collider;
            if (has("Script")) return K::Script;
            return hasChildren ? K::Group : K::Empty;
        }

        // The icon and the name of a row, drawn over an (empty-labelled) tree node or selectable.
        void DrawEntityLabel(flecs::entity e, bool hasChildren, bool inactive, bool showCount, int childCount, float labelX) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
            const float fh = ImGui::GetFontSize(), s = fh * 1.05f;
            const float x = r0.x + labelX, mid = (r0.y + r1.y) * 0.5f;
            const PanelIcons::EntityKind kind = KindOfEntity(e, hasChildren);
            PanelIcons::Entity(dl, ImVec2(x, mid - s * 0.5f), s, kind, inactive, true);
            const ImU32 text = ImGui::GetColorU32(inactive ? ImGuiCol_TextDisabled : ImGuiCol_Text);
            const char* name = DisplayName(e);
            dl->AddText(ImVec2(x + s + 6.0f, mid - fh * 0.5f), text, name);
            if (showCount && childCount > 0) {
                const float nx = x + s + 6.0f + ImGui::CalcTextSize(name).x + 8.0f;
                char n[24]; std::snprintf(n, sizeof(n), "%d", childCount);
                dl->AddText(ImVec2(nx, mid - fh * 0.5f), IM_COL32(120, 126, 140, 255), n);
            }
        }

        void DrawHierarchyNode(EditorContext& ctx, flecs::entity e, std::function<void()>& deferred, const std::string& filter) {
            Scene& scene = *ctx.scene;
            const Guid guid = scene.GetGuid(e);
            const std::vector<flecs::entity> children = scene.Children(e);

            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DrawLinesFull;
            if (std::strcmp(DisplayName(e), "Level Preview") != 0) flags |= ImGuiTreeNodeFlags_DefaultOpen;   // hundreds of tiles stay folded
            if (children.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
            if (ctx.IsSelected(guid)) flags |= ImGuiTreeNodeFlags_Selected;
            g_hier.order.push_back(guid);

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
                const bool inactive = !ComponentToggle::IsObjectActive(e);
                open = ImGui::TreeNodeEx("##node", flags);
                DrawEntityLabel(e, !children.empty(), inactive, !open, static_cast<int>(children.size()), ImGui::GetTreeNodeToLabelSpacing());
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !ImGui::IsMouseDown(0))
                    ImGui::SetTooltip("%s", PanelIcons::NameOf(KindOfEntity(e, !children.empty())));

                const bool leftClick = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                if (leftClick || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    const ImGuiIO& io = ImGui::GetIO();
                    if (leftClick && (io.KeyCtrl || io.KeySuper)) ctx.ToggleSelect(guid);         // Ctrl / Cmd: add or remove one
                    else if (leftClick && io.KeyShift && ctx.selected.IsValid()) {                // Shift: everything between the last pick and this row
                        const auto& o = g_hier.order;
                        const auto a = std::find(o.begin(), o.end(), ctx.selected), b = std::find(o.begin(), o.end(), guid);
                        if (a != o.end() && b != o.end()) {
                            std::vector<Guid> range(std::min(a, b), std::max(a, b) + 1);
                            ctx.SetSelection(range);
                            ctx.selected = guid; ctx.multiPrimary = guid;                          // clicked row is the primary
                        } else ctx.selected = guid;
                    }
                    else if (!ctx.IsSelected(guid)) ctx.selected = guid;                          // right-click on a selected row keeps the group
                    else if (leftClick) ctx.selected = guid;
                }
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && ctx.Editing()) BeginRename(e, guid);

                if (ImGui::BeginPopupContextItem("node_menu")) {
                    if (ctx.Editing() && ImGui::BeginMenu("Create Child")) {
                        DrawCreateMenu(ctx, deferred, guid);
                        ImGui::EndMenu();
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Rename", "F2", false, ctx.Editing())) BeginRename(e, guid);
                    if (ImGui::MenuItem("Copy", "Ctrl+C", false, true)) CopySelected(ctx);
                    if (ImGui::MenuItem("Paste", "Ctrl+V", false, ctx.Editing() && CanPaste())) deferred = [&ctx] { PasteClipboard(ctx); };
                    if (ImGui::MenuItem("Save as Prefab", nullptr, false, ctx.Editing() && ctx.assets != nullptr))
                        deferred = [&ctx, guid] { SaveAsPrefab(ctx, guid); };
                    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, ctx.Editing())) deferred = [&ctx] { DuplicateSelected(ctx); };
                    ImGui::Separator();
                    if (ImGui::MenuItem("Delete", "Del", false, ctx.Editing())) {
                        deferred = [&ctx] { DeleteSelected(ctx); };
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
                AcceptUiDrop(ctx, deferred, guid);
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
                if (ImGui::Selectable("##hit", ctx.IsSelected(guid), 0, ImVec2(0, ImGui::GetFontSize() * 1.45f))) {
                    const ImGuiIO& io = ImGui::GetIO();
                    if (io.KeyCtrl || io.KeySuper) ctx.ToggleSelect(guid); else ctx.selected = guid;
                }
                DrawEntityLabel(e, !scene.Children(e).empty(), !ComponentToggle::IsObjectActive(e), false, 0, 4.0f);
                ImGui::PopID();
            }
        }

    } // namespace

    namespace {
        flecs::entity CopyEntityRec(Scene& scene, flecs::entity src, flecs::entity parent, int depth, const char* suffix) {
            if (depth > 32) return flecs::entity{};
            const Name* n = src.try_get<Name>();
            flecs::entity dst = scene.CreateEntity((n ? n->value : std::string()) + suffix, parent);
            for (const ComponentInfo& info : ComponentRegistry::Get().All()) {
                if (info.name == "Identity" || info.name == "Name" || info.name == "WorldTransform") continue;
                if (!info.has(src)) continue;
                nlohmann::json j;
                if (info.toJson(src, j)) info.fromJson(dst, j);
            }
            for (flecs::entity child : scene.Children(src)) CopyEntityRec(scene, child, dst, depth + 1, "");
            return dst;
        }
    }

    // The selected objects without any whose parent is selected too (acting on the parent already covers them).
    std::vector<Guid> SelectedTopLevel(EditorContext& ctx) {
        std::vector<Guid> out;
        if (!ctx.scene) return out;
        const std::vector<Guid> all = ctx.Selection();
        for (const Guid& g : all) {
            flecs::entity e = ctx.scene->FindByGuid(g);
            if (!e.id()) continue;
            bool covered = false;
            for (flecs::entity p = e.parent(); p.id() && !covered; p = p.parent())
                covered = std::find(all.begin(), all.end(), ctx.scene->GetGuid(p)) != all.end();
            if (!covered) out.push_back(g);
        }
        return out;
    }

    bool DuplicateSelected(EditorContext& ctx) {
        if (!ctx.scene || !ctx.Editing()) return false;
        const std::vector<Guid> sources = SelectedTopLevel(ctx);
        if (sources.empty()) return false;
        std::vector<Guid> created;
        const bool done = ctx.Structural("Duplicate Entity", [&] {
            for (const Guid& g : sources) {
                flecs::entity s2 = ctx.scene->FindByGuid(g);
                if (!s2.id()) continue;
                const flecs::entity parent = s2.parent();
                flecs::entity copy = CopyEntityRec(*ctx.scene, s2, parent.id() ? parent : flecs::entity{}, 0, " (1)");
                if (copy.id()) created.push_back(ctx.scene->GetGuid(copy));
            }
        });
        if (!created.empty()) ctx.SetSelection(created);
        return done;
    }

    bool SaveAsPrefab(EditorContext& ctx, const Guid& entity) {
        if (!ctx.scene || !ctx.assets) return false;
        flecs::entity e = ctx.scene->FindByGuid(entity);
        if (!e.id()) return false;
        std::string name = DisplayName(e);
        for (char& c : name) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ' ')) c = '_';
        if (name.empty() || name == "(unnamed)") name = "Prefab";
        const std::filesystem::path folder = ctx.assets->Root() / "Prefabs";
        std::error_code ec;
        std::filesystem::path file = folder / (name + ".prefab");
        for (int n = 2; std::filesystem::exists(file, ec); ++n) file = folder / (name + " " + std::to_string(n) + ".prefab");
        if (!Prefab::Save(*ctx.scene, e, file)) return false;
        ctx.assets->Poll();
        return true;
    }

    bool InstantiatePrefabAsset(EditorContext& ctx, const std::filesystem::path& rel, float x, float y, bool place) {
        if (!ctx.scene || !ctx.assets) return false;
        const std::filesystem::path file = ctx.assets->Root() / rel;
        Guid created;
        const bool done = ctx.Structural("Instantiate Prefab", [&] {
            std::optional<Vec2> at;
            if (place) at = Vec2(x, y);
            flecs::entity e = Prefab::InstantiateFile(*ctx.scene, file, flecs::entity{}, at);
            if (e.id()) created = ctx.scene->GetGuid(e);
        });
        if (created.IsValid()) ctx.selected = created;
        return done;
    }

    bool CopySelected(EditorContext& ctx) {
        if (!ctx.scene) return false;
        const std::vector<Guid> sources = SelectedTopLevel(ctx);
        if (sources.empty()) return false;
        nlohmann::json clip = Prefab::ToJson(*ctx.scene, ctx.scene->FindByGuid(sources.front()));
        if (sources.size() > 1) {   // several objects: "all" holds one prefab document per object
            nlohmann::json all = nlohmann::json::array();
            for (const Guid& g : sources) all.push_back(Prefab::ToJson(*ctx.scene, ctx.scene->FindByGuid(g)));
            clip["all"] = all;
        }
        ImGui::SetClipboardText(clip.dump().c_str());
        return true;
    }

    namespace {
        nlohmann::json ClipboardPrefab() {
            const char* text = ImGui::GetClipboardText();
            if (!text || text[0] != '{') return nlohmann::json();
            nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
            return (j.is_object() && j.contains("sagePrefab") && j.contains("root")) ? j : nlohmann::json();
        }
    }

    bool CanPaste() { return !ClipboardPrefab().is_null(); }

    bool PasteClipboard(EditorContext& ctx, bool place, float x, float y) {
        if (!ctx.scene || !ctx.Editing()) return false;
        const nlohmann::json j = ClipboardPrefab();
        if (j.is_null()) return false;
        std::vector<nlohmann::json> docs;
        if (j.contains("all") && j["all"].is_array()) for (const auto& d : j["all"]) docs.push_back(d);
        else docs.push_back(j);
        std::vector<Guid> created;
        const bool done = ctx.Structural("Paste Entity", [&] {
            std::vector<flecs::entity> made;
            for (const auto& d : docs) {
                flecs::entity e = Prefab::Instantiate(*ctx.scene, d, flecs::entity{}, std::nullopt);
                if (e.id()) made.push_back(e);
            }
            if (place && !made.empty()) {   // the group keeps its shape; its first object lands on the pointer
                const Transform* t0 = made.front().try_get<Transform>();
                const Vec2 delta = t0 ? Vec2(x - t0->position.x, y - t0->position.y) : Vec2(0, 0);
                for (flecs::entity e : made)
                    if (const Transform* t = e.try_get<Transform>()) {
                        Transform next = *t;
                        next.position.x += delta.x; next.position.y += delta.y;
                        e.set<Transform>(next);
                    }
            }
            for (flecs::entity e : made) created.push_back(ctx.scene->GetGuid(e));
        });
        if (!created.empty()) ctx.SetSelection(created);
        return done;
    }

    bool DeleteSelected(EditorContext& ctx) {
        if (!ctx.scene || !ctx.Editing()) return false;
        const std::vector<Guid> doomed = SelectedTopLevel(ctx);
        if (doomed.empty()) return false;
        ctx.Structural(doomed.size() > 1 ? "Delete Entities" : "Delete Entity", [&] {
            for (const Guid& g : doomed) {
                flecs::entity e = ctx.scene->FindByGuid(g);
                if (e.id()) ctx.scene->DestroyEntity(e);
            }
        });
        ctx.selected = Guid{};
        return true;
    }

    void DrawHierarchyPanel(EditorContext& ctx) {
        if (!ctx.scene) return;
        std::function<void()> deferred;   // structural changes run after the tree is drawn (the tree holds entity handles)

        const bool editing = ctx.Editing();
        const bool hasSelection = ctx.scene->FindByGuid(ctx.selected).id() != 0;

        // Top bar: a "+" that opens the create menu (new objects go under the selection), then the search box.
        if (!editing) ImGui::BeginDisabled();
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        if (ImGui::Button("+ v")) ImGui::OpenPopup("hierarchy_plus");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Create a new object\n(inside the selected one, if any)");
        ImGui::PopStyleVar();
        if (ImGui::BeginPopup("hierarchy_plus")) {
            DrawCreateMenu(ctx, deferred, hasSelection ? ctx.selected : Guid{});
            ImGui::EndPopup();
        }
        if (!editing) ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        ImGui::InputTextWithHint("##filter", "Search objects", g_hier.filter, sizeof(g_hier.filter));
        ImGui::PopStyleVar();
        if (ctx.Selection().size() > 1) ImGui::TextDisabled("%zu selected", ctx.Selection().size());
        ImGui::Spacing();

        if (ImGui::BeginChild("tree", ImVec2(0, 0), ImGuiChildFlags_None)) {
            const std::string filter = Lower(g_hier.filter);
            g_hier.order.clear();
            if (!filter.empty()) {
                DrawFilteredList(ctx, filter);
            }
            else {
                // Drop target that turns an entity back into a root.
                if (editing) {
                    const std::string sceneTitle = ctx.sceneName ? ctx.sceneName() : std::string("Scene");
                    ImGui::Selectable("##sceneroot", false, ImGuiSelectableFlags_None, ImVec2(0, ImGui::GetFontSize() * 1.35f));
                    {   // the scene itself: a small "stack" icon and its name, the objects hang under it
                        ImDrawList* dl = ImGui::GetWindowDrawList();
                        const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
                        const float fh = ImGui::GetFontSize(), mid = (r0.y + r1.y) * 0.5f, x = r0.x + 4.0f;
                        const ImU32 c = IM_COL32(200, 205, 220, 255);
                        dl->AddRect(ImVec2(x + 3, mid - fh * 0.5f), ImVec2(x + fh, mid + fh * 0.35f), c, 2.0f, 0, 1.4f);
                        dl->AddRect(ImVec2(x, mid - fh * 0.3f), ImVec2(x + fh * 0.8f, mid + fh * 0.5f), c, 2.0f, 0, 1.4f);
                        dl->AddText(ImVec2(x + fh + 8.0f, mid - fh * 0.5f), IM_COL32(235, 238, 248, 255), sceneTitle.c_str());
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The scene. Drop an object here to take it out of its parent.");
                    }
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
                    AcceptUiDrop(ctx, deferred, Guid{});
                }
                ImGui::Indent(ImGui::GetFontSize() * 0.6f);
                for (flecs::entity root : ctx.scene->Roots()) DrawHierarchyNode(ctx, root, deferred, filter);
                ImGui::Unindent(ImGui::GetFontSize() * 0.6f);
                if (editing) {   // empty space under the list also takes a dropped UI screen
                    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, std::max(ImGui::GetFontSize() * 3.0f, ImGui::GetContentRegionAvail().y)));
                    AcceptUiDrop(ctx, deferred, Guid{});
                }
            }

            // Right-click on empty space: create something at the scene root.
            if (editing && ImGui::BeginPopupContextWindow("hierarchy_bg", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
                DrawCreateMenu(ctx, deferred, Guid{});
                ImGui::EndPopup();
            }

            // Keyboard: F2 renames, Delete deletes (only while this panel is focused and nothing is being typed)
            if (editing && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && hasSelection) {
                if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) BeginRename(ctx.scene->FindByGuid(ctx.selected), ctx.selected);
                if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) deferred = [&ctx] { DuplicateSelected(ctx); };
                if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) CopySelected(ctx);
                if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) deferred = [&ctx] { PasteClipboard(ctx); };
                if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ctx.selected = Guid{};
                if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) {
                    std::vector<Guid> all;
                    for (flecs::entity e : ctx.scene->AllEntities()) all.push_back(ctx.scene->GetGuid(e));
                    ctx.SetSelection(all);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                    deferred = [&ctx] { DeleteSelected(ctx); };
                }
            }
        }
        ImGui::EndChild();

        if (deferred) deferred();
    }

    // ============================================================================
    //  Inspector
    // ============================================================================
    namespace {

        // ---- Component headers: flat grey bars, a small coloured icon, a gear menu --------------------------------
        ImU32 Grey(float v, float a = 1.0f) { return ImGui::ColorConvertFloat4ToU32(ImVec4(v, v, v, a)); }

        void IconTile(ImDrawList* dl, ImVec2 p, float size, ImU32 color, const char* letters) {
            dl->AddRectFilled(p, ImVec2(p.x + size, p.y + size), color, 3.0f);
            const ImVec2 ts = ImGui::CalcTextSize(letters);
            dl->AddText(ImVec2(p.x + (size - ts.x) * 0.5f, p.y + (size - ts.y) * 0.5f), IM_COL32(255, 255, 255, 235), letters);
        }

        struct IconStyle { ImU32 color; const char* letters; };
        IconStyle ComponentIcon(const std::string& name) {
            if (name == "Transform") return { IM_COL32(70, 130, 200, 255), "T" };
            if (name == "Sprite") return { IM_COL32(210, 130, 50, 255), "S" };
            if (name == "RigidBody2D") return { IM_COL32(80, 160, 90, 255), "R" };
            if (name == "BoxCollider2D") return { IM_COL32(60, 160, 160, 255), "C" };
            if (name == "Script") return { IM_COL32(120, 100, 200, 255), "#" };
            if (name == "CircleCollider2D") return { IM_COL32(60, 160, 160, 255), "O" };
            if (name == "SpriteAnimator") return { IM_COL32(210, 130, 50, 255), "A" };
            if (name == "Mover") return { IM_COL32(190, 90, 140, 255), "M" };
            if (name == "Follow") return { IM_COL32(190, 90, 140, 255), "F" };
            if (name == "AudioSource") return { IM_COL32(70, 150, 200, 255), "S" };
            if (name == "Lifetime") return { IM_COL32(170, 80, 80, 255), "L" };
            return { IM_COL32(110, 110, 110, 255), "?" };
        }

        // A collapsible section bar. Open or closed is remembered per id. `removeRequested` (optional) adds the gear
        // menu; `canRemove` greys its "Remove Component" item.
        bool SectionHeader(const char* id, const std::string& title, IconStyle icon, bool defaultOpen,
                           bool* removeRequested = nullptr, bool canRemove = true, bool* enabled = nullptr, bool* enabledChanged = nullptr) {
            ImGuiStorage* storage = ImGui::GetStateStorage();
            const ImGuiID sid = ImGui::GetID(id);
            bool open = storage->GetBool(sid, defaultOpen);

            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float h = ImGui::GetFrameHeight() + 6.0f;
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x;

            // The bar is not a button: the checkbox and the gear are real widgets on top of it, and a button underneath would
            // take their clicks. It only reserves the space; a click on the bare bar is detected by hand at the end.
            ImGui::Dummy(ImVec2(w, h));
            const bool overBar = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(p, ImVec2(p.x + w, p.y + h));
            const bool hovered = overBar;
            const bool pressedOnBar = overBar && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            bool onControl = false;   // the pointer is over the checkbox or the gear

            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), hovered ? Grey(0.30f) : Grey(0.25f));
            dl->AddLine(p, ImVec2(p.x + w, p.y), Grey(0.34f));
            dl->AddLine(ImVec2(p.x, p.y + h - 1), ImVec2(p.x + w, p.y + h - 1), Grey(0.12f));

            const float cy = p.y + h * 0.5f;   // the fold arrow
            const ImU32 arrow = Grey(0.75f);
            if (open) dl->AddTriangleFilled(ImVec2(p.x + 7, cy - 3), ImVec2(p.x + 15, cy - 3), ImVec2(p.x + 11, cy + 3), arrow);
            else      dl->AddTriangleFilled(ImVec2(p.x + 8, cy - 4), ImVec2(p.x + 8, cy + 4), ImVec2(p.x + 14, cy), arrow);

            const float tile = h - 10.0f;
            IconTile(dl, ImVec2(p.x + 22, cy - tile * 0.5f), tile, icon.color, icon.letters);
            float textX = p.x + 22 + tile + 8;
            if (enabled) {   // the on / off checkbox
                const float box = ImGui::GetFrameHeight() - 4.0f;
                ImGui::SetCursorScreenPos(ImVec2(textX - 2.0f, cy - ImGui::GetFrameHeight() * 0.5f));
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f, 2.0f));
                const std::string cid = std::string("##enabled") + id;
                if (ImGui::Checkbox(cid.c_str(), enabled) && enabledChanged) *enabledChanged = true;
                onControl |= ImGui::IsItemHovered();
                ImGui::PopStyleVar();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", *enabled ? "On: click to switch this component off" : "Off: click to switch this component on");
                textX += box + 10.0f;
            }
            dl->AddText(ImVec2(textX, cy - ImGui::GetFontSize() * 0.5f), (enabled && !*enabled) ? Grey(0.50f) : Grey(0.92f), title.c_str());

            if (removeRequested) {   // the gear: three little sliders
                const ImVec2 gp(p.x + w - h, p.y);
                ImGui::SetCursorScreenPos(gp);
                const std::string gid = std::string("##gear") + id;
                ImGui::InvisibleButton(gid.c_str(), ImVec2(h, h));
                onControl |= ImGui::IsItemHovered();
                const ImU32 gcol = ImGui::IsItemHovered() ? Grey(1.0f) : Grey(0.70f);
                for (int i = 0; i < 3; ++i) {
                    const float ly = p.y + h * 0.5f - 5.0f + i * 5.0f;
                    dl->AddLine(ImVec2(gp.x + h * 0.5f - 6, ly), ImVec2(gp.x + h * 0.5f + 6, ly), gcol, 1.5f);
                    dl->AddCircleFilled(ImVec2(gp.x + h * 0.5f + (i == 1 ? -2.5f : 2.5f), ly), 2.0f, gcol);
                }
                const std::string mid = std::string("##gearmenu") + id;
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) ImGui::OpenPopup(mid.c_str());
                if (ImGui::BeginPopup(mid.c_str())) {
                    if (ImGui::MenuItem("Remove Component", nullptr, false, canRemove)) *removeRequested = true;
                    ImGui::EndPopup();
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
                ImGui::Dummy(ImVec2(w, 0.0f));
            }
            if (!removeRequested) {
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
                ImGui::Dummy(ImVec2(w, 0.0f));
            }
            if (pressedOnBar && !onControl) { open = !open; storage->SetBool(sid, open); }
            if (open) ImGui::Dummy(ImVec2(0.0f, 2.0f));
            return open;
        }

        std::string HumanSize(std::uintmax_t bytes) {
            char buf[48];
            if (bytes < 1024) std::snprintf(buf, sizeof(buf), "%llu bytes", static_cast<unsigned long long>(bytes));
            else if (bytes < 1024 * 1024) std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
            else std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
            return buf;
        }

        std::string FileModified(const std::filesystem::path& file) {
            std::error_code ec;
            const auto ft = std::filesystem::last_write_time(file, ec);
            if (ec) return "?";
            const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                ft - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
            const std::time_t t = std::chrono::system_clock::to_time_t(sys);
            std::tm tmv{};
#ifdef _WIN32
            localtime_s(&tmv, &t);
#else
            localtime_r(&t, &tmv);
#endif
            char buf[64];
            std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tmv);
            return buf;
        }

        const char* FileKind(const std::string& ext) {
            if (ext == ".cs") return "C# script";
            if (ext == ".ui") return "UI screen";
            if (ext == ".prefab") return "Prefab";
            if (ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg") return "Sound";
            if (ext == ".ttf" || ext == ".otf") return "Font";
            if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga") return "Texture";
            if (ext == ".scene") return "Scene";
            if (ext == ".input") return "Input actions";
            if (ext == ".asset") return "Data asset";
            if (ext == ".json") return "JSON data";
            if (ext == ".meta") return "Asset metadata";
            if (ext == ".md" || ext == ".txt") return "Text";
            return "File";
        }

        void InfoRow(const char* label, const std::string& value) {
            ImGui::TextDisabled("%s", label);
            ImGui::SameLine(96.0f);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(value.c_str());
            ImGui::PopTextWrapPos();
        }

        // What the Inspector shows when a file (not an object) is selected in the Project or Scripting list.
    // The relative paths ("Enemies/Goblin.asset") of the data assets in Assets/ whose type is one of 'accepts'.
    static std::vector<std::string> DataAssetsOfTypes(const EditorContext& ctx, const nlohmann::json& accepts) {
        std::vector<std::string> found;
        if (!ctx.assets || !accepts.is_array()) return found;
        const std::filesystem::path root = ctx.assets->Root();
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec) || it->path().extension() != ".asset") continue;
            std::ifstream in(it->path(), std::ios::binary);
            const nlohmann::json doc = nlohmann::json::parse(in, nullptr, false);
            if (doc.is_discarded() || !doc.is_object()) continue;
            const std::string type = doc.value("type", std::string());
            for (const nlohmann::json& a : accepts)
                if (a.is_string() && a.get<std::string>() == type) { found.push_back(std::filesystem::relative(it->path(), root, ec).replace_extension().generic_string()); break; }
        }
        std::sort(found.begin(), found.end());
        return found;
    }

    // Editable rows for a described set of fields (script fields and data asset fields). 'values' holds the saved values by
    // name; a changed value is written into it and its name is returned in 'changedName'. Returns true if something changed.
    static bool DrawFieldRows(EditorContext& ctx, const nlohmann::json& described, nlohmann::json& values, std::string& changedName,
                              bool& gestureEnded) {
        bool anyChange = false;
        const float x0 = ImGui::GetCursorPosX();
        const float labelWidth = std::max(ImGui::GetContentRegionAvail().x * 0.38f, 70.0f);
        ImGui::Spacing();

        for (const nlohmann::json& field : described) {
            const std::string name = field.value("name", std::string());
            const std::string type = field.value("type", std::string());
            if (name.empty()) continue;
            nlohmann::json value = values.contains(name) ? values[name] : field["value"];

            // [Header("..")] / [Tooltip("..")] / [Range(a, b)] / [Min(a)] from the script's attributes (see Api/Data/Attributes.cs).
            const std::string header = field.value("header", std::string());
            const std::string tooltip = field.value("tooltip", std::string());
            const bool hasMin = field.contains("min") && field["min"].is_number();
            const bool hasMax = field.contains("max") && field["max"].is_number();
            const float minV = hasMin ? field["min"].get<float>() : 0.0f;
            const float maxV = hasMax ? field["max"].get<float>() : 0.0f;

            ImGui::PushID(name.c_str());
            if (!header.empty()) {
                ImGui::Spacing();
                ImGui::TextDisabled("%s", header.c_str());
                ImGui::Separator();
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(name.c_str());
            const bool labelHovered = ImGui::IsItemHovered();
            ImGui::SameLine(x0 + labelWidth);
            ImGui::SetNextItemWidth(-1.0f);

            bool changed = false;
            nlohmann::json next = value;
            if (type == "float" || type == "double") {
                float v = value.is_number() ? value.get<float>() : 0.0f;
                const bool edited = hasMin && hasMax ? ImGui::SliderFloat("##v", &v, minV, maxV)                  // [Range]
                                  : ImGui::DragFloat("##v", &v, 0.05f);                    // [Min] or free
                if (edited) { if (hasMin) v = std::max(v, minV); if (hasMax) v = std::min(v, maxV); next = v; changed = true; }
                if (ImGui::IsItemActive()) InfiniteDrag::Request();
            }
            else if (type == "int") {
                int v = value.is_number() ? value.get<int>() : 0;
                const bool edited = hasMin && hasMax ? ImGui::SliderInt("##v", &v, static_cast<int>(minV), static_cast<int>(maxV))
                                  : ImGui::DragInt("##v", &v, 0.1f);
                if (edited) { if (hasMin) v = std::max(v, static_cast<int>(minV)); if (hasMax) v = std::min(v, static_cast<int>(maxV)); next = v; changed = true; }
                if (ImGui::IsItemActive()) InfiniteDrag::Request();
            }
            else if (type == "bool") {
                bool v = value.is_boolean() && value.get<bool>();
                if (ImGui::Checkbox("##v", &v)) { next = v; changed = true; }
            }
            else if (type == "string" && field.contains("assetExt") && ctx.assets) {   // [AssetFile("UI", ".ui")]: pick a project file
                const std::string folder = field.value("assetFolder", std::string()), wantExt = Lower(field.value("assetExt", std::string()));
                const std::string current = value.is_string() ? value.get<std::string>() : std::string();
                std::vector<std::string> choices;
                for (const AssetInfo& a : ctx.assets->List()) {
                    if (Lower(a.path.extension().string()) != wantExt) continue;
                    std::string rel = a.path.generic_string();
                    if (!folder.empty()) { if (rel.compare(0, folder.size() + 1, folder + "/") != 0) continue; rel.erase(0, folder.size() + 1); }
                    rel.resize(rel.size() - a.path.extension().string().size());
                    choices.push_back(rel);
                }
                std::sort(choices.begin(), choices.end());
                const bool known = std::find(choices.begin(), choices.end(), current) != choices.end();
                const std::string shown = current.empty() ? "None" : (known ? current : current + " (missing)");
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##v", shown.c_str())) {
                    if (ImGui::Selectable("None", current.empty())) { next = std::string(); changed = true; }
                    for (const std::string& c : choices)
                        if (ImGui::Selectable(c.c_str(), c == current)) { next = c; changed = true; }
                    if (choices.empty()) ImGui::TextDisabled("No %s files yet. Make one in the UI Editor.", wantExt.c_str());
                    ImGui::EndCombo();
                }
            }
            else if (type == "string") {
                char buffer[512];
                std::snprintf(buffer, sizeof(buffer), "%s", value.is_string() ? value.get<std::string>().c_str() : "");
                if (ImGui::InputText("##v", buffer, sizeof(buffer))) { next = std::string(buffer); changed = true; }
            }
            else if (type == "vector2" || type == "vector3") {
                const int n = type == "vector2" ? 2 : 3;
                float v[3] = { 0, 0, 0 };
                if (value.is_array()) for (int i = 0; i < n && i < static_cast<int>(value.size()); ++i) v[i] = value[i].get<float>();
                if (ImGui::DragScalarN("##v", ImGuiDataType_Float, v, n, 0.05f)) {
                    next = nlohmann::json::array();
                    for (int i = 0; i < n; ++i) next.push_back(v[i]);
                    changed = true;
                }
                if (ImGui::IsItemActive()) InfiniteDrag::Request();
            }
            else if (type == "asset") {   // a reference to a data asset file
                std::string current = value.is_string() ? value.get<std::string>() : std::string();
                if (current.size() > 6 && current.compare(current.size() - 6, 6, ".asset") == 0) current.resize(current.size() - 6);   // older files
                const std::string shown = current.empty() ? "None" : std::filesystem::path(current).filename().string();
                if (ImGui::BeginCombo("##v", shown.c_str())) {
                    if (ImGui::Selectable("None", current.empty())) { next = std::string(); changed = true; }
                    for (const std::string& path : DataAssetsOfTypes(ctx, field.value("accepts", nlohmann::json::array()))) {
                        if (ImGui::Selectable(path.c_str(), path == current)) { next = path; changed = true; }
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::IsItemHovered() && !current.empty()) ImGui::SetTooltip("%s", current.c_str());
            }
            else {
                ImGui::TextDisabled("(%s)", type.c_str());
            }

            if (changed) { values[name] = next; changedName = name; anyChange = true; }
            if (ImGui::IsItemDeactivatedAfterEdit() || (changed && (type == "bool" || type == "asset"))) gestureEnded = true;
            if (!tooltip.empty() && (labelHovered || ImGui::IsItemHovered())) ImGui::SetTooltip("%s", tooltip.c_str());
            ImGui::PopID();
        }
        return anyChange;
    }

        // Renames Assets/<dir>/<old>.asset (and its .meta, which keeps the GUID) and fixes references to it. Returns the new path.
        std::filesystem::path RenameDataAsset(EditorContext& ctx, const std::filesystem::path& file, std::string newStem) {
            for (char& c : newStem) if (std::strchr("/\\:*?\"<>|", c)) c = '_';
            while (!newStem.empty() && (newStem.back() == ' ' || newStem.back() == '.')) newStem.pop_back();
            if (newStem.empty() || newStem == file.stem().string()) return file;
            const std::filesystem::path target = file.parent_path() / (newStem + ".asset");
            std::error_code ec;
            if (std::filesystem::exists(target, ec)) return file;   // never overwrite another asset
            std::filesystem::rename(file, target, ec);
            if (ec) return file;
            const std::filesystem::path meta = file.string() + ".meta";
            if (std::filesystem::exists(meta, ec)) std::filesystem::rename(meta, target.string() + ".meta", ec);
            if (ctx.assets) {
                auto key = [&](const std::filesystem::path& p) { return std::filesystem::relative(p, ctx.assets->Root(), ec).replace_extension().generic_string(); };
                if (ctx.assetRenamed) ctx.assetRenamed(key(file), key(target));
                ctx.assets->Poll();
                ctx.SelectFile(target, ctx.assets->GetGuid(std::filesystem::relative(target, ctx.assets->Root(), ec)));
            }
            return target;
        }

        // A data asset file: {"type": "EnemyStats", "fields": {...}}. The fields are edited here and written straight back.
        void DrawDataAssetFields(EditorContext& ctx, const std::filesystem::path& file) {
            std::ifstream in(file, std::ios::binary);
            nlohmann::json doc = nlohmann::json::parse(in, nullptr, false);
            in.close();
            if (doc.is_discarded() || !doc.is_object()) { ImGui::TextColored(ImVec4(1, 0.42f, 0.38f, 1), "This file is not valid JSON."); return; }
            const std::string type = doc.value("type", std::string());
            nlohmann::json described = ctx.describeScript ? nlohmann::json::parse(ctx.describeScript(type), nullptr, false) : nlohmann::json();
            if (!described.is_array()) {
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.4f, 1.0f), "No script defines a data asset class named '%s'.", type.c_str());
                ImGui::TextDisabled("Write 'public sealed class %s : DataAsset { ... }' and build the scripts.", type.c_str());
                return;
            }
            if (!SectionHeader("##fi_fields", type, { IM_COL32(60, 160, 120, 255), "D" }, true)) return;
            ImGui::Indent(8.0f);
            {   // the file name: rename here, or just edit a field called Title / Name and the file follows
                char nameBuffer[128];
                std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", file.stem().string().c_str());
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted("File name");
                ImGui::SameLine(ImGui::GetCursorPosX() + 0.0f + std::max(ImGui::GetContentRegionAvail().x * 0.38f, 70.0f));
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputText("##assetfile", nameBuffer, sizeof(nameBuffer), ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) {
                    RenameDataAsset(ctx, file, nameBuffer);
                    ImGui::Unindent(8.0f);
                    return;
                }
            }
            nlohmann::json values = doc.contains("fields") && doc["fields"].is_object() ? doc["fields"] : nlohmann::json::object();
            std::string changedName;
            bool gestureEnded = false;
            static std::string s_lastFile, s_lastField;   // the field being typed in, so the rename waits for the edit to end
            if (DrawFieldRows(ctx, described, values, changedName, gestureEnded)) {
                doc["fields"] = values;
                std::ofstream out(file, std::ios::binary | std::ios::trunc);
                out << doc.dump(2) << '\n';
                s_lastFile = file.string();
                s_lastField = changedName;
            }
            if (gestureEnded && s_lastFile == file.string() && (s_lastField == "Title" || s_lastField == "Name")) {
                const std::string title = values.value(s_lastField, std::string());
                s_lastFile.clear();
                if (!title.empty()) RenameDataAsset(ctx, file, title);   // the asset file takes its Title / Name
            }
            ImGui::Unindent(8.0f);
            ImGui::Spacing();
        }

        // A .ui file: what the screen is for, how to open it, how to put it in the game, and what it holds.
        void DrawUiScreenInspector(EditorContext& ctx, const std::filesystem::path& file) {
            const std::string screen = file.stem().string();
            const float w = ImGui::GetContentRegionAvail().x - 16.0f;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("A UI screen is drawn in the game only when a UI Canvas object in the Hierarchy points at it.");
            ImGui::PopTextWrapPos();
            ImGui::Spacing();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
            if (ImGui::Button("Open in UI Editor", ImVec2(w, 0.0f)) && ctx.openUi) ctx.openUi(screen);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
            if (!ctx.Editing()) ImGui::BeginDisabled();
            if (ImGui::Button("Add to scene", ImVec2(w, 0.0f)) && ctx.scene) {
                ctx.Structural("Create UI Canvas", [&] {
                    flecs::entity e = ctx.scene->CreateEntity(screen.c_str(), flecs::entity{});
                    if (const ComponentInfo* info = ComponentRegistry::Get().Find("Script"))
                        info->fromJson(e, nlohmann::json{ { "className", "UICanvas" }, { "fields", nlohmann::json{ { "Canvas", screen } }.dump() } });
                    ctx.selected = ctx.scene->GetGuid(e);
                });
            }
            if (!ctx.Editing()) ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Makes a UI Canvas object in the Hierarchy that shows this screen.\nYou can also drag the file onto the Hierarchy.");
            ImGui::Spacing();

            if (SectionHeader("##fi_uiuse", "Used by", { PanelIcons::ColorOf(PanelIcons::FileKind::Ui), "U" }, true)) {
                ImGui::Indent(8.0f);
                bool any = false;
                if (ctx.scene) {
                    for (flecs::entity e : ctx.scene->AllEntities()) {
                        const Script* sc = e.try_get<Script>();
                        if (!sc || sc->className != "UICanvas") continue;
                        const nlohmann::json f = nlohmann::json::parse(sc->fields.empty() ? "{}" : sc->fields, nullptr, false);
                        if (!f.is_object() || !f.contains("Canvas") || !f["Canvas"].is_string() || f["Canvas"].get<std::string>() != screen) continue;
                        any = true;
                        const Guid g = ctx.scene->GetGuid(e);
                        ImGui::PushID(static_cast<int>(std::hash<Guid>{}(g) & 0x7fffffff));
                        if (ImGui::Selectable(DisplayName(e))) ctx.selected = g;
                        ImGui::PopID();
                    }
                }
                if (!any) { ImGui::PushTextWrapPos(0.0f); ImGui::TextDisabled("No object in this scene shows it yet. Click Add to scene, or drag this file onto the Hierarchy."); ImGui::PopTextWrapPos(); }
                ImGui::Unindent(8.0f);
                ImGui::Spacing();
            }

            std::ifstream in(file, std::ios::binary);
            const nlohmann::json doc = nlohmann::json::parse(in, nullptr, false);
            if (doc.is_object() && doc.contains("widgets") && doc["widgets"].is_array() &&
                SectionHeader("##fi_uicontents", "Contains", { PanelIcons::ColorOf(PanelIcons::FileKind::Ui), "=" }, true)) {
                ImGui::Indent(8.0f);
                int total = 0;
                std::function<void(const nlohmann::json&, int)> walk = [&](const nlohmann::json& list, int depth) {
                    for (const nlohmann::json& w2 : list) {
                        if (!w2.is_object() || total > 60) continue;
                        ++total;
                        std::string label = w2.value("type", "Widget");
                        if (w2.contains("props") && w2["props"].is_object()) {
                            const nlohmann::json& pr = w2["props"];
                            if (pr.contains("Text") && pr["Text"].is_string()) label += "  \"" + pr["Text"].get<std::string>() + "\"";
                            else if (pr.contains("Name") && pr["Name"].is_string()) label += "  " + pr["Name"].get<std::string>();
                        }
                        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + depth * 14.0f);
                        ImGui::TextUnformatted(label.c_str());
                        if (w2.contains("children") && w2["children"].is_array()) walk(w2["children"], depth + 1);
                    }
                };
                walk(doc["widgets"], 0);
                if (total == 0) ImGui::TextDisabled("Empty screen. Open it in the UI Editor to add widgets.");
                if (total > 60) ImGui::TextDisabled("...");
                ImGui::Unindent(8.0f);
                ImGui::Spacing();
            }
        }

        void DrawFileInspector(EditorContext& ctx) {
            const std::filesystem::path file = ctx.selectedFile;
            std::error_code ec;
            if (!std::filesystem::exists(file, ec)) {
                ImGui::TextDisabled("%s no longer exists.", file.filename().string().c_str());
                return;
            }
            const std::string ext = Lower(file.extension().string());

            // Header: the picture itself for an image, otherwise the same icon the Project panel uses; then the name and kind.
            const PanelIcons::FileKind pkind = PanelIcons::KindOf(ext);
            const bool isImage = pkind == PanelIcons::FileKind::Image;
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float tile = 48.0f;
                ThumbnailCache::Thumb thumb;
                if (isImage && ctx.thumbs) thumb = ctx.thumbs->Get(file);
                dl->AddRectFilled(p, ImVec2(p.x + tile, p.y + tile), IM_COL32(30, 32, 40, 255), 6.0f);
                if (thumb.id != 0) {
                    const float k = (tile - 8.0f) / static_cast<float>(std::max(thumb.w, thumb.h));
                    const float dw = std::max(2.0f, thumb.w * k), dh = std::max(2.0f, thumb.h * k);
                    const ImVec2 a(p.x + (tile - dw) * 0.5f, p.y + (tile - dh) * 0.5f);
                    dl->AddImage(ImTextureRef(thumb.id), a, ImVec2(a.x + dw, a.y + dh));
                } else {
                    const float s2 = tile * 0.72f;
                    PanelIcons::File(dl, ImVec2(p.x + (tile - s2) * 0.5f, p.y + (tile - s2) * 0.5f), s2, pkind);
                }
                dl->AddText(ImVec2(p.x + tile + 12, p.y + 6), Grey(0.95f), file.filename().string().c_str());
                dl->AddText(ImVec2(p.x + tile + 12, p.y + 6 + ImGui::GetFontSize() + 4), Grey(0.60f), FileKind(ext));
                ImGui::Dummy(ImVec2(0.0f, tile + 8.0f));
            }

            const bool infoOpen = SectionHeader("##fi_info", "Info", { IM_COL32(100, 100, 100, 255), "i" }, true);
            if (infoOpen) ImGui::Indent(8.0f);
            if (infoOpen) {
                InfoRow("Type", FileKind(ext));
                std::string shown = file.generic_string();
                if (ctx.assets) {
                    const auto rel = std::filesystem::relative(file, ctx.assets->Root(), ec);
                    if (!ec && !rel.empty() && *rel.begin() != "..") shown = "Assets/" + rel.generic_string();
                }
                if (shown == file.generic_string() && !ctx.scriptsDir.empty()) {
                    const auto rel = std::filesystem::relative(file, ctx.scriptsDir.parent_path().parent_path(), ec);
                    if (!ec && !rel.empty() && *rel.begin() != "..") shown = rel.generic_string();
                }
                InfoRow("Path", shown);
                InfoRow("Size", HumanSize(std::filesystem::file_size(file, ec)));
                InfoRow("Modified", FileModified(file));
                if (ctx.selectedFileGuid.IsValid()) InfoRow("GUID", ctx.selectedFileGuid.ToString());
                if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga") {
                    int w = 0, h = 0, channels = 0;
                    if (stbi_info(file.string().c_str(), &w, &h, &channels)) InfoRow("Size (px)", std::to_string(w) + " x " + std::to_string(h));
                }
                if (ext == ".cs") InfoRow("Class", file.stem().string());
                ImGui::Unindent(8.0f);
                ImGui::Spacing();
            }

            if (isImage && ctx.thumbs) {   // a bigger look at the picture
                const ThumbnailCache::Thumb t = ctx.thumbs->Get(file);
                if (t.id != 0 && SectionHeader("##fi_image", "Preview", { PanelIcons::ColorOf(pkind), "P" }, true)) {
                    const float room = std::min(ImGui::GetContentRegionAvail().x - 16.0f, 220.0f);
                    const float k = std::min(room / static_cast<float>(t.w), room / static_cast<float>(t.h));
                    const float w = std::max(8.0f, t.w * k), h = std::max(8.0f, t.h * k);
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(30, 32, 40, 255));
                    ImGui::Image(ImTextureRef(t.id), ImVec2(w, h));
                    ImGui::Spacing();
                }
            }

            if (ext == ".ui") DrawUiScreenInspector(ctx, file);

            if (ext == ".asset") DrawDataAssetFields(ctx, file);

            if (ext == ".cs") {
                const std::string cls = file.stem().string();
                if (ctx.openFile) {
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
                    if (ImGui::Button("Open in Scripting", ImVec2(ImGui::GetContentRegionAvail().x - 8.0f, 0.0f))) ctx.openFile(file);
                    ImGui::Spacing();
                }

                if (SectionHeader("##fi_attached", "Attached to", { IM_COL32(120, 100, 200, 255), "#" }, true)) {
                    ImGui::Indent(8.0f);
                    bool any = false;
                    if (ctx.scene) {
                        for (flecs::entity e : ctx.scene->AllEntities()) {
                            const Script* sc = e.try_get<Script>();
                            if (!sc || sc->className != cls) continue;
                            any = true;
                            const Guid g = ctx.scene->GetGuid(e);
                            ImGui::PushID(static_cast<int>(std::hash<Guid>{}(g) & 0x7fffffff));
                            if (ImGui::Selectable(DisplayName(e))) ctx.selected = g;   // jump to the object
                            ImGui::PopID();
                        }
                    }
                    if (!any) ImGui::TextDisabled("No object runs this script yet.");
                    ImGui::Unindent(8.0f);
                    ImGui::Spacing();
                }
            }
            else if (ext == ".scene" && ctx.openScene && ctx.assets) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
                if (ImGui::Button("Open scene", ImVec2(ImGui::GetContentRegionAvail().x - 8.0f, 0.0f))) {
                    const auto rel = std::filesystem::relative(file, ctx.assets->Root(), ec);
                    if (!ec) ctx.openScene(rel);
                }
                ImGui::Spacing();
            }

            // A short look at text files.
            const bool textual = ext == ".cs" || ext == ".json" || ext == ".txt" || ext == ".md" || ext == ".input" ||
                                 ext == ".meta" || ext == ".scene" || ext == ".slang" || ext == ".hlsl" || ext == ".glsl";
            if (textual) {
                std::ifstream in(file, std::ios::binary);
                std::string text(8192, '\0');
                in.read(text.data(), static_cast<std::streamsize>(text.size()));
                text.resize(static_cast<size_t>(in.gcount()));
                if (text.find('\0') == std::string::npos &&
                    SectionHeader("##fi_preview", "Preview", { IM_COL32(100, 100, 100, 255), "A" }, true)) {
                    int lines = 0;
                    size_t cut = text.size();
                    for (size_t i = 0; i < text.size(); ++i) if (text[i] == '\n' && ++lines >= 40) { cut = i; break; }
                    text.resize(cut);
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, Grey(0.14f));
                    ImGui::BeginChild("##filepreview", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
                    ImGui::SetCursorPos(ImVec2(6.0f, 4.0f));
                    ImGui::TextUnformatted(text.c_str());
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                }
            }
        }

    } // namespace

        // The script's public fields as rows. Values are saved on the Script component as a JSON object, so they come back with
    // the object and are applied before the script's Start.
    static void DrawScriptFields(EditorContext& ctx, flecs::entity e, const ComponentInfo& info, const std::string& scriptClass) {
        const nlohmann::json described = nlohmann::json::parse(ctx.describeScript(scriptClass), nullptr, false);
        if (!described.is_array() || described.empty()) return;

        const Script* sc = e.try_get<Script>();
        nlohmann::json values = sc ? nlohmann::json::parse(sc->fields.empty() ? "{}" : sc->fields, nullptr, false) : nlohmann::json::object();
        if (!values.is_object()) values = nlohmann::json::object();

        const nlohmann::json before = ComponentJson(info, e);
        std::string changedName;
        bool gestureEnded = false;
        if (DrawFieldRows(ctx, described, values, changedName, gestureEnded)) {
            nlohmann::json after = before;
            after["fields"] = values.dump();
            ctx.SetComponent(ctx.selected, info.name, before, after, "Edit " + changedName);
        }
        if (gestureEnded) EndEditorGesture();
    }

    // A box for typing a script name. Enter picks the script of that name, or creates it when there is none yet.
    // Returns the class name to use, or an empty string while nothing was chosen.
    static std::string ScriptNameBox(EditorContext& ctx, const std::vector<std::string>& names, std::string& filter) {
        static char buf[64] = {};
        static std::string error;
        if (ImGui::IsWindowAppearing()) { buf[0] = 0; error.clear(); ImGui::SetKeyboardFocusHere(); }
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool enter = ImGui::InputTextWithHint("##scriptname", "Type a script name, Enter to use or create", buf, sizeof(buf),
                                                    ImGuiInputTextFlags_EnterReturnsTrue);
        filter = Lower(buf);
        if (!error.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", error.c_str());
        if (!enter || !buf[0]) return {};
        std::string typed = buf;
        while (!typed.empty() && typed.back() == ' ') typed.pop_back();
        if (typed.size() > 3 && Lower(typed.substr(typed.size() - 3)) == ".cs") typed.resize(typed.size() - 3);
        for (const std::string& n : names)
            if (Lower(n) == Lower(typed)) return n;
        if (ctx.scriptsDir.empty()) { error = "No scripts folder is set for this project."; return {}; }
        const ScriptFiles::Result made = ScriptFiles::Create(ctx.scriptsDir, typed, 0);
        if (!made.ok) { error = made.error; return {}; }
        error.clear();
        return typed;
    }


    void DrawInspectorPanel(EditorContext& ctx) {
        if (!ctx.scene) return;
        flecs::entity e = ctx.scene->FindByGuid(ctx.selected);
        if (e.id() != 0) ctx.selectedFile.clear();
        else if (!ctx.selectedFile.empty()) { DrawFileInspector(ctx); return; }
        if (e.id() == 0) {
            ImGui::TextDisabled("Select an object in the Hierarchy or the Scene View, or a file in the Project.");
            return;
        }

        if (!ctx.Editing()) ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Play mode: changes are discarded when you press Stop.");

        // Flat colours and tight rows for this panel only.
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.17f, 0.17f, 0.17f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.21f, 0.21f, 0.21f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.24f, 0.24f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.30f, 0.30f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.38f, 0.38f, 0.38f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.26f, 0.26f, 0.26f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.10f, 0.10f, 0.10f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 4.0f));
        struct StyleScope { ~StyleScope() { ImGui::PopStyleVar(3); ImGui::PopStyleColor(7); } } styleScope;

        ComponentRegistry& registry = ComponentRegistry::Get();
        std::function<void()> deferred;

        // The object's name, on top edited through the undo stack like any other field.
        if (const ComponentInfo* nameInfo = registry.Find("Name")) {
            if (Name* n = static_cast<Name*>(nameInfo->access(e))) {
                char buffer[256];
                std::strncpy(buffer, n->value.c_str(), sizeof(buffer) - 1);
                buffer[sizeof(buffer) - 1] = '\0';
                const nlohmann::json before = ComponentJson(*nameInfo, e);
                const float tile = ImGui::GetFrameHeight() + 8.0f;   // object icon
                {
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    const ImVec2 ip = ImGui::GetCursorScreenPos();
                    const PanelIcons::EntityKind kind = KindOfEntity(e, false);
                    dl->AddRectFilled(ip, ImVec2(ip.x + tile, ip.y + tile), IM_COL32(30, 32, 40, 255), 6.0f);
                    dl->AddRect(ip, ImVec2(ip.x + tile, ip.y + tile), PanelIcons::ColorOf(kind), 6.0f, 0, 1.5f);
                    PanelIcons::Entity(dl, ImVec2(ip.x + tile * 0.16f, ip.y + tile * 0.16f), tile * 0.68f, kind);
                }
                ImGui::Dummy(ImVec2(tile, tile));
                ImGui::SameLine();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (tile - ImGui::GetFrameHeight()) * 0.5f);
                // The object's own on / off switch, next to the name.
                bool active = ComponentToggle::IsSwitchedOn(e, ComponentToggle::Object);
                if (ImGui::Checkbox("##objectactive", &active)) {
                    const ComponentState* cur = e.try_get<ComponentState>();
                    const int was = cur ? cur->disabled : 0;
                    const int bit = 1 << ComponentToggle::Object;
                    ctx.SetComponent(ctx.selected, "ComponentState", nlohmann::json{ { "disabled", was } },
                                     nlohmann::json{ { "disabled", active ? (was & ~bit) : (was | bit) } }, active ? "Enable Object" : "Disable Object");
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", active ? "Active: click to switch this object off" : "Inactive: click to switch this object on");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputTextWithHint("##entityname", "Name", buffer, sizeof(buffer))) {
                    n->value = buffer;
                    ctx.SetComponent(ctx.selected, "Name", before, ComponentJson(*nameInfo, e), "Rename");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) EndEditorGesture();
            }
        }
        {   // what kind of object this is, and its id (click to copy)
            const std::string id = ctx.selected.ToString();
            ImGui::TextDisabled("%s", PanelIcons::NameOf(KindOfEntity(e, false)));
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextDisabled("ID %s...", id.substr(0, 8).c_str());
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("%s\nClick to copy", id.c_str()); if (ImGui::IsMouseClicked(0)) ImGui::SetClipboardText(id.c_str()); }
        }
        ImGui::Spacing();
        ImGui::Spacing();

        for (const ComponentInfo& info : registry.All()) {
            if (!info.has(e) || info.name == "Name" || info.name == "ComponentState") continue;

            const bool core = (info.name == "Transform");   // always present, cannot be removed
            const bool isScript = (info.name == "Script");
            std::string scriptClass;
            std::string title = info.name;
            if (isScript) {
                if (const Script* sc = e.try_get<Script>()) scriptClass = sc->className;
                title = scriptClass.empty() ? "Script (none)" : scriptClass == "UICanvas" ? std::string("UI Canvas") : scriptClass + " (Script)";   // shown as "MyScript (Script)"
            }
            ImGui::PushID(info.name.c_str());

            bool removeRequested = false;
            const int toggleIndex = ComponentToggle::IndexOf(info.name);   // -1: cannot be switched off (Transform)
            bool isOn = ComponentToggle::IsSwitchedOn(e, toggleIndex);
            bool onChanged = false;
            const bool expanded = SectionHeader("##header", title, ComponentIcon(info.name), true, &removeRequested, !core,
                                                toggleIndex >= 0 ? &isOn : nullptr, &onChanged);
            if (onChanged) {   // one undo step: the object's ComponentState goes from before to after
                const ComponentState* cur = e.try_get<ComponentState>();
                const int before = cur ? cur->disabled : 0;
                const int after = isOn ? (before & ~(1 << toggleIndex)) : (before | (1 << toggleIndex));
                ctx.SetComponent(ctx.selected, "ComponentState", nlohmann::json{ { "disabled", before } },
                                 nlohmann::json{ { "disabled", after } }, std::string(isOn ? "Enable " : "Disable ") + info.name);
            }
            const bool keep = !removeRequested;
            if (expanded) ImGui::Indent(8.0f);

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
            else if (expanded && isScript) {
                const std::vector<std::string> names = ctx.listScripts ? ctx.listScripts() : std::vector<std::string>();
                const float x0 = ImGui::GetCursorPosX();
                const float labelWidth = std::max(ImGui::GetContentRegionAvail().x * 0.38f, 70.0f);
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("Script");
                ImGui::SameLine(x0 + labelWidth);
                const Script* sc0 = e.try_get<Script>();
                const bool builtIn = (scriptClass == "UICanvas");   // ships with the engine: there is no .cs file for it
                const bool canOpen = ctx.openFile && !scriptClass.empty() && !builtIn;
                const float openWidth = ImGui::CalcTextSize("Open").x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x;
                ImGui::SetNextItemWidth(-openWidth);
                if (ImGui::BeginCombo("##scriptclass", scriptClass.empty() ? "None" : scriptClass.c_str())) {
                    std::string filter;
                    const std::string typed = ScriptNameBox(ctx, names, filter);
                    auto choose = [&](const std::string& n) {
                        if (n == scriptClass) return;
                        const nlohmann::json before = ComponentJson(info, e);
                        nlohmann::json after = before;
                        after["className"] = n;
                        ctx.SetComponent(ctx.selected, info.name, before, after, "Change Script");
                    };
                    if (!typed.empty()) { choose(typed); ImGui::CloseCurrentPopup(); }
                    for (const std::string& n : names) {
                        if (!filter.empty() && Lower(n).find(filter) == std::string::npos) continue;
                        if (ImGui::Selectable(n.c_str(), n == scriptClass)) choose(n);
                    }
                    if (names.empty()) ImGui::TextDisabled("No scripts yet. Make one in Scripting.");
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                if (!canOpen) ImGui::BeginDisabled();
                if (ImGui::Button("Open")) ctx.openFile(ctx.scriptsDir / (scriptClass + ".cs"));
                if (!canOpen) ImGui::EndDisabled();
                if (ctx.warnMissingScript && !builtIn && !scriptClass.empty() && std::find(names.begin(), names.end(), scriptClass) == names.end())
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.4f, 1.0f), "There is no script file named %s.cs", scriptClass.c_str());
                    if (!ctx.scriptsDir.empty() && ImGui::Button(("Create " + scriptClass + ".cs").c_str()))
                        ScriptFiles::Create(ctx.scriptsDir, scriptClass, 0);
                }
                if (builtIn) {
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextDisabled("Shows a UI screen in the game while this object is active.");
                    ImGui::PopTextWrapPos();
                }
                if (!scriptClass.empty() && ctx.describeScript) DrawScriptFields(ctx, e, info, scriptClass);
                if (builtIn && ctx.openUi) {
                    const nlohmann::json f = nlohmann::json::parse(sc0 && !sc0->fields.empty() ? sc0->fields : "{}", nullptr, false);
                    const std::string screen = (f.is_object() && f.contains("Canvas") && f["Canvas"].is_string()) ? f["Canvas"].get<std::string>() : std::string();
                    if (screen.empty()) ImGui::BeginDisabled();
                    if (ImGui::Button("Edit this screen", ImVec2(-FLT_MIN, 0.0f))) ctx.openUi(screen);
                    if (screen.empty()) ImGui::EndDisabled();
                }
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
            if (expanded) { ImGui::Unindent(8.0f); ImGui::Dummy(ImVec2(0.0f, 4.0f)); }
            ImGui::PopID();
        }

        ImGui::Spacing();
        ImGui::Spacing();
        const float buttonWidth = std::min(ImGui::GetContentRegionAvail().x, 260.0f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - buttonWidth) * 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.36f, 0.62f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26f, 0.45f, 0.75f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.16f, 0.30f, 0.54f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
        const bool addClicked = ImGui::Button("+  Add Component", ImVec2(buttonWidth, ImGui::GetFrameHeight() + 8.0f));
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);
        if (addClicked) ImGui::OpenPopup("add_component");
        if (ImGui::BeginPopup("add_component")) {
            bool any = false;
            for (const ComponentInfo& info : registry.All()) {
                if (info.has(e) || info.name == "ComponentState") continue;
                any = true;
                const std::string name = info.name;
                const Guid target = ctx.selected;
                auto add = [&ctx, &deferred, &info, name, target](const nlohmann::json& initial) {
                    deferred = [&ctx, name, target, &info, initial] {
                        if (ctx.Editing() && ctx.commands) {
                            ctx.commands->Execute(std::make_unique<ComponentPresenceCommand>(*ctx.scene, target, name, true, initial, "Add " + name));
                        }
                        else if (flecs::entity en = ctx.scene->FindByGuid(target); en.id()) {
                            info.fromJson(en, initial);
                        }
                        };
                    };
                if (info.name == "Script") {   // pick which script
                    if (ImGui::BeginMenu("Script")) {
                        const std::vector<std::string> names2 = ctx.listScripts ? ctx.listScripts() : std::vector<std::string>();
                        std::string filter;
                        const std::string typed = ScriptNameBox(ctx, names2, filter);
                        if (!typed.empty()) { add(nlohmann::json{ { "className", typed } }); ImGui::CloseCurrentPopup(); }
                        for (const std::string& n : names2) {
                            if (!filter.empty() && Lower(n).find(filter) == std::string::npos) continue;
                            if (ImGui::MenuItem(n.c_str())) add(nlohmann::json{ { "className", n } });
                        }
                        if (names2.empty()) ImGui::TextDisabled("No scripts yet. Make one in Scripting.");
                        ImGui::EndMenu();
                    }
                }
                else if (ImGui::MenuItem(info.name.c_str())) add(nlohmann::json::object());
            }
            if (!any) ImGui::TextDisabled("Every component is already on this object.");
            ImGui::EndPopup();
        }

        if (const WorldTransform* w = e.try_get<WorldTransform>())
            ImGui::TextDisabled("World position  %.2f  %.2f", w->matrix[3][0], w->matrix[3][1]);

        if (deferred) deferred();
    }

    // Opens a file with the program the operating system has for it.
    static void OpenWithSystem(const std::filesystem::path& file) {
        std::string path = file.string();
        std::string quoted = "'";
        for (char c : path) { if (c == '\'') quoted += "'\\''"; else quoted += c; }
        quoted += "'";
#if defined(_WIN32)
        const std::string cmd = "start \"\" \"" + path + "\"";
#elif defined(__APPLE__)
        const std::string cmd = "open " + quoted + " >/dev/null 2>&1 &";
#else
        const std::string cmd = "xdg-open " + quoted + " >/dev/null 2>&1 &";
#endif
        std::system(cmd.c_str());
    }

    // ============================================================================
    //  Asset browser
    // ============================================================================
    void DrawAssetBrowserPanel(EditorContext& ctx) {
        if (!ctx.assets) return;

        static std::string currentFolder;   // relative to Assets/, forward slashes, "" = root
        static char filter[64] = {};
        static Guid selectedAsset;
        static bool inScripts = false;          // the Scripts view: the project's .cs files
        static char newName[64] = {};
        static std::string newError;
        static int  newKind = 0;                // 1 folder, 2 script (what the name popup creates)
        static bool openNew = false;
        static std::filesystem::path delPath;   // what the "Delete?" popup is about (absolute)
        static bool delIsFolder = false;
        static bool openDelete = false;

        static bool  gridView = false;          // false: a list with small icons, true: big tiles
        static float tileSize = 88.0f;
        const float fh = ImGui::GetFontSize();
        if (ctx.thumbs) ctx.thumbs->BeginFrame();
        std::function<void()> deferred;   // work that changes the scene, run after the lists are drawn

        ImGui::SetNextItemWidth(fh * 14.0f);
        ImGui::InputTextWithHint("##assetfilter", "Search assets", filter, sizeof(filter));
        ImGui::SameLine();
        for (int v = 0; v < 2; ++v) {   // List | Grid
            const bool on = (v == 1) == gridView;
            if (on) { ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.42f, 0.78f, 1.0f)); }
            if (ImGui::Button(v == 0 ? "List" : "Grid")) gridView = (v == 1);
            if (on) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(v == 0 ? "One file per line, with a small picture" : "Big tiles with previews of your pictures");
            ImGui::SameLine();
        }
        if (gridView) {
            ImGui::SetNextItemWidth(fh * 7.0f);
            ImGui::SliderFloat("##tilesize", &tileSize, 56.0f, 140.0f, "Size %.0f");
            ImGui::SameLine();
        }
        ImGui::TextDisabled("%zu assets", ctx.assets->AssetCount());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ctx.assets->Root().string().c_str());

        {   // where you are: Assets / Icons / ...  (click a name to go there)
            auto crumb = [&](const std::string& text, bool here) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.10f));
                ImGui::PushStyleColor(ImGuiCol_Text, here ? ImVec4(0.92f, 0.93f, 0.96f, 1.0f) : ImVec4(0.62f, 0.68f, 0.80f, 1.0f));
                const bool c = ImGui::SmallButton(text.c_str());
                ImGui::PopStyleColor(3);
                return c && !here;
            };
            const bool atRoot = currentFolder.empty() && !inScripts;
            if (crumb("Assets", atRoot)) { currentFolder.clear(); inScripts = false; }
            if (inScripts) { ImGui::SameLine(0, 2); ImGui::TextDisabled("/"); ImGui::SameLine(0, 2); crumb("Scripts", true); }
            else {
                std::string acc;
                size_t from = 0;
                while (from < currentFolder.size()) {
                    size_t slash = currentFolder.find('/', from);
                    if (slash == std::string::npos) slash = currentFolder.size();
                    const std::string seg = currentFolder.substr(from, slash - from);
                    acc += (acc.empty() ? "" : "/") + seg;
                    ImGui::SameLine(0, 2); ImGui::TextDisabled("/"); ImGui::SameLine(0, 2);
                    ImGui::PushID(acc.c_str());
                    if (crumb(seg, slash == currentFolder.size())) currentFolder = acc;
                    ImGui::PopID();
                    from = slash + 1;
                }
            }
        }
        ImGui::Separator();

        const std::string needle = Lower(filter);
        const std::vector<AssetInfo> all = ctx.assets->List();

        auto openAsset = [&](const AssetInfo& a) {
            const std::string ext = Lower(a.path.extension().string());
            const std::filesystem::path full = ctx.assets->Root() / a.path;
            if (ext == ".scene" && ctx.openScene) ctx.openScene(a.path);
            else if (ext == ".cs" && ctx.openFile) ctx.openFile(full);
            else if (ext == ".ui" && ctx.openUi) ctx.openUi(a.path.stem().string());
            else OpenWithSystem(full);
            };

        // ---- one entry (a row, or a tile in the grid): the clickable area plus its picture and name ----
        const float rowH = fh * 1.75f;
        int gridCol = 0, gridPerRow = 1;
        struct Hit { bool clicked = false, open = false; };
        enum Icon { IconFolder, IconBack, IconFile };
        auto entry = [&](const std::string& label, const std::string& typeText, Icon icon, PanelIcons::FileKind kind,
                         const std::filesystem::path& image, bool selected, bool dim) -> Hit {
            Hit hit;
            if (gridView) { if (gridCol % gridPerRow != 0) ImGui::SameLine(); ++gridCol; }
            const ImVec2 size = gridView ? ImVec2(tileSize, tileSize + fh * 1.7f) : ImVec2(0.0f, rowH);
            if (ImGui::Selectable("##entry", selected, ImGuiSelectableFlags_AllowDoubleClick, size)) {
                hit.clicked = true;
                hit.open = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            }
            const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 box; float bs;
            if (gridView) { bs = tileSize - 14.0f; box = ImVec2(r0.x + 7.0f, r0.y + 6.0f); }
            else          { bs = rowH * 0.82f;     box = ImVec2(r0.x + 6.0f, r0.y + (rowH - bs) * 0.5f); }
            ThumbnailCache::Thumb thumb;
            if (icon == IconFile && kind == PanelIcons::FileKind::Image && ctx.thumbs && ImGui::IsItemVisible()) thumb = ctx.thumbs->Get(image);
            if (gridView) dl->AddRectFilled(box, ImVec2(box.x + bs, box.y + bs), IM_COL32(30, 32, 40, 255), 6.0f);
            if (thumb.id != 0) {   // the picture itself, as large as fits
                const float inset = gridView ? 5.0f : 0.0f;
                const float avail = bs - inset * 2.0f, k = avail / static_cast<float>(std::max(thumb.w, thumb.h));
                const float dw = std::max(2.0f, thumb.w * k), dh = std::max(2.0f, thumb.h * k);
                const ImVec2 a(box.x + (bs - dw) * 0.5f, box.y + (bs - dh) * 0.5f), b(a.x + dw, a.y + dh);
                if (!gridView) dl->AddRectFilled(box, ImVec2(box.x + bs, box.y + bs), IM_COL32(30, 32, 40, 255), 3.0f);
                dl->AddImage(ImTextureRef(thumb.id), a, b);
                dl->AddRect(a, b, IM_COL32(255, 255, 255, 40));
            }
            else if (icon == IconFolder) {
                const float s = gridView ? bs * 0.7f : bs;
                PanelIcons::Folder(dl, ImVec2(box.x + (bs - s) * 0.5f, box.y + (bs - s) * 0.5f), s, dim);
            }
            else if (icon == IconBack) {
                const float s = gridView ? bs * 0.5f : bs;
                PanelIcons::Back(dl, ImVec2(box.x + (bs - s) * 0.5f, box.y + (bs - s) * 0.5f), s);
            }
            else {
                const float s = gridView ? bs * 0.62f : bs;
                PanelIcons::File(dl, ImVec2(box.x + (bs - s) * 0.5f, box.y + (bs - s) * 0.5f), s, kind);
            }
            const ImU32 nameCol = ImGui::GetColorU32(ImGuiCol_Text);
            if (gridView) {
                const float tw = ImGui::CalcTextSize(label.c_str()).x, room = tileSize - 8.0f;
                const float tx = r0.x + 4.0f + (tw < room ? (room - tw) * 0.5f : 0.0f);
                dl->PushClipRect(ImVec2(r0.x + 3.0f, r0.y), ImVec2(r1.x - 3.0f, r1.y), true);
                dl->AddText(ImVec2(tx, box.y + bs + 5.0f), nameCol, label.c_str());
                dl->PopClipRect();
            }
            else {
                const float tx = box.x + bs + 9.0f, ty = r0.y + (rowH - fh) * 0.5f;
                const float typeW = typeText.empty() ? 0.0f : ImGui::CalcTextSize(typeText.c_str()).x;
                dl->PushClipRect(ImVec2(tx, r0.y), ImVec2(r1.x - typeW - 16.0f, r1.y), true);
                dl->AddText(ImVec2(tx, ty), nameCol, label.c_str());
                dl->PopClipRect();
                if (!typeText.empty()) dl->AddText(ImVec2(r1.x - typeW - 8.0f, ty), IM_COL32(125, 131, 146, 255), typeText.c_str());
            }
            return hit;
            };

        // Right-click menu of a row: copy its path and delete it (asks first).
        auto askDelete = [&](const std::filesystem::path& full, bool isFolder) { delPath = full; delIsFolder = isFolder; openDelete = true; };
        auto rowMenu = [&](const char* id, const std::filesystem::path& full, bool isFolder, const std::string& relPath) {
            if (!ImGui::BeginPopupContextItem(id)) return;
            if (ImGui::MenuItem("Copy path")) ImGui::SetClipboardText(relPath.c_str());
            ImGui::Separator();
            if (ImGui::MenuItem(isFolder ? "Delete folder..." : "Delete...", "Del")) askDelete(full, isFolder);
            ImGui::EndPopup();
        };

        auto drawFile = [&](const AssetInfo& a, const std::string& label) {
            ImGui::PushID(a.guid.ToString().c_str());
            const PanelIcons::FileKind kind = PanelIcons::KindOf(a.path.extension().string());
            const Hit hit = entry(label, PanelIcons::NameOf(kind), IconFile, kind, ctx.assets->Root() / a.path, a.guid == selectedAsset, false);
            if (hit.clicked) {
                selectedAsset = a.guid;
                ctx.SelectFile(ctx.assets->Root() / a.path, a.guid);   // the Inspector shows it
                if (hit.open) openAsset(a);
            }
            if (Lower(a.path.extension().string()) == ".prefab") {
                const std::string rel = a.path.generic_string();
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                    ImGui::SetDragDropPayload("SAGE_PREFAB", rel.c_str(), rel.size() + 1);
                    ImGui::Text("Prefab: %s", a.path.filename().string().c_str());
                    ImGui::EndDragDropSource();
                }
                if (ImGui::BeginPopupContextItem("prefab_menu")) {
                    if (ImGui::MenuItem("Instantiate in Scene", nullptr, false, ctx.Editing())) InstantiatePrefabAsset(ctx, a.path, 0, 0, false);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Copy path")) ImGui::SetClipboardText(a.path.generic_string().c_str());
                    if (ImGui::MenuItem("Delete...", "Del")) askDelete(ctx.assets->Root() / a.path, false);
                    ImGui::EndPopup();
                }
            }
            else if (Lower(a.path.extension().string()) == ".ui") {
                const std::string screen = a.path.stem().string();
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {   // drop it on the Hierarchy to show it in the game
                    ImGui::SetDragDropPayload("SAGE_UI", screen.c_str(), screen.size() + 1);
                    ImGui::Text("UI screen: %s", screen.c_str());
                    ImGui::TextDisabled("Drop on the Hierarchy to show it in the game");
                    ImGui::EndDragDropSource();
                }
                if (ImGui::BeginPopupContextItem("ui_menu")) {
                    if (ImGui::MenuItem("Open in UI Editor", nullptr, false, static_cast<bool>(ctx.openUi))) ctx.openUi(screen);
                    if (ImGui::MenuItem("Add to Scene", nullptr, false, ctx.Editing())) QueueCreateCanvas(ctx, deferred, Guid{}, screen);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Copy path")) ImGui::SetClipboardText(a.path.generic_string().c_str());
                    if (ImGui::MenuItem("Delete...", "Del")) askDelete(ctx.assets->Root() / a.path, false);
                    ImGui::EndPopup();
                }
            }
            else rowMenu("file_menu", ctx.assets->Root() / a.path, false, a.path.generic_string());
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::Text("%s", a.path.generic_string().c_str());
                ImGui::TextDisabled("%s", PanelIcons::NameOf(kind));
                ImGui::TextDisabled("GUID %s", a.guid.ToString().c_str());
                if (Lower(a.path.extension().string()) == ".scene") ImGui::TextDisabled("Double click to open");
                ImGui::EndTooltip();
            }
            ImGui::PopID();
            };

        if (ImGui::BeginChild("assets", ImVec2(0, 0), ImGuiChildFlags_None)) {
            if (gridView) {
                const float spacing = ImGui::GetStyle().ItemSpacing.x;
                gridPerRow = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + spacing) / (tileSize + spacing)));
            }
            if (!needle.empty()) {
                int shown = 0;
                for (const AssetInfo& a : all) {
                    const std::string path = a.path.generic_string();
                    if (Lower(path).find(needle) != std::string::npos) { drawFile(a, gridView ? a.path.filename().generic_string() : path); ++shown; }
                }
                if (shown == 0) ImGui::TextDisabled("Nothing matches \"%s\".", filter);
            }
            else if (inScripts) {
                if (entry("Back", "", IconBack, PanelIcons::FileKind::Other, {}, false, false).clicked) inScripts = false;
                const std::vector<std::string> names = ctx.listScripts ? ctx.listScripts() : std::vector<std::string>();
                for (const std::string& n : names) {
                    ImGui::PushID(n.c_str());
                    const Hit hit = entry(n + ".cs", "Script", IconFile, PanelIcons::FileKind::Script, {}, false, false);
                    if (hit.clicked && hit.open && ctx.openFile) ctx.openFile(ctx.scriptsDir / (n + ".cs"));
                    if (ImGui::IsItemHovered()) { ImGui::BeginTooltip(); ImGui::TextDisabled("Double click to open"); ImGui::EndTooltip(); }
                    rowMenu("script_menu", ScriptFiles::CodePath(ctx.scriptsDir, n), false, n + ".cs");
                    ImGui::PopID();
                }
                if (names.empty()) ImGui::TextDisabled("No scripts yet. Right-click > Create > Script.");
            }
            else {
                if (!currentFolder.empty()) {
                    if (entry("Back", "", IconBack, PanelIcons::FileKind::Other, {}, false, false).clicked) {
                        const size_t slash = currentFolder.find_last_of('/');
                        currentFolder = (slash == std::string::npos) ? std::string() : currentFolder.substr(0, slash);
                    }
                }

                const std::string prefix = currentFolder.empty() ? std::string() : currentFolder + "/";
                std::set<std::string> folders;
                std::map<std::string, int> inside;   // how many assets each folder holds
                std::vector<const AssetInfo*> files;
                for (const AssetInfo& a : all) {
                    const std::string path = a.path.generic_string();
                    if (path.compare(0, prefix.size(), prefix) != 0) continue;
                    const std::string rest = path.substr(prefix.size());
                    const size_t slash = rest.find('/');
                    if (slash == std::string::npos) files.push_back(&a);
                    else { folders.insert(rest.substr(0, slash)); ++inside[rest.substr(0, slash)]; }
                }

                {   // folders that hold no asset yet still show
                    std::error_code ec;
                    for (const auto& de : std::filesystem::directory_iterator(ctx.assets->Root() / currentFolder, ec)) {
                        const std::string nm = de.path().filename().string();
                        if (de.is_directory(ec) && !nm.empty() && nm[0] != '.') folders.insert(nm);
                    }
                }
                auto countText = [](int n) { return n == 1 ? std::string("1 item") : std::to_string(n) + " items"; };
                if (currentFolder.empty() && !ctx.scriptsDir.empty()) {
                    ImGui::PushID("##scripts");
                    const size_t n = ctx.listScripts ? ctx.listScripts().size() : 0;
                    if (entry("Scripts", countText(static_cast<int>(n)), IconFolder, PanelIcons::FileKind::Other, {}, false, false).clicked) inScripts = true;
                    ImGui::PopID();
                }
                for (const std::string& folder : folders) {
                    ImGui::PushID(folder.c_str());
                    const auto found = inside.find(folder);
                    if (entry(folder, countText(found == inside.end() ? 0 : found->second), IconFolder, PanelIcons::FileKind::Other, {}, false, found == inside.end()).clicked)
                        currentFolder = prefix + folder;
                    rowMenu("folder_menu", ctx.assets->Root() / (prefix + folder), true, prefix + folder);
                    ImGui::PopID();
                }
                for (const AssetInfo* a : files) drawFile(*a, a->path.filename().generic_string());
                if (folders.empty() && files.empty()) ImGui::TextDisabled("This folder is empty. Right-click > Create to add something.");
            }

            // Delete key removes the selected file (after asking)
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && selectedAsset.IsValid() &&
                ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                for (const AssetInfo& a : all)
                    if (a.guid == selectedAsset) { askDelete(ctx.assets->Root() / a.path, false); break; }
            }

            // Right-click: Create > Data Asset > <a DataAsset class from the scripts>
            if (ImGui::BeginPopupContextWindow("assets_create", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
                if (ImGui::BeginMenu("Create")) {
                    if (ImGui::MenuItem("Folder", nullptr, false, !inScripts)) { newKind = 1; newName[0] = 0; newError.clear(); openNew = true; }
                    if (ImGui::MenuItem("Script", nullptr, false, !ctx.scriptsDir.empty())) { newKind = 2; newName[0] = 0; newError.clear(); openNew = true; }
                    if (ImGui::BeginMenu("Data Asset", !inScripts)) {
                        const nlohmann::json types = ctx.listDataTypes ? nlohmann::json::parse(ctx.listDataTypes(), nullptr, false) : nlohmann::json();
                        if (!types.is_array() || types.empty()) {
                            ImGui::TextDisabled("No data asset classes yet.");
                            ImGui::TextDisabled("Write: public sealed class MyData : DataAsset { ... }");
                        }
                        else {
                            for (const nlohmann::json& t : types) {
                                const std::string type = t.get<std::string>();
                                if (!ImGui::MenuItem(type.c_str())) continue;
                                const std::filesystem::path folder = ctx.assets->Root() / currentFolder;
                                std::error_code ec;
                                std::filesystem::create_directories(folder, ec);
                                std::filesystem::path file = folder / ("New " + type + ".asset");
                                for (int n = 2; std::filesystem::exists(file, ec); ++n) file = folder / ("New " + type + " " + std::to_string(n) + ".asset");
                                std::ofstream(file, std::ios::binary) << nlohmann::json{ { "type", type }, { "fields", nlohmann::json::object() } }.dump(2) << '\n';
                                ctx.assets->Poll();
                                ctx.SelectFile(file);
                            }
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::EndMenu();
                }
                ImGui::EndPopup();
            }
        }
        ImGui::EndChild();

        if (openNew) { ImGui::OpenPopup("Create##projectnew"); openNew = false; }
        if (ImGui::BeginPopup("Create##projectnew")) {
            ImGui::TextUnformatted(newKind == 1 ? "Folder name" : "Script name");
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            bool go = ImGui::InputText("##projectnewname", newName, sizeof(newName), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            go |= ImGui::Button("Create");
            if (!newError.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", newError.c_str());
            if (go) {
                std::string nm = newName;
                while (!nm.empty() && nm.back() == ' ') nm.pop_back();
                if (nm.empty()) newError = "Type a name first.";
                else if (newKind == 1) {
                    if (nm.find_first_of("/\\:*?\"<>|") != std::string::npos) newError = "A folder name cannot contain / \\ : * ? \" < > |";
                    else {
                        std::error_code ec;
                        const std::filesystem::path dir = ctx.assets->Root() / currentFolder / nm;
                        if (std::filesystem::exists(dir, ec)) newError = "That folder already exists.";
                        else if (!std::filesystem::create_directories(dir, ec)) newError = "Could not create the folder.";
                        else { currentFolder = currentFolder.empty() ? nm : currentFolder + "/" + nm; ImGui::CloseCurrentPopup(); }
                    }
                }
                else {
                    const ScriptFiles::Result made = ScriptFiles::Create(ctx.scriptsDir, nm, 0);
                    if (!made.ok) newError = made.error;
                    else {
                        inScripts = true;
                        if (ctx.openFile) ctx.openFile(ScriptFiles::CodePath(ctx.scriptsDir, nm));
                        ImGui::CloseCurrentPopup();
                    }
                }
            }
            ImGui::EndPopup();
        }

        // "Delete?" : the file (and its .meta), or a folder with everything in it
        if (openDelete) { ImGui::OpenPopup("Delete?##projectdelete"); openDelete = false; }
        if (ImGui::BeginPopupModal("Delete?##projectdelete", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Delete \"%s\"?", delPath.filename().string().c_str());
            ImGui::TextDisabled(delIsFolder ? "The folder and everything inside it will be deleted." : "The file will be deleted.");
            ImGui::TextDisabled("This cannot be undone.");
            ImGui::Spacing();
            if (ImGui::Button("Delete", ImVec2(fh * 7.0f, 0))) {
                std::error_code ec;
                std::filesystem::path meta = delPath; meta += ".meta";
                if (delIsFolder) std::filesystem::remove_all(delPath, ec); else std::filesystem::remove(delPath, ec);
                std::filesystem::remove(meta, ec);
                if (ctx.selectedFile == delPath || (delIsFolder && ctx.selectedFile.string().rfind(delPath.string(), 0) == 0)) ctx.selectedFile.clear();
                selectedAsset = Guid{};
                if (delIsFolder && currentFolder == std::filesystem::relative(delPath, ctx.assets->Root(), ec).generic_string()) currentFolder.clear();
                ctx.assets->Poll();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(fh * 7.0f, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (deferred) deferred();
    }

} // namespace Sage