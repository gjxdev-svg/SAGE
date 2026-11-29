#pragma once

#include "Application.h"
#include "Layer.h"

#include "Core/Log.h"
#include "Game/DefaultLevel.h"
#include "Game/PlaceholderArt.h"
#include "Profiler.h"
#include "Physics2D/Physics2D.h"
#include "Renderer2D/Font.h"
#include "Renderer2D/Renderer2D.h"
#include "Renderer2D/SpriteSystem.h"
#include "Renderer2D/TextureLibrary.h"
#include "Scene/Camera2D.h"
#include "Scene/Components2D.h"
#include "Scene/Scene.h"
#include "Scene/Tilemap.h"
#include "Scripting/ScriptEngine.h"
#include "UI/EditorContext.h"
#include "UI/EditorPanels.h"
#include "UI/EditorShell.h"
#include "UI/Profiler2DPanel.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

// ----------------------------------------------------------------------------
//  Phase 4 test game: the engine side of a small platformer. The GAME RULES are C#: Scripts/GameScripts/Platformer.cs.
//    C++ (this file): tilemap level -> Box2D static colliders, Renderer2D batching, SpriteSystem, Physics2D step,
//                     input action bindings, hot reload of the level file, ImGui panels, collider debug drawing.
//    C#  (Platformer.cs): spawning from level symbols, movement, jump feel, coins, goal, death, camera, HUD, crate rain.
//  Phase 5 (started): the EditorShell (dockspace, menus, panel registry, undo/redo stack, suggestions inbox) is drawn in OnUI,
//  and the game is rendered only inside the free area of the dockspace (EditorShell::GameViewport).
//  Keys: A/D or arrows move, Space/W/Up jump, R restart, F1 colliders, F2 crate rain, F3 stats.
//  Rebuild the C# project while the game runs (cmake --build ... --target SageScripts) and it hot reloads.
// ----------------------------------------------------------------------------

class PlatformerGame : public Layer {
public:
    PlatformerGame() : Layer("Platformer") {}

