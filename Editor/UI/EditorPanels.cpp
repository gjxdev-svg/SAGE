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

        void DrawCreateMenu(EditorContext& ctx, std::function<void()>& deferred, Guid parent) {
            if (ImGui::MenuItem("Create Empty")) QueueCreate(ctx, deferred, parent, "Empty", {});
            if (ImGui::BeginMenu("2D Object")) {
                if (ImGui::MenuItem("Sprite")) QueueCreate(ctx, deferred, parent, "Sprite", { "Sprite" });
                if (ImGui::MenuItem("Physics Box")) QueueCreate(ctx, deferred, parent, "Physics Box", { "Sprite", "RigidBody2D", "BoxCollider2D" });
                if (ImGui::MenuItem("Static Collider")) QueueCreate(ctx, deferred, parent, "Static Collider", { "BoxCollider2D" });
                ImGui::EndMenu();
            }
        }

        void DrawHierarchyNode(EditorContext& ctx, flecs::entity e, std::function<void()>& deferred, const std::string& filter) {
            Scene& scene = *ctx.scene;
            const Guid guid = scene.GetGuid(e);
            const std::vector<flecs::entity> children = scene.Children(e);

            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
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
                if (inactive) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                open = ImGui::TreeNodeEx("##node", flags, "%s", DisplayName(e));
                if (inactive) ImGui::PopStyleColor();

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
                if (ImGui::Selectable(DisplayName(e), ctx.IsSelected(guid))) {
                    const ImGuiIO& io = ImGui::GetIO();
                    if (io.KeyCtrl || io.KeySuper) ctx.ToggleSelect(guid); else ctx.selected = guid;
                }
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
        if (!editing) ImGui::BeginDisabled();
        if (ImGui::Button("+ Entity")) {
            deferred = [&ctx] {
                Guid created;
                ctx.Structural("Create Entity", [&] {
                    flecs::entity parent = ctx.scene->FindByGuid(ctx.selected);
                    created = ctx.scene->GetGuid(ctx.scene->CreateEntity("Empty", parent));   // child of the selection, or a root
                    });
                if (created.IsValid()) ctx.selected = created;
                };
        }
        ImGui::SameLine();
        const bool hasSelection = ctx.scene->FindByGuid(ctx.selected).id() != 0;
        if (!hasSelection) ImGui::BeginDisabled();
        if (ImGui::Button("Delete")) {
            deferred = [&ctx] { DeleteSelected(ctx); };
        }
        ImGui::SameLine();
        if (ImGui::Button("Duplicate")) deferred = [&ctx] { DuplicateSelected(ctx); };
        if (!hasSelection) ImGui::EndDisabled();
        if (!editing) ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##filter", "Search", g_hier.filter, sizeof(g_hier.filter));
        if (ctx.Selection().size() > 1) ImGui::TextDisabled("%zu entities, %zu selected", ctx.scene->EntityCount(), ctx.Selection().size());
        else ImGui::TextDisabled("%zu entities", ctx.scene->EntityCount());
        ImGui::Separator();

        if (ImGui::BeginChild("tree", ImVec2(0, 0), ImGuiChildFlags_None)) {
            const std::string filter = Lower(g_hier.filter);
            g_hier.order.clear();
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

        void DrawFileInspector(EditorContext& ctx) {
            const std::filesystem::path file = ctx.selectedFile;
            std::error_code ec;
            if (!std::filesystem::exists(file, ec)) {
                ImGui::TextDisabled("%s no longer exists.", file.filename().string().c_str());
                return;
            }
            const std::string ext = Lower(file.extension().string());

            // Header: a big tile for the file type, the name, and the kind underneath.
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float tile = 44.0f;
                std::string tag = ext.empty() ? "?" : ext.substr(1);
                for (char& c : tag) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (tag.size() > 4) tag.resize(4);
                const ImU32 color = ext == ".cs" ? IM_COL32(120, 100, 200, 255) : FileKind(ext) == std::string("Texture") ? IM_COL32(210, 130, 50, 255)
                                  : ext == ".scene" ? IM_COL32(70, 130, 200, 255) : ext == ".asset" ? IM_COL32(60, 160, 120, 255) : IM_COL32(100, 100, 100, 255);
                IconTile(dl, p, tile, color, tag.c_str());
                dl->AddText(ImVec2(p.x + tile + 10, p.y + 4), Grey(0.95f), file.filename().string().c_str());
                dl->AddText(ImVec2(p.x + tile + 10, p.y + 4 + ImGui::GetFontSize() + 4), Grey(0.60f), FileKind(ext));
                ImGui::Dummy(ImVec2(0.0f, tile + 6.0f));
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
                    dl->AddRectFilled(ip, ImVec2(ip.x + tile, ip.y + tile), IM_COL32(70, 130, 200, 255), 4.0f);
                    dl->AddRectFilled(ImVec2(ip.x + tile * 0.28f, ip.y + tile * 0.28f), ImVec2(ip.x + tile * 0.72f, ip.y + tile * 0.72f), IM_COL32(215, 230, 250, 255), 2.0f);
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
        ImGui::TextDisabled("GUID %s", ctx.selected.ToString().c_str());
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
                title = scriptClass.empty() ? "Script (none)" : scriptClass + " (Script)";   // shown as "MyScript (Script)"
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
                const bool canOpen = ctx.openFile && !scriptClass.empty();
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
                if (ctx.warnMissingScript && !scriptClass.empty() && std::find(names.begin(), names.end(), scriptClass) == names.end())
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.4f, 1.0f), "There is no script file named %s.cs", scriptClass.c_str());
                    if (!ctx.scriptsDir.empty() && ImGui::Button(("Create " + scriptClass + ".cs").c_str()))
                        ScriptFiles::Create(ctx.scriptsDir, scriptClass, 0);
                }
                if (!scriptClass.empty() && ctx.describeScript) DrawScriptFields(ctx, e, info, scriptClass);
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
        if (ImGui::Button("Add Component", ImVec2(buttonWidth, ImGui::GetFrameHeight() + 6.0f))) ImGui::OpenPopup("add_component");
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

        ImGui::SetNextItemWidth(220.0f);
        ImGui::InputTextWithHint("##assetfilter", "Search assets", filter, sizeof(filter));
        ImGui::SameLine();
        ImGui::TextDisabled("%zu assets in %s", ctx.assets->AssetCount(), ctx.assets->Root().string().c_str());
        ImGui::Separator();

        const std::string needle = Lower(filter);
        const std::vector<AssetInfo> all = ctx.assets->List();

        auto openAsset = [&](const AssetInfo& a) {
            const std::string ext = Lower(a.path.extension().string());
            const std::filesystem::path full = ctx.assets->Root() / a.path;
            if (ext == ".scene" && ctx.openScene) ctx.openScene(a.path);
            else if (ext == ".cs" && ctx.openFile) ctx.openFile(full);
            else OpenWithSystem(full);
            };

        auto drawFile = [&](const AssetInfo& a, const std::string& label) {
            ImGui::PushID(a.guid.ToString().c_str());
            if (ImGui::Selectable(label.c_str(), a.guid == selectedAsset, ImGuiSelectableFlags_AllowDoubleClick)) {
                selectedAsset = a.guid;
                ctx.SelectFile(ctx.assets->Root() / a.path, a.guid);   // the Inspector shows it
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openAsset(a);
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
                    ImGui::EndPopup();
                }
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
            else if (inScripts) {
                if (ImGui::Selectable("[..]  Scripts")) inScripts = false;
                const std::vector<std::string> names = ctx.listScripts ? ctx.listScripts() : std::vector<std::string>();
                for (const std::string& n : names) {
                    ImGui::PushID(n.c_str());
                    if (ImGui::Selectable((n + ".cs").c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) &&
                        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && ctx.openFile)
                        ctx.openFile(ctx.scriptsDir / (n + ".cs"));
                    if (ImGui::IsItemHovered()) { ImGui::BeginTooltip(); ImGui::TextDisabled("Double click to open"); ImGui::EndTooltip(); }
                    ImGui::PopID();
                }
                if (names.empty()) ImGui::TextDisabled("No scripts yet. Right-click > Create > Script.");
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

                {   // folders that hold no asset yet still show
                    std::error_code ec;
                    for (const auto& de : std::filesystem::directory_iterator(ctx.assets->Root() / currentFolder, ec)) {
                        const std::string nm = de.path().filename().string();
                        if (de.is_directory(ec) && !nm.empty() && nm[0] != '.') folders.insert(nm);
                    }
                }
                if (currentFolder.empty() && !ctx.scriptsDir.empty() && ImGui::Selectable("[+]  Scripts")) inScripts = true;
                for (const std::string& folder : folders) {
                    if (ImGui::Selectable(("[+]  " + folder).c_str())) currentFolder = prefix + folder;
                }
                for (const AssetInfo* a : files) drawFile(*a, a->path.filename().generic_string());
            }

            // Right-click: Create > Data Asset > <a DataAsset class from the scripts>
            if (ImGui::BeginPopupContextWindow("assets_create", ImGuiPopupFlags_MouseButtonRight)) {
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
    }

} // namespace Sage