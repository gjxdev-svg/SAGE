#pragma once

#include "Application.h"
#include "Layer.h"

#include "Assets/AssetManager.h"
#include "Core/JobSystem.h"
#include "Core/Memory.h"
#include "Core/Log.h"
#include "Scene/Reflection.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "UI/ReflectionUI.h"

#include "imgui.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

// ----------------------------------------------------------------------------
//  Phase 2 demo: a scene with a hierarchy, saved to <assets>/demo.scene, reloaded when the
//  file changes on disk (edit it in a text editor while the engine runs), with a generic
//  inspector built from the component reflection data, plus job system and memory stats.
// ----------------------------------------------------------------------------
class SceneDemoLayer : public Layer {
public:
    SceneDemoLayer() : Layer("SceneDemo") {}

    void OnAttach() override {
        m_scene = std::make_unique<Sage::Scene>();
        Sage::AssetManager& assets = GetApp().GetAssets();
        m_scenePath = assets.Root() / "demo.scene";

        std::string error;
        if (!std::filesystem::exists(m_scenePath) || !Sage::SceneSerializer::Load(*m_scene, m_scenePath, &error)) {
            BuildDefaultScene();
            Save();
        }

        // Hot reload: any change to demo.scene on disk reloads it (our own saves are skipped).
        m_listener = assets.AddListener([this](const Sage::AssetEvent& e) {
            if (e.type != Sage::AssetEventType::Changed || e.path.generic_string() != "demo.scene") return;
            if (m_ignoreNextChange) { m_ignoreNextChange = false; return; }
            m_reloadRequested = true;
        });
    }

    void OnDetach() override {
        GetApp().GetAssets().RemoveListener(m_listener);
        m_scene.reset();   // flecs world dies before the application shuts down
    }

    void OnFixedUpdate(float dt) override {
        if (!m_animate) return;
        flecs::entity root = m_scene->FindByName("Root");
        if (root.id() == 0) return;
        if (const Sage::Transform* t = root.try_get<Sage::Transform>()) {
            Sage::Transform next = *t;
            next.rotation = glm::normalize(glm::angleAxis(dt * 0.8f, Sage::Vec3(0, 0, 1)) * next.rotation);
            root.set<Sage::Transform>(next);
        }
    }

    void OnUpdate(float) override {
        if (m_reloadRequested) {
            m_reloadRequested = false;
            std::string error;
            if (Sage::SceneSerializer::Load(*m_scene, m_scenePath, &error)) {
                m_status = "Reloaded from disk";
            } else {
                m_status = "Reload failed: " + error;   // the old scene stays as it was
            }
        }
        m_scene->UpdateTransforms();
    }

    void OnUI() override {
        if (!ImGui::GetCurrentContext()) return;
        DrawScenePanel();
        DrawSystemsPanel();
        for (flecs::entity e : m_pendingDelete) m_scene->DestroyEntity(e);
        m_pendingDelete.clear();
    }

private:
    void BuildDefaultScene() {
        m_scene->Clear();
        flecs::entity root = m_scene->CreateEntity("Root");
        flecs::entity orbiter = m_scene->CreateEntity("Orbiter", root);
        flecs::entity moon = m_scene->CreateEntity("Moon", orbiter);
        orbiter.set<Sage::Transform>(Sage::Transform{ Sage::Vec3(2, 0, 0), Sage::Quat(1, 0, 0, 0), Sage::Vec3(1, 1, 1) });
        moon.set<Sage::Transform>(Sage::Transform{ Sage::Vec3(0.5f, 0, 0), Sage::Quat(1, 0, 0, 0), Sage::Vec3(0.5f, 0.5f, 0.5f) });
        m_scene->UpdateTransforms();
    }

    void Save() {
        std::string error;
        m_ignoreNextChange = true;
        if (Sage::SceneSerializer::Save(*m_scene, m_scenePath, &error)) m_status = "Saved " + m_scenePath.filename().string();
        else { m_ignoreNextChange = false; m_status = "Save failed: " + error; }
    }

    void DrawScenePanel() {
        ImGui::SetNextWindowPos(ImVec2(20, 360), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(360, 420), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Scene")) {
            if (ImGui::Button("Save")) Save();
            ImGui::SameLine();
            if (ImGui::Button("Reload")) m_reloadRequested = true;
            ImGui::SameLine();
            if (ImGui::Button("Reset")) { BuildDefaultScene(); m_selected = Sage::Guid{}; }
            ImGui::SameLine();
            ImGui::Checkbox("Animate", &m_animate);

            if (ImGui::Button("Add child")) {
                flecs::entity parent = m_scene->FindByGuid(m_selected);
                flecs::entity e = m_scene->CreateEntity("New Entity", parent);
                m_selected = m_scene->GetGuid(e);
            }
            ImGui::SameLine();
            if (ImGui::Button("Delete") && m_selected.IsValid()) {
                m_pendingDelete.push_back(m_scene->FindByGuid(m_selected));
                m_selected = Sage::Guid{};
            }
            ImGui::TextDisabled("%s", m_status.c_str());
            ImGui::Text("%zu entities   file: %s", m_scene->EntityCount(), m_scenePath.filename().string().c_str());
            ImGui::Separator();

            if (ImGui::BeginChild("tree", ImVec2(0, 140), ImGuiChildFlags_Borders)) {
                for (flecs::entity root : m_scene->Roots()) DrawNode(root);
            }
            ImGui::EndChild();

            DrawInspector();
        }
        ImGui::End();
    }