    void OnAttach() override {
        Application& app = GetApp();
        RHI::Device& device = app.GetDevice();
        Sage::AssetManager& assets = app.GetAssets();

        // Image assets (png / jpg / bmp / tga) become texture assets, hot-reloaded like everything else.
        auto factory = [&device] { return std::make_shared<TextureAsset>(&device); };
        for (const char* ext : { ".png", ".jpg", ".jpeg", ".bmp", ".tga" }) assets.RegisterLoader(ext, factory);

        m_renderer = std::make_unique<Renderer2D>(device);
        m_textures = std::make_unique<TextureLibrary>(&assets);

        m_atlas = std::make_shared<TextureAsset>(&device);
        const std::vector<uint8_t> atlasPixels = PlaceholderArt::BuildAtlas();
        m_atlas->CreateFromPixels(device, PlaceholderArt::kAtlasWidth, PlaceholderArt::kAtlasHeight,
            atlasPixels.data(), /*pixelated=*/true, "Placeholder atlas");
        m_textures->Register(AtlasGuid(), m_atlas);

        const std::filesystem::path fontPath = assets.Root() / "Fonts" / "Roboto-Medium.ttf";
        m_fontLoaded = m_font.Load(device, fontPath, 48.0f);
        if (!m_fontLoaded) SAGE_LOG_WARN("HUD text disabled: copy Roboto-Medium.ttf to %s", fontPath.string().c_str());

        RegisterInput(app.GetInput());

        // Editor shell. The suggestions inbox is stored next to the Assets folder (<repo>/Suggestions/suggestions.json)
        // so it survives restarts and is tracked in Git.
        m_editor = std::make_unique<Sage::EditorShell>((assets.Root() / "..").lexically_normal() / "Suggestions" / "suggestions.json");
        m_editor->DeclarePlannedPanel("Scene View", "The scene rendered inside the editor, with camera controls and gizmos.");

        // The level is a plain text file next to the other assets. Edit it while the game runs.
        const std::filesystem::path levelPath = assets.Root() / "Levels" / "level1.txt";
        if (!std::filesystem::exists(levelPath)) {
            std::error_code ec;
            std::filesystem::create_directories(levelPath.parent_path(), ec);
            std::ofstream(levelPath, std::ios::binary) << kDefaultLevelText;
        }
        assets.Poll();
        m_levelGuid = assets.GetGuid("Levels/level1.txt");
        m_levelAsset = assets.Load<Sage::TextAsset>(m_levelGuid);
        m_listener = assets.AddListener([this](const Sage::AssetEvent& e) {
            if (e.type == Sage::AssetEventType::Changed && e.guid == m_levelGuid) m_reloadLevel = true;
            });

        m_scene = std::make_unique<Sage::Scene>();
        m_sprites = std::make_unique<SpriteSystem>(*m_scene);

        // Editor panels. The game runs live in this scene, so the panels use Play mode for now: changes apply directly
        // and are not undoable. Undo snapshots rebuild the whole scene from the registered components, which would drop
        // the C# Script component and the Box2D bodies. Switch to EditorMode::Edit once there is a real Play/Stop.
        m_editorCtx.scene = m_scene.get();
        m_editorCtx.commands = &m_editor->Commands();
        m_editorCtx.assets = &assets;
        m_editorCtx.mode = Sage::EditorMode::Play;
        m_editor->RegisterPanel("Hierarchy", [this] { Sage::DrawHierarchyPanel(m_editorCtx); }, true);
        m_editor->RegisterPanel("Inspector", [this] { Sage::DrawInspectorPanel(m_editorCtx); }, true);
        m_editor->RegisterPanel("Asset Browser", [this] { Sage::DrawAssetBrowserPanel(m_editorCtx); }, true);

        // State shared with the C# scripts.
        m_ctx.camera = &m_camera;
        m_ctx.level = &m_level;
        m_ctx.renderer = m_renderer.get();
        m_ctx.font = &m_font;
        m_ctx.atlas = AtlasGuid();

        // C# scripting. The game DLL is built by the SageScripts CMake target into SAGE_SCRIPT_DIR.
        const std::filesystem::path scriptDir = SAGE_SCRIPT_DIR;
        Sage::ScriptEngineConfig cfg;
        cfg.runtimeConfig = scriptDir / "SageScriptCore.runtimeconfig.json";
        cfg.coreAssembly = scriptDir / "SageScriptCore.dll";
        cfg.gameAssembly = scriptDir / "GameScripts.dll";

        m_scripts = std::make_unique<Sage::ScriptEngine>(*m_scene, app.GetInput());
        m_scripts->SetGameContext(&m_ctx);
        m_scripts->SetReloadHandler([this] {   // C# was rebuilt: restart the level so the new scripts spawn into a clean world
            if (!(m_levelAsset && LoadLevel(m_levelAsset->text))) LoadLevel(kDefaultLevelText);
            });
        if (!m_scripts->Start(cfg)) SAGE_LOG_ERROR("The game rules are C# scripts, and scripting did not start: nothing will move");

        if (!LoadLevel(m_levelAsset ? m_levelAsset->text : std::string(kDefaultLevelText)))
            LoadLevel(kDefaultLevelText);
    }

    void OnDetach() override {
        GetApp().GetAssets().RemoveListener(m_listener);
        m_editor.reset();
        m_scripts.reset();    // first: runs OnDestroy on the scripts while the scene and physics still exist
        m_sprites.reset();
        m_physics.reset();
        m_scene.reset();
        m_levelAsset.reset();
        m_textures.reset();
        m_renderer.reset();
        m_atlas.reset();
    }

    void OnUpdate(float dt) override {
        SAGE_ZONE_N("Game update");
        RHI::Device& device = GetApp().GetDevice();
        const GameArea area = ComputeGameArea(static_cast<float>(device.GetBackbufferWidth()),
            static_cast<float>(device.GetBackbufferHeight()));
        m_ctx.screenWidth = area.w;   // the scripts size the camera and the HUD from the game area, not the whole window
        m_ctx.screenHeight = area.h;
        m_ctx.pixelDensity = SDL_GetWindowPixelDensity(GetApp().GetWindow());

        if (m_reloadLevel) {
            m_reloadLevel = false;
            if (m_levelAsset && LoadLevel(m_levelAsset->text)) m_status = "Level reloaded from disk";
        }
        if (m_ctx.restartRequested) {    // set by the script (R key) or the ImGui button; done here, never inside a script call
            m_ctx.restartRequested = false;
            if (m_levelAsset) LoadLevel(m_levelAsset->text);
        }

        if (m_scripts) m_scripts->Update(dt);   // starts the Platformer script after a (re)load, then runs OnUpdate
        m_scene->UpdateTransforms();
    }

    // Physics at a fixed 60 Hz, then the scripts react: they read fresh contacts / grounded state and set velocities.
    void OnFixedUpdate(float dt) override {
        if (!m_physics) return;
        SAGE_ZONE_N("Game fixed update");
        m_physics->Update(dt);
        if (m_scripts) m_scripts->FixedUpdate(dt);
    }

    void OnRender(float) override {
        RHI::CommandList* cmd = GetApp().GetCommandList();
        if (!cmd || !m_renderer || !m_renderer->IsValid()) return;
        SAGE_ZONE_N("Game render");

        RHI::Device& device = GetApp().GetDevice();
        const GameArea area = ComputeGameArea(static_cast<float>(device.GetBackbufferWidth()),
            static_cast<float>(device.GetBackbufferHeight()));
        m_ctx.screenWidth = area.w;
        m_ctx.screenHeight = area.h;

        // Restricts everything drawn afterwards to the game area (top-left origin, pixels). Set after Renderer2D::Begin so
        // nothing in Begin can reset it.
        auto applyArea = [&] {
            RHI::Viewport vp;
            vp.x = area.x; vp.y = area.y; vp.width = area.w; vp.height = area.h;
            cmd->SetViewport(vp);

            RHI::Rect scissor{};
            scissor.x = static_cast<decltype(scissor.x)>(area.x);
            scissor.y = static_cast<decltype(scissor.y)>(area.y);
            scissor.width = static_cast<decltype(scissor.width)>(area.w);
            scissor.height = static_cast<decltype(scissor.height)>(area.h);
            cmd->SetScissor(scissor);
            };

        m_renderer->BeginFrame();

        RHI::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = device.GetBackbuffer();
        pass.colors[0].clearColor[0] = 0.18f; pass.colors[0].clearColor[1] = 0.36f;
        pass.colors[0].clearColor[2] = 0.62f; pass.colors[0].clearColor[3] = 1.0f;
        cmd->BeginRenderPass(pass);

        // world
        m_renderer->Begin(*cmd, m_camera, area.w, area.h);
        applyArea();
        m_renderer->DrawTilemap(m_level.tilemap, *m_atlas, PlaceholderArt::kColumns, PlaceholderArt::kRows,
            Sage::Vec2(0, 0), 1.0f, 0);
        m_sprites->Submit(*m_renderer, *m_textures);
        if (m_ctx.debugDraw) DrawColliders();
        m_renderer->End();

        // HUD in pixels, laid out inside the game area: drawn by the C# scripts (OnRender)
        if (m_fontLoaded && m_scripts) {
            m_renderer->Begin(*cmd, Sage::Camera2D::Screen(area.w, area.h), area.w, area.h);
            applyArea();
            m_scripts->Render();
            m_renderer->End();
        }

        cmd->EndRenderPass();
    }