    void DrawNode(flecs::entity e) {
        // Label formatted into the frame allocator: scratch memory that is free again next frame.
        char* label = GetApp().GetFrameAllocator().AllocateArray<char>(128);
        const Sage::Name* name = e.try_get<Sage::Name>();
        const Sage::Guid guid = m_scene->GetGuid(e);
        if (label) std::snprintf(label, 128, "%s##%s", (name && !name->value.empty()) ? name->value.c_str() : "(unnamed)", guid.ToString().c_str());

        const std::vector<flecs::entity> children = m_scene->Children(e);
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (children.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
        if (guid == m_selected) flags |= ImGuiTreeNodeFlags_Selected;

        const bool open = ImGui::TreeNodeEx(label ? label : "?", flags);
        if (ImGui::IsItemClicked()) m_selected = guid;
        if (open) {
            for (flecs::entity c : children) DrawNode(c);
            ImGui::TreePop();
        }
    }

    // Generic inspector: walks the reflection registry, no per-component UI code.
    void DrawInspector() {
        flecs::entity e = m_scene->FindByGuid(m_selected);
        if (e.id() == 0) { ImGui::TextDisabled("Select an entity"); return; }

        ImGui::Text("GUID %s", m_selected.ToString().c_str());
        for (const Sage::ComponentInfo& info : Sage::ComponentRegistry::Get().All()) {
            if (!info.has(e)) continue;
            ImGui::PushID(info.name.c_str());
            if (ImGui::CollapsingHeader(info.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                void* data = info.access(e);
                bool changed = false;
                for (const Sage::FieldDesc& f : info.fields) changed |= DrawFieldEditor(f, data);
                if (changed) info.modified(e);
            }
            ImGui::PopID();
        }

        if (const Sage::WorldTransform* w = e.try_get<Sage::WorldTransform>())
            ImGui::Text("World position  %.2f  %.2f  %.2f", w->matrix[3][0], w->matrix[3][1], w->matrix[3][2]);
    }

    void DrawSystemsPanel() {
        ImGui::SetNextWindowPos(ImVec2(400, 20), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(320, 250), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Runtime")) {
            Sage::JobSystem& jobs = GetApp().GetJobs();
            ImGui::Text("Jobs: %u workers, %llu executed", jobs.WorkerCount(), static_cast<unsigned long long>(jobs.JobsExecuted()));
            if (ImGui::Button("Parallel test (20M sqrt)")) RunParallelTest(jobs);
            if (!m_jobResult.empty()) ImGui::TextWrapped("%s", m_jobResult.c_str());

            ImGui::Separator();
            Sage::FrameAllocator& frame = GetApp().GetFrameAllocator();
            ImGui::Text("Frame allocator: %zu B used (peak %zu B of %zu KB)", frame.Used(), frame.PeakUsed(), frame.Capacity() / 1024);

            ImGui::Separator();
            Sage::AssetManager& assets = GetApp().GetAssets();
            ImGui::Text("Assets: %zu in %s", assets.AssetCount(), assets.Root().filename().string().c_str());
            for (const Sage::AssetInfo& a : assets.List()) ImGui::BulletText("%s  %.8s", a.path.generic_string().c_str(), a.guid.ToString().c_str());
        }
        ImGui::End();
    }

    void RunParallelTest(Sage::JobSystem& jobs) {
        using Clock = std::chrono::steady_clock;
        const uint32_t n = 20'000'000;
        std::vector<float> data(n);

        auto work = [&](uint32_t begin, uint32_t end) {
            for (uint32_t i = begin; i < end; ++i) data[i] = std::sqrt(static_cast<float>(i));
        };

        auto t0 = Clock::now();
        work(0, n);
        const double single = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

        t0 = Clock::now();
        jobs.ParallelFor(n, 1 << 16, work);
        const double parallel = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

        char text[160];
        std::snprintf(text, sizeof(text), "single thread %.1f ms, %u workers %.1f ms (%.1fx)", single,
                      jobs.WorkerCount(), parallel, parallel > 0.0 ? single / parallel : 0.0);
        m_jobResult = text;
    }

    std::unique_ptr<Sage::Scene> m_scene;
    std::filesystem::path m_scenePath;
    Sage::Guid m_selected;
    std::vector<flecs::entity> m_pendingDelete;
    std::string m_status = "Ready";
    std::string m_jobResult;
    uint32_t m_listener = 0;
    bool m_animate = true;
    bool m_reloadRequested = false;
    bool m_ignoreNextChange = false;
};