    void OnUI() override {
        if (!ImGui::GetCurrentContext() || !m_renderer || !m_physics) return;

        if (m_editor) m_editor->Draw();   // dockspace, menu bar, registered panels, suggestions inbox

        ImGui::SetNextWindowPos(ImVec2(20, 140), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(320, 190), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Platformer")) {
            ImGui::Text("Coins %d/%d   Deaths %d   Time %.1f s", m_ctx.coins, m_ctx.coinsTotal, m_ctx.deaths, m_ctx.time);
            ImGui::TextDisabled("%s", m_status.c_str());
            if (!m_scripts || !m_scripts->IsReady())
                ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "C# scripting is not running: build the SageScripts target");
            if (!m_fontLoaded) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "No HUD font: copy Roboto-Medium.ttf into Assets/Fonts/");
            ImGui::Checkbox("Draw colliders (F1)", &m_ctx.debugDraw);
            if (ImGui::Button("Crate rain (F2)")) m_ctx.crateRainRequested = true;
            ImGui::SameLine();
            if (ImGui::Button("Restart (R)")) m_ctx.restartRequested = true;
            ImGui::TextWrapped("Edit Assets/Levels/level1.txt while the game runs: it reloads when you save. "
                "Rebuild Scripts/GameScripts and the C# rules reload too.");
        }
        ImGui::End();

        m_profiler.Record(static_cast<float>(GetApp().GetTime().delta * 1000.0), m_renderer->GetStats(), m_physics->Stats());
        m_profiler.Draw();
    }

private:
    static constexpr float kGravity = -25.0f;

    static Sage::Guid AtlasGuid() { return Sage::Guid{ 0x5341474500000001ull, 0x41544c4153000001ull }; }

    // The part of the window the game is drawn into, in framebuffer pixels (top-left origin).
    struct GameArea { float x, y, w, h; };

    // The free area in the middle of the editor dockspace. Without an editor (or before its first layout) it is the whole window.
    GameArea ComputeGameArea(float backW, float backH) const {
        GameArea a{ 0.0f, 0.0f, std::max(1.0f, backW), std::max(1.0f, backH) };
        if (!m_editor) return a;

        const Sage::ViewportRect& v = m_editor->GameViewport();
        if (!v.valid) return a;

        a.x = std::clamp(std::floor(v.x), 0.0f, backW - 1.0f);
        a.y = std::clamp(std::floor(v.y), 0.0f, backH - 1.0f);
        a.w = std::clamp(std::floor(v.w), 1.0f, backW - a.x);
        a.h = std::clamp(std::floor(v.h), 1.0f, backH - a.y);
        return a;
    }

    // Actions are bound here; the C# scripts look them up by name (Input.GetAxis("Game.Move") ...).
    void RegisterInput(InputManager& input) {
        const InputManager::ActionId move = input.RegisterAction("Game.Move");
        const InputManager::ActionId jump = input.RegisterAction("Game.Jump");
        const InputManager::ActionId restart = input.RegisterAction("Game.Restart");
        const InputManager::ActionId debug = input.RegisterAction("Game.Debug");
        const InputManager::ActionId crates = input.RegisterAction("Game.Crates");

        input.BindAction(move, InputBinding::Key(SDL_SCANCODE_A, -1.0f));
        input.BindAction(move, InputBinding::Key(SDL_SCANCODE_D, +1.0f));
        input.BindAction(move, InputBinding::Key(SDL_SCANCODE_LEFT, -1.0f));
        input.BindAction(move, InputBinding::Key(SDL_SCANCODE_RIGHT, +1.0f));
        input.BindAction(move, InputBinding::GamepadAxis(SDL_GAMEPAD_AXIS_LEFTX));
        input.BindAction(move, InputBinding::GamepadButton(SDL_GAMEPAD_BUTTON_DPAD_LEFT, -1.0f));
        input.BindAction(move, InputBinding::GamepadButton(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, +1.0f));

        input.BindAction(jump, InputBinding::Key(SDL_SCANCODE_SPACE));
        input.BindAction(jump, InputBinding::Key(SDL_SCANCODE_W));
        input.BindAction(jump, InputBinding::Key(SDL_SCANCODE_UP));
        input.BindAction(jump, InputBinding::GamepadButton(SDL_GAMEPAD_BUTTON_SOUTH));

        input.BindAction(restart, InputBinding::Key(SDL_SCANCODE_R));
        input.BindAction(restart, InputBinding::GamepadButton(SDL_GAMEPAD_BUTTON_START));
        input.BindAction(debug, InputBinding::Key(SDL_SCANCODE_F1));
        input.BindAction(crates, InputBinding::Key(SDL_SCANCODE_F2));
    }

    // ---- level -------------------------------------------------------------------------------------------------
    // Parses the level, rebuilds the physics world and its static colliders, and creates the one entity that carries
    // the C# game script. Everything else (player, coins, spikes ...) is spawned by Platformer.OnStart.
    bool LoadLevel(const std::string& text) {
        Sage::Level level;
        std::string error;
        if (!Sage::ParseLevel(text, level, &error)) {
            m_status = "Level error: " + error;   // the running level stays as it was
            SAGE_LOG_ERROR("%s", m_status.c_str());
            return false;
        }

        if (m_scripts) m_scripts->SetPhysics(nullptr);
        m_physics.reset();        // destroys its Box2D world and bodies
        m_scene->Clear();         // the old controller dies; the script engine stops its script on the next Update
        if (m_editor) m_editor->Commands().Clear();   // undo steps would point at entities that no longer exist
        m_physics = std::make_unique<Sage::Physics2D>(*m_scene, Sage::Vec2(0.0f, kGravity));
        if (m_scripts) m_scripts->SetPhysics(m_physics.get());

        m_level = std::move(level);
        m_tileBoxes.clear();
        Sage::MergeSolidTiles(m_level.tilemap, 1.0f, m_tileBoxes);   // thousands of tiles -> a few dozen boxes
        m_physics->CreateStaticBoxes(m_tileBoxes);

        m_ctx.coins = m_ctx.coinsTotal = m_ctx.deaths = 0;
        m_ctx.time = 0.0f;

        flecs::entity controller = m_scene->CreateEntity("GameController");
        Sage::Script script;
        script.className = "Platformer";
        controller.set<Sage::Script>(script);

        m_scene->UpdateTransforms();
        m_status = "Level loaded: " + std::to_string(m_level.tilemap.width) + "x" + std::to_string(m_level.tilemap.height) +
            " tiles, " + std::to_string(m_tileBoxes.size()) + " collision boxes";
        return true;
    }

    // ---- drawing --------------------------------------------------------------------------------------------------------
    void DrawColliders() {
        const Sage::Vec4 green(0.2f, 1.0f, 0.3f, 1), yellow(1.0f, 0.9f, 0.2f, 1);
        for (const Sage::Rect2D& r : m_tileBoxes)
            m_renderer->DrawRect(r.center, r.halfSize * 2.0f, 0.0f, 0.05f, green, 20);

        m_scene->World().each([&](const Sage::RigidBody2D& rb, const Sage::BoxCollider2D& col, const Sage::WorldTransform& wt) {
            const float angle = std::atan2(wt.matrix[0][1], wt.matrix[0][0]);
            const float c = std::cos(angle), s = std::sin(angle);
            const Sage::Vec2 centre(wt.matrix[3][0] + c * col.offset.x - s * col.offset.y,
                wt.matrix[3][1] + s * col.offset.x + c * col.offset.y);
            m_renderer->DrawRect(centre, col.size, angle, 0.04f, rb.type == 0 ? green : yellow, 20);
            });
    }

    std::unique_ptr<Renderer2D>     m_renderer;
    std::unique_ptr<TextureLibrary> m_textures;
    std::shared_ptr<TextureAsset>   m_atlas;
    Font                            m_font;
    bool                            m_fontLoaded = false;

    std::unique_ptr<Sage::Scene>        m_scene;
    std::unique_ptr<Sage::Physics2D>    m_physics;
    std::unique_ptr<SpriteSystem>       m_sprites;
    std::unique_ptr<Sage::ScriptEngine> m_scripts;
    std::unique_ptr<Sage::EditorShell>  m_editor;
    Sage::EditorContext                 m_editorCtx;     // what the editor panels edit (separate from m_ctx, the script context)
    Profiler2DPanel                     m_profiler;

    std::shared_ptr<Sage::TextAsset> m_levelAsset;
    Sage::Guid                       m_levelGuid;
    uint32_t                         m_listener = 0;
    bool                             m_reloadLevel = false;

    Sage::Level                      m_level;
    std::vector<Sage::Rect2D>        m_tileBoxes;

    Sage::Camera2D                   m_camera;        // driven by the C# script through the native camera API
    Sage::ScriptGameContext          m_ctx;           // shared with the C# scripts
    std::string                      m_status = "Starting";
};