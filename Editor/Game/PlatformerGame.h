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
#include "Scene/SceneSerializer.h"
#include "Scene/ScriptComponent.h"
#include "Scene/Tilemap.h"
#include "Scripting/ScriptEngine.h"
#include "UI/EditorContext.h"
#include "UI/EditorPanels.h"
#include "UI/EditorShell.h"
#include "UI/InputActionsPanel.h"
#include "UI/Profiler2DPanel.h"
#include "UI/ScriptBuild.h"
#include "UI/ScriptEditorPanel.h"
#include "UI/VisualScriptPanel.h"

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
//                     input action bindings, hot reload of the level file, collider debug drawing.
//    C#  (Platformer.cs): spawning from level symbols, movement, jump feel, coins, goal, death, camera, HUD, crate rain.
//  Phase 5: the editor. Panels (Hierarchy, Inspector, Project, Console, Scene, Game, Script Editor, Visual Scripting,
//  Input Actions) are registered with the EditorShell. The Scene and Game panels show offscreen render targets.
//
//  PLAY MODE: the game does nothing until you press Play (menu bar). Play takes a snapshot of the scene, starts the C#
//  scripts and physics; Stop throws everything the game made away and restores the snapshot, so what you edited in the
//  Hierarchy / Inspector while stopped is kept, and what happened while playing is not.
//  Controls live in Scripts/GameScripts/controls.input (Window > Input Actions). Defaults: A/D or arrows move,
//  Space/W/Up jump, R restart, F1 colliders, F2 crate rain.
//  The keyboard only reaches the game while the Game panel has focus (Play focuses it; click it to focus it again).
// ----------------------------------------------------------------------------

class PlatformerGame : public Layer {
public:
    PlatformerGame() : Layer("Platformer") {}

    void OnAttach() override {
        Application& app = GetApp();
        RHI::Device& device = app.GetDevice();
        Sage::AssetManager& assets = app.GetAssets();

        // Everything that is logged (engine, scripts, builds) also goes to the Console panel and, as before, to stderr.
        Sage::Log::SetSink([this](Sage::LogLevel level, const std::string& line) {
            std::fprintf(stderr, "%s\n", line.c_str());
            m_console.Add(level, line);
            });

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

        // Editor shell. The suggestions inbox is stored next to the Assets folder (<repo>/Suggestions/suggestions.json)
        // so it survives restarts and is tracked in Git.
        m_repoRoot = (assets.Root() / "..").lexically_normal();
        m_editor = std::make_unique<Sage::EditorShell>(m_repoRoot / "Suggestions" / "suggestions.json");

        // Window > Input Actions edits Scripts/GameScripts/controls.input and binds its actions in the engine.
        // The scripts look the actions up by name (Actions.Jump, Pressed("Jump") ...), so this panel must exist.
        m_inputActions = std::make_unique<Sage::InputActionsPanel>(app.GetInput(), *m_editor, SAGE_CONTROLS_FILE, fontPath);
        m_editor->RegisterPanel("Input Actions", [this] { m_inputActions->Draw(); });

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

        // State shared with the C# scripts.
        m_ctx.camera = &m_camera;
        m_ctx.level = &m_level;
        m_ctx.renderer = m_renderer.get();
        m_ctx.font = &m_font;
        m_ctx.atlas = AtlasGuid();

        // C# scripting. The game DLL is built into SAGE_SCRIPT_DIR (by the SageScripts CMake target or the Build button).
        const std::filesystem::path scriptDir = SAGE_SCRIPT_DIR;
        Sage::ScriptEngineConfig cfg;
        cfg.runtimeConfig = scriptDir / "SageScriptCore.runtimeconfig.json";
        cfg.coreAssembly = scriptDir / "SageScriptCore.dll";
        cfg.gameAssembly = scriptDir / "GameScripts.dll";

        m_scripts = std::make_unique<Sage::ScriptEngine>(*m_scene, app.GetInput());
        m_scripts->SetGameContext(&m_ctx);
        m_scripts->SetReloadHandler([this] {   // C# was rebuilt: restart the run so the new scripts spawn into a clean world
            if (m_inputActions) m_inputActions->ApplySaved();   // the saved file wins over the keys built into the older scripts
            if (m_playing) RestoreScene(/*stopScripts=*/false);
            });
        if (!m_scripts->Start(cfg)) SAGE_LOG_ERROR("The game rules are C# scripts, and scripting did not start: nothing will move");
        m_inputActions->ApplySaved();

        if (!LoadLevel(m_levelAsset ? m_levelAsset->text : std::string(kDefaultLevelText)))
            LoadLevel(kDefaultLevelText);
        CreateController();

        // Editor panels. While stopped the editor is in Edit mode (undo / redo work); while playing, changes apply
        // directly and are discarded on Stop.
        m_editorCtx.scene = m_scene.get();
        m_editorCtx.commands = &m_editor->Commands();
        m_editorCtx.assets = &assets;
        m_editorCtx.mode = Sage::EditorMode::Edit;

        const std::filesystem::path scriptsDir = m_repoRoot / "Scripts" / "GameScripts";
        m_scriptEditor = std::make_unique<Sage::ScriptEditorPanel>(scriptsDir);
        m_visual = std::make_unique<Sage::VisualScriptPanel>(scriptsDir);
        m_scriptEditor->onBuild = [this] { BuildScripts(); };
        m_scriptEditor->isBuilding = [this] { return m_build.IsRunning(); };
        m_visual->onBuild = [this] { BuildScripts(); };
        m_visual->isBuilding = [this] { return m_build.IsRunning(); };
        m_visual->onGenerated = [this](const std::filesystem::path& file) { m_scriptEditor->Reload(file); };
        m_visual->onOpenCode = [this](const std::filesystem::path& file) {
            m_scriptEditor->Open(file);
            m_editor->OpenPanel("Script Editor", "Visual Scripting");
            ImGui::SetWindowFocus("Script Editor");
            };
        m_visual->onAttach = [this](const std::string& className) {
            flecs::entity e = m_scene->FindByGuid(m_editorCtx.selected);
            if (e.id() == 0) return false;
            Sage::Script script;
            script.className = className;
            if (m_editorCtx.Editing()) {
                const Sage::ComponentInfo* info = Sage::ComponentRegistry::Get().Find("Script");
                nlohmann::json before = nlohmann::json::object(), after = { { "className", className } };
                if (info && info->has(e) && info->toJson(e, before)) { /* before filled */ }
                else before = { { "className", "" } };
                m_editorCtx.SetComponent(m_editorCtx.selected, "Script", before, after, "Attach Script");
                Sage::EndEditorGesture();
            }
            e.set<Sage::Script>(script);
            return true;
            };

        constexpr int kViewFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        m_editor->RegisterPanel("Hierarchy", [this] { Sage::DrawHierarchyPanel(m_editorCtx); }, true);
        m_editor->RegisterPanel("Inspector", [this] { Sage::DrawInspectorPanel(m_editorCtx); }, true);
        m_editor->RegisterPanel("Project", [this] { Sage::DrawAssetBrowserPanel(m_editorCtx); }, true);
        m_editor->RegisterPanel("Console", [this] { m_console.Draw(); }, true);
        m_editor->RegisterPanel("Scene", [this] { DrawSceneView(); }, true, kViewFlags, /*noPadding=*/true);
        m_editor->RegisterPanel("Game", [this] { DrawGameView(); }, true, kViewFlags, /*noPadding=*/true);
        m_editor->RegisterPanel("Visual Scripting", [this] { m_visual->Draw(); }, true, ImGuiWindowFlags_NoScrollbar);
        m_editor->RegisterPanel("Script Editor", [this] { m_scriptEditor->Draw(); }, true, ImGuiWindowFlags_NoScrollbar);
        m_editor->RegisterPanel("Platformer", [this] { DrawGameInfo(); }, true);
        m_editor->RegisterPanel("2D Profiler", [this] { m_profiler.DrawContents(); }, false);
        m_editor->SetMenuBarWidget([this] { DrawPlayControls(); });
    }

    void OnDetach() override {
        GetApp().GetAssets().RemoveListener(m_listener);
        Sage::Log::SetSink(nullptr);   // the console is about to go away
        m_inputActions.reset();
        m_editor.reset();
        m_scripts.reset();    // first: runs OnDestroy on the scripts while the scene and physics still exist
        m_sprites.reset();
        m_physics.reset();
        m_scene.reset();
        m_levelAsset.reset();
        m_textures.reset();
        m_renderer.reset();
        m_atlas.reset();
        m_sceneRT.reset();
        m_gameRT.reset();
        m_retired.clear();
    }

    void OnUpdate(float dt) override {
        SAGE_ZONE_N("Game update");
        PollBuild();
        GiveGameTheKeyboard();

        // The scripts size the camera and the HUD from the Game panel (pixels), not from the whole window.
        m_ctx.screenWidth = m_gameView.w > 1.0f ? m_gameView.w : 1280.0f;
        m_ctx.screenHeight = m_gameView.h > 1.0f ? m_gameView.h : 720.0f;
        m_ctx.pixelDensity = SDL_GetWindowPixelDensity(GetApp().GetWindow());

        if (m_reloadLevel) {
            m_reloadLevel = false;
            if (m_levelAsset && LoadLevel(m_levelAsset->text)) {
                if (m_playing) RestoreScene(/*stopScripts=*/true);
                m_status = "Level reloaded from disk";
            }
        }
        if (m_ctx.restartRequested) {    // set by the script (R key) or the Platformer panel; done here, never inside a script call
            m_ctx.restartRequested = false;
            if (m_playing) RestoreScene(/*stopScripts=*/true);
        }

        if (m_playing) {
            constexpr float kStepDt = 1.0f / 60.0f;
            if (!m_paused) {
                if (m_scripts) m_scripts->Update(dt);   // starts the Platformer script after a (re)load, then runs OnUpdate
            }
            else if (m_stepRequested) {               // one frame while paused
                if (m_physics) {
                    m_physics->Update(kStepDt);
                    if (m_scripts) m_scripts->FixedUpdate(kStepDt);
                }
                if (m_scripts) m_scripts->Update(kStepDt);
            }
        }
        m_stepRequested = false;
        m_scene->UpdateTransforms();
    }

    // Physics at a fixed 60 Hz, then the scripts react: they read fresh contacts / grounded state and set velocities.
    void OnFixedUpdate(float dt) override {
        if (!m_physics || !m_playing || m_paused) return;
        SAGE_ZONE_N("Game fixed update");
        GiveGameTheKeyboard();
        m_physics->Update(dt);
        if (m_scripts) m_scripts->FixedUpdate(dt);
    }

    void OnRender(float) override {
        RHI::CommandList* cmd = GetApp().GetCommandList();
        if (!cmd || !m_renderer || !m_renderer->IsValid()) return;
        SAGE_ZONE_N("Game render");

        RHI::Device& device = GetApp().GetDevice();

        // Retired render targets stay alive for a few frames: frames in flight may still read them.
        for (Retired& r : m_retired) ++r.age;
        m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(), [](const Retired& r) { return r.age > 4; }), m_retired.end());

        // The panels say (in OnUI, last frame) which views are on screen and how big they are.
        const bool drawScene = m_sceneView.visible;
        const bool drawGame = m_gameView.visible && m_playing;
        m_sceneView.visible = false;
        m_gameView.visible = false;

        m_renderer->BeginFrame();
        if (drawScene) RenderSceneView(*cmd);
        if (drawGame)  RenderGameView(*cmd);

        // The window itself: a clean background for ImGui (it draws the panels and the two render targets on top).
        RHI::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = device.GetBackbuffer();
        pass.colors[0].clearColor[0] = 0.09f; pass.colors[0].clearColor[1] = 0.09f;
        pass.colors[0].clearColor[2] = 0.10f; pass.colors[0].clearColor[3] = 1.0f;
        cmd->BeginRenderPass(pass);
        cmd->EndRenderPass();
    }

    void OnUI() override {
        if (!ImGui::GetCurrentContext() || !m_renderer || !m_physics) return;

        if (m_inputActions) m_inputActions->Update();   // before EditorShell::Draw, open or not
        if (m_editor) m_editor->Draw();   // dockspace, menu bar, registered panels

        m_profiler.Record(static_cast<float>(GetApp().GetTime().delta * 1000.0), m_renderer->GetStats(), m_physics->Stats());
    }

private:
    static constexpr float kGravity = -25.0f;

    static Sage::Guid AtlasGuid() { return Sage::Guid{ 0x5341474500000001ull, 0x41544c4153000001ull }; }

    // The Game panel is an ImGui window and ImGui keyboard navigation is on, so ImGui "wants" the keyboard whenever a
    // panel has focus and the engine hides the keys from the game. While playing with the Game panel focused (and no
    // text box active) the game gets them. Called before the scripts run, in both OnUpdate and OnFixedUpdate.
    void GiveGameTheKeyboard() {
        if (m_playing && m_gameFocused && ImGui::GetCurrentContext() && !ImGui::GetIO().WantTextInput)
            GetApp().GetInput().SetBlockKeyboard(false);
    }

    // ---- level and play mode ---------------------------------------------------------------------------------------
    // Parses the level and rebuilds the physics world with its static colliders. Entities are not touched.
    bool LoadLevel(const std::string& text) {
        Sage::Level level;
        std::string error;
        if (!Sage::ParseLevel(text, level, &error)) {
            m_status = "Level error: " + error;   // the current level stays as it was
            SAGE_LOG_ERROR("%s", m_status.c_str());
            return false;
        }

        m_level = std::move(level);
        m_tileBoxes.clear();
        Sage::MergeSolidTiles(m_level.tilemap, 1.0f, m_tileBoxes);   // thousands of tiles -> a few dozen boxes
        RebuildPhysics();
        m_sceneCameraFramed = false;

        m_status = "Level loaded: " + std::to_string(m_level.tilemap.width) + "x" + std::to_string(m_level.tilemap.height) +
            " tiles, " + std::to_string(m_tileBoxes.size()) + " collision boxes";
        return true;
    }

    void RebuildPhysics() {
        if (m_scripts) m_scripts->SetPhysics(nullptr);
        m_physics.reset();   // destroys its Box2D world and bodies
        m_physics = std::make_unique<Sage::Physics2D>(*m_scene, Sage::Vec2(0.0f, kGravity));
        if (m_scripts) m_scripts->SetPhysics(m_physics.get());
        m_physics->CreateStaticBoxes(m_tileBoxes);
    }

    // The one entity that carries the C# game script. Everything else (player, coins, spikes ...) is spawned by
    // Platformer.OnStart once the game runs.
    void CreateController() {
        flecs::entity controller = m_scene->CreateEntity("GameController");
        Sage::Script script;
        script.className = "Platformer";
        controller.set<Sage::Script>(script);
        m_scene->UpdateTransforms();
    }

    // Throws away everything the running game created and brings back the scene as it was when Play was pressed.
    // stopScripts: let the script engine run OnDestroy of the old scripts first (not wanted while it reloads its DLL).
    void RestoreScene(bool stopScripts) {
        if (m_restoring) return;
        m_restoring = true;

        if (m_scripts) m_scripts->SetPhysics(nullptr);
        m_physics.reset();
        m_scene->Clear();
        m_physics = std::make_unique<Sage::Physics2D>(*m_scene, Sage::Vec2(0.0f, kGravity));
        if (m_scripts) m_scripts->SetPhysics(m_physics.get());
        m_physics->CreateStaticBoxes(m_tileBoxes);
        if (stopScripts && m_scripts) m_scripts->Update(0.0f);   // the old scripts notice their entities are gone

        std::string error;
        if (!Sage::SceneSerializer::FromJson(*m_scene, m_playSnapshot, &error)) {
            SAGE_LOG_ERROR("Could not restore the scene: %s", error.c_str());
            CreateController();
        }
        m_scene->UpdateTransforms();

        m_ctx.coins = m_ctx.coinsTotal = m_ctx.deaths = 0;
        m_ctx.time = 0.0f;
        m_restoring = false;
    }

    void StartPlay() {
        if (m_playing) return;
        m_playSnapshot = Sage::SceneSerializer::ToJson(*m_scene);   // the scene as authored
        m_ctx.coins = m_ctx.coinsTotal = m_ctx.deaths = 0;
        m_ctx.time = 0.0f;
        m_playing = true;
        m_paused = false;
        m_editorCtx.mode = Sage::EditorMode::Play;
        m_status = "Playing";
        m_gameFocused = true;   // Play focuses the Game panel (below), so the keys work from the first frame
        ImGui::SetWindowFocus("Game");
    }

    void StopPlay() {
        if (!m_playing) return;
        m_playing = false;
        m_paused = false;
        RestoreScene(/*stopScripts=*/true);
        m_editorCtx.mode = Sage::EditorMode::Edit;
        m_editor->Commands().Clear();   // old undo steps may point at entities the run created
        m_status = "Stopped";
        ImGui::SetWindowFocus("Scene");
    }

    // ---- building C# ---------------------------------------------------------------------------------------------
    void BuildScripts() {
        if (m_build.IsRunning()) return;

        std::filesystem::path dotnetRoot;
        if (const char* base = SDL_GetBasePath()) dotnetRoot = std::filesystem::path(base) / "dotnet";
        std::error_code ec;
        const char* exe =
#if defined(_WIN32)
            "dotnet.exe";
#else
            "dotnet";
#endif
        if (!std::filesystem::exists(dotnetRoot / exe, ec)) {
#ifdef SAGE_DOTNET_ROOT
            dotnetRoot = SAGE_DOTNET_ROOT;
#endif
        }
#ifdef CMAKE_BUILD_CONFIG
        const std::string config = CMAKE_BUILD_CONFIG;
#else
        const std::string config = "Debug";
#endif
        std::string error;
        if (m_build.Start(dotnetRoot, m_repoRoot / "Scripts" / "GameScripts" / "GameScripts.csproj", SAGE_SCRIPT_DIR, config, &error)) {
            SAGE_LOG_INFO("Scripts: building GameScripts.csproj ...");
        }
        else {
            SAGE_LOG_ERROR("Scripts: cannot build: %s", error.c_str());
        }
    }

    void PollBuild() {
        Sage::ScriptBuild::Result r;
        if (!m_build.TakeResult(r)) return;
        size_t start = 0;
        while (start < r.output.size()) {
            size_t end = r.output.find('\n', start);
            if (end == std::string::npos) end = r.output.size();
            std::string line = r.output.substr(start, end - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) {
                const bool isError = line.find("error") != std::string::npos;
                const bool isWarn = !isError && line.find("warning") != std::string::npos;
                m_console.Add(isError ? Sage::LogLevel::Error : isWarn ? Sage::LogLevel::Warn : Sage::LogLevel::Info, line);
            }
            start = end + 1;
        }
        if (r.ok) SAGE_LOG_INFO("Scripts: build succeeded in %.1f s%s", r.seconds, m_playing ? " (hot reloading)" : " (loads when you press Play)");
        else      SAGE_LOG_ERROR("Scripts: build FAILED (exit code %d), see the lines above", r.exitCode);
    }

    // ---- menu bar: play / pause / step -----------------------------------------------------------------------------
    enum class Icon { Play, Stop, Pause, Step };

    bool IconButton(const char* id, Icon icon, bool active, bool enabled) {
        const float h = ImGui::GetFrameHeight();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (!enabled) ImGui::BeginDisabled();
        const bool pressed = ImGui::InvisibleButton(id, ImVec2(h * 1.3f, h));
        if (!enabled) ImGui::EndDisabled();
        const bool hovered = ImGui::IsItemHovered();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 q(p.x + h * 1.3f, p.y + h);
        if (active)       dl->AddRectFilled(p, q, IM_COL32(60, 110, 200, 255), 4.0f);
        else if (hovered) dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, 30), 4.0f);

        const ImU32 col = enabled ? IM_COL32(235, 235, 235, 255) : IM_COL32(120, 120, 120, 255);
        const ImVec2 c((p.x + q.x) * 0.5f, (p.y + q.y) * 0.5f);
        const float r = h * 0.28f;
        switch (icon) {
        case Icon::Play:  dl->AddTriangleFilled(ImVec2(c.x - r * 0.8f, c.y - r), ImVec2(c.x - r * 0.8f, c.y + r), ImVec2(c.x + r, c.y), col); break;
        case Icon::Stop:  dl->AddRectFilled(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), col); break;
        case Icon::Pause:
            dl->AddRectFilled(ImVec2(c.x - r, c.y - r), ImVec2(c.x - r * 0.25f, c.y + r), col);
            dl->AddRectFilled(ImVec2(c.x + r * 0.25f, c.y - r), ImVec2(c.x + r, c.y + r), col);
            break;
        case Icon::Step:
            dl->AddTriangleFilled(ImVec2(c.x - r, c.y - r), ImVec2(c.x - r, c.y + r), ImVec2(c.x + r * 0.35f, c.y), col);
            dl->AddRectFilled(ImVec2(c.x + r * 0.55f, c.y - r), ImVec2(c.x + r, c.y + r), col);
            break;
        }
        return pressed && enabled;
    }

    void DrawPlayControls() {
        const float h = ImGui::GetFrameHeight();
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float total = h * 1.3f * 3.0f + spacing * 2.0f;
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + spacing, (ImGui::GetWindowWidth() - total) * 0.5f));

        if (IconButton("##play", m_playing ? Icon::Stop : Icon::Play, m_playing, true)) { if (m_playing) StopPlay(); else StartPlay(); }
        ImGui::SameLine();
        if (IconButton("##pause", Icon::Pause, m_paused, m_playing)) m_paused = !m_paused;
        ImGui::SameLine();
        if (IconButton("##step", Icon::Step, false, m_playing)) { m_paused = true; m_stepRequested = true; }
    }

    // ---- render targets ------------------------------------------------------------------------------------------
    struct Retired { RHI::TexturePtr texture; int age = 0; };

    void EnsureTarget(RHI::TexturePtr& target, uint32_t& cw, uint32_t& ch, uint32_t w, uint32_t h, const char* name) {
        if (target && cw == w && ch == h) return;
        if (target) m_retired.push_back({ std::move(target), 0 });
        RHI::Device& device = GetApp().GetDevice();
        RHI::TextureDesc td;
        td.width = w;
        td.height = h;
        td.format = device.GetBackbufferFormat();   // the Renderer2D pipelines are built for this format
        td.usage = RHI::TextureUsage::RenderTarget | RHI::TextureUsage::Sampled;
        td.name = name;
        target = device.CreateTexture(td);
        cw = w;
        ch = h;
    }

    static ImTextureID TextureId(RHI::Texture* texture) {
        return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(texture));
    }

    struct ViewPanel {
        float w = 0.0f, h = 0.0f;   // size in framebuffer pixels
        bool  visible = false;      // drawn this frame (its tab is open)
    };

    // Reserves the free space of the current panel for a view, remembers its size, returns its top-left corner.
    ImVec2 BeginView(ViewPanel& view, ImVec2& size) {
        size = ImGui::GetContentRegionAvail();
        size.x = std::max(size.x, 8.0f);
        size.y = std::max(size.y, 8.0f);
        const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
        view.w = std::floor(size.x * scale.x);
        view.h = std::floor(size.y * scale.y);
        view.visible = true;
        return ImGui::GetCursorScreenPos();
    }

    // ---- Scene view ----------------------------------------------------------------------------------------------
    void FrameLevel(float aspect) {
        const float w = static_cast<float>(std::max(1, m_level.tilemap.width));
        const float h = static_cast<float>(std::max(1, m_level.tilemap.height));
        m_sceneCamera.position = Sage::Vec2(w * 0.5f, h * 0.5f);
        m_sceneCamera.orthoHeight = std::max(h, w / std::max(aspect, 0.1f)) + 2.0f;
        m_sceneCameraFramed = true;
    }

    flecs::entity PickEntity(Sage::Vec2 world) {
        flecs::entity best{};
        int bestLayer = -1000000;
        for (flecs::entity e : m_scene->AllEntities()) {
            const Sage::Sprite* sprite = e.try_get<Sage::Sprite>();
            const Sage::WorldTransform* wt = e.try_get<Sage::WorldTransform>();
            if (!sprite || !wt) continue;
            const Sage::Vec4 local = glm::inverse(wt->matrix) * Sage::Vec4(world.x, world.y, 0.0f, 1.0f);
            if (std::fabs(local.x) <= sprite->size.x * 0.5f && std::fabs(local.y) <= sprite->size.y * 0.5f && sprite->layer >= bestLayer) {
                best = e;
                bestLayer = sprite->layer;
            }
        }
        return best;
    }

    void MoveSelected(Sage::Vec2 worldDelta) {
        flecs::entity e = m_scene->FindByGuid(m_editorCtx.selected);
        const Sage::ComponentInfo* info = Sage::ComponentRegistry::Get().Find("Transform");
        nlohmann::json before;
        if (e.id() == 0 || !info || !info->toJson(e, before)) return;

        Sage::Vec2 d = worldDelta;   // the world movement, expressed in the parent's space
        const flecs::entity parent = e.parent();
        if (parent.id() != 0) {
            if (const Sage::WorldTransform* pw = parent.try_get<Sage::WorldTransform>()) {
                const Sage::Vec4 v = glm::inverse(pw->matrix) * Sage::Vec4(worldDelta.x, worldDelta.y, 0.0f, 0.0f);
                d = Sage::Vec2(v.x, v.y);
            }
        }
        nlohmann::json after = before;
        after["position"] = nlohmann::json::array({ before["position"][0].get<float>() + d.x,
                                                    before["position"][1].get<float>() + d.y,
                                                    before["position"][2].get<float>() });
        m_editorCtx.SetComponent(m_editorCtx.selected, "Transform", before, after, "Move Entity");
    }

    void DrawSceneView() {
        ImGui::SetCursorPos(ImVec2(ImGui::GetStyle().ItemSpacing.x, ImGui::GetStyle().ItemSpacing.y));
        ImGui::Checkbox("Colliders", &m_ctx.debugDraw);
        ImGui::SameLine();
        ImGui::Checkbox("Grid", &m_showGrid);
        ImGui::SameLine();
        const bool frame = ImGui::Button("Frame level");
        ImGui::SameLine();
        ImGui::TextDisabled("Right / middle drag: pan    Wheel: zoom    Left: select and move%s", m_playing ? "    (playing: edits are discarded on Stop)" : "");
        ImGui::SetCursorPosX(0.0f);

        ImVec2 size;
        const ImVec2 p0 = BeginView(m_sceneView, size);
        if (frame || !m_sceneCameraFramed) FrameLevel(size.x / size.y);

        if (m_sceneRT) ImGui::Image(ImTextureRef(TextureId(m_sceneRT.get())), size);
        else           ImGui::Dummy(size);

        ImGui::SetCursorScreenPos(p0);
        ImGui::InvisibleButton("##sceneinput", size,
            ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        const ImGuiIO& io = ImGui::GetIO();
        const Sage::Vec2 viewport(size.x, size.y);
        const Sage::Vec2 mouse(io.MousePos.x - p0.x, io.MousePos.y - p0.y);

        if (hovered && io.MouseWheel != 0.0f) {   // zoom around the cursor
            const Sage::Vec2 before = m_sceneCamera.ScreenToWorld(mouse, viewport);
            m_sceneCamera.orthoHeight = std::clamp(m_sceneCamera.orthoHeight * std::exp(-io.MouseWheel * 0.12f), 1.0f, 500.0f);
            const Sage::Vec2 after = m_sceneCamera.ScreenToWorld(mouse, viewport);
            m_sceneCamera.position = m_sceneCamera.position + (before - after);
        }
        if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f))) {
            const float perPixel = m_sceneCamera.orthoHeight / size.y;
            m_sceneCamera.position.x -= io.MouseDelta.x * perPixel;
            m_sceneCamera.position.y += io.MouseDelta.y * perPixel;
        }

        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            const flecs::entity hit = PickEntity(m_sceneCamera.ScreenToWorld(mouse, viewport));
            m_editorCtx.selected = hit.id() != 0 ? m_scene->GetGuid(hit) : Sage::Guid{};
            m_movingSelection = hit.id() != 0;
        }
        if (m_movingSelection && active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) &&
            (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
            const float perPixel = m_sceneCamera.orthoHeight / size.y;
            MoveSelected(Sage::Vec2(io.MouseDelta.x * perPixel, -io.MouseDelta.y * perPixel));
        }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_movingSelection) {
            m_movingSelection = false;
            Sage::EndEditorGesture();   // the whole drag is one undo step
        }
    }

    void RenderSceneView(RHI::CommandList& cmd) {
        const uint32_t w = static_cast<uint32_t>(std::max(16.0f, m_sceneView.w));
        const uint32_t h = static_cast<uint32_t>(std::max(16.0f, m_sceneView.h));
        EnsureTarget(m_sceneRT, m_sceneRTW, m_sceneRTH, w, h, "SceneView");
        if (!m_sceneRT) return;

        RHI::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = m_sceneRT.get();
        pass.colors[0].clearColor[0] = 0.15f; pass.colors[0].clearColor[1] = 0.16f;
        pass.colors[0].clearColor[2] = 0.19f; pass.colors[0].clearColor[3] = 1.0f;
        cmd.BeginRenderPass(pass);

        const float fw = static_cast<float>(w), fh = static_cast<float>(h);
        m_renderer->Begin(cmd, m_sceneCamera, fw, fh);
        if (m_showGrid) DrawGrid(fw, fh);
        DrawWorld(m_ctx.debugDraw);
        DrawSelection(fh);
        m_renderer->End();
        cmd.EndRenderPass();
    }

    void DrawGrid(float w, float h) {
        const float perPixel = m_sceneCamera.orthoHeight / h;
        const Sage::Camera2D::Bounds b = m_sceneCamera.VisibleBounds(w / h);
        float step = 1.0f;
        while ((b.max.x - b.min.x) / step > 100.0f) step *= 10.0f;   // too dense: use coarser lines

        const Sage::Vec4 minor(1.0f, 1.0f, 1.0f, 0.07f);
        const Sage::Vec4 axisX(0.95f, 0.35f, 0.35f, 0.8f), axisY(0.4f, 0.9f, 0.4f, 0.8f);
        for (int i = static_cast<int>(std::floor(b.min.x / step)); i <= static_cast<int>(std::ceil(b.max.x / step)); ++i) {
            const float x = static_cast<float>(i) * step;
            m_renderer->DrawLine(Sage::Vec2(x, b.min.y), Sage::Vec2(x, b.max.y), perPixel * (i == 0 ? 2.0f : 1.0f), i == 0 ? axisY : minor, -50);
        }
        for (int i = static_cast<int>(std::floor(b.min.y / step)); i <= static_cast<int>(std::ceil(b.max.y / step)); ++i) {
            const float y = static_cast<float>(i) * step;
            m_renderer->DrawLine(Sage::Vec2(b.min.x, y), Sage::Vec2(b.max.x, y), perPixel * (i == 0 ? 2.0f : 1.0f), i == 0 ? axisX : minor, -50);
        }
        const float lw = static_cast<float>(m_level.tilemap.width), lh = static_cast<float>(m_level.tilemap.height);
        m_renderer->DrawRect(Sage::Vec2(lw * 0.5f, lh * 0.5f), Sage::Vec2(lw, lh), 0.0f, perPixel * 2.0f, Sage::Vec4(0.35f, 0.7f, 1.0f, 0.6f), -40);
    }

    void DrawSelection(float h) {
        const flecs::entity e = m_scene->FindByGuid(m_editorCtx.selected);
        if (e.id() == 0) return;
        const Sage::WorldTransform* wt = e.try_get<Sage::WorldTransform>();
        if (!wt) return;

        const float perPixel = m_sceneCamera.orthoHeight / h;
        const Sage::Vec4 orange(1.0f, 0.6f, 0.1f, 1.0f);
        const Sage::Vec2 pos(wt->matrix[3][0], wt->matrix[3][1]);
        if (const Sage::Sprite* sprite = e.try_get<Sage::Sprite>()) {
            const float angle = std::atan2(wt->matrix[0][1], wt->matrix[0][0]);
            const Sage::Vec2 size(sprite->size.x * std::hypot(wt->matrix[0][0], wt->matrix[0][1]),
                sprite->size.y * std::hypot(wt->matrix[1][0], wt->matrix[1][1]));
            m_renderer->DrawRect(pos, size, angle, perPixel * 2.5f, orange, 100);
        }
        else {
            const float arm = perPixel * 10.0f;
            m_renderer->DrawLine(Sage::Vec2(pos.x - arm, pos.y), Sage::Vec2(pos.x + arm, pos.y), perPixel * 2.0f, orange, 100);
            m_renderer->DrawLine(Sage::Vec2(pos.x, pos.y - arm), Sage::Vec2(pos.x, pos.y + arm), perPixel * 2.0f, orange, 100);
        }
    }

    // ---- Game view -----------------------------------------------------------------------------------------------
    void DrawGameView() {
        m_gameFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

        ImVec2 size;
        const ImVec2 p0 = BeginView(m_gameView, size);

        if (m_playing && m_gameRT) {
            ImGui::Image(ImTextureRef(TextureId(m_gameRT.get())), size);
        }
        else {
            ImGui::Dummy(size);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(24, 24, 27, 255));
            const char* msg = m_playing ? "Starting..." : "The game is not running.  Press Play (top of the window) to start it.";
            const ImVec2 ts = ImGui::CalcTextSize(msg);
            dl->AddText(ImVec2(p0.x + (size.x - ts.x) * 0.5f, p0.y + (size.y - ts.y) * 0.5f), IM_COL32(150, 150, 158, 255), msg);
        }
        if (m_playing && m_paused)
            ImGui::GetWindowDrawList()->AddText(ImVec2(p0.x + 10.0f, p0.y + 8.0f), IM_COL32(255, 210, 90, 255), "Paused  (the step button runs one frame)");
        else if (m_playing && !m_gameFocused)
            ImGui::GetWindowDrawList()->AddText(ImVec2(p0.x + 10.0f, p0.y + 8.0f), IM_COL32(255, 210, 90, 255), "Click here to give the game the keyboard");
    }

    void RenderGameView(RHI::CommandList& cmd) {
        const uint32_t w = static_cast<uint32_t>(std::max(16.0f, m_gameView.w));
        const uint32_t h = static_cast<uint32_t>(std::max(16.0f, m_gameView.h));
        EnsureTarget(m_gameRT, m_gameRTW, m_gameRTH, w, h, "GameView");
        if (!m_gameRT) return;

        const float fw = static_cast<float>(w), fh = static_cast<float>(h);
        m_ctx.screenWidth = fw;
        m_ctx.screenHeight = fh;

        RHI::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = m_gameRT.get();
        pass.colors[0].clearColor[0] = 0.18f; pass.colors[0].clearColor[1] = 0.36f;
        pass.colors[0].clearColor[2] = 0.62f; pass.colors[0].clearColor[3] = 1.0f;
        cmd.BeginRenderPass(pass);

        m_renderer->Begin(cmd, m_camera, fw, fh);   // world
        DrawWorld(m_ctx.debugDraw);
        m_renderer->End();

        if (m_fontLoaded && m_scripts) {            // HUD in pixels: drawn by the C# scripts (OnRender)
            m_renderer->Begin(cmd, Sage::Camera2D::Screen(fw, fh), fw, fh);
            m_scripts->Render();
            m_renderer->End();
        }
        cmd.EndRenderPass();
    }

    // ---- drawing -------------------------------------------------------------------------------------------------
    void DrawWorld(bool colliders) {
        m_renderer->DrawTilemap(m_level.tilemap, *m_atlas, PlaceholderArt::kColumns, PlaceholderArt::kRows,
            Sage::Vec2(0, 0), 1.0f, 0);
        m_sprites->Submit(*m_renderer, *m_textures);
        if (colliders) DrawColliders();
    }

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

    // ---- the "Platformer" panel ----------------------------------------------------------------------------------
    void DrawGameInfo() {
        ImGui::Text("Coins %d/%d   Deaths %d   Time %.1f s", m_ctx.coins, m_ctx.coinsTotal, m_ctx.deaths, m_ctx.time);
        ImGui::TextDisabled("%s", m_status.c_str());
        if (!m_scripts || !m_scripts->IsReady())
            ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "C# scripting is not running: press Build scripts in the Script Editor");
        if (!m_fontLoaded) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "No HUD font: copy Roboto-Medium.ttf into Assets/Fonts/");
        ImGui::Checkbox("Draw colliders (F1)", &m_ctx.debugDraw);
        if (ImGui::Button("Crate rain (F2)")) m_ctx.crateRainRequested = true;
        ImGui::SameLine();
        if (ImGui::Button("Restart (R)")) m_ctx.restartRequested = true;
        if (ImGui::Button("Edit input actions")) m_editor->OpenPanel("Input Actions", "Platformer panel");
        ImGui::TextWrapped("Edit Assets/Levels/level1.txt while the game runs: it reloads when you save.");
    }

    // ---- state ---------------------------------------------------------------------------------------------------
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
    std::unique_ptr<Sage::InputActionsPanel> m_inputActions;
    Sage::EditorContext                 m_editorCtx;     // what the editor panels edit (separate from m_ctx, the script context)
    Sage::ConsoleLog                    m_console;
    std::unique_ptr<Sage::ScriptEditorPanel> m_scriptEditor;
    std::unique_ptr<Sage::VisualScriptPanel> m_visual;
    Sage::ScriptBuild                   m_build;
    Profiler2DPanel                     m_profiler;
    std::filesystem::path               m_repoRoot;

    std::shared_ptr<Sage::TextAsset> m_levelAsset;
    Sage::Guid                       m_levelGuid;
    uint32_t                         m_listener = 0;
    bool                             m_reloadLevel = false;

    Sage::Level                      m_level;
    std::vector<Sage::Rect2D>        m_tileBoxes;

    Sage::Camera2D                   m_camera;        // the game camera, driven by the C# script through the native camera API
    Sage::Camera2D                   m_sceneCamera;   // the editor's Scene view camera
    bool                             m_sceneCameraFramed = false;
    bool                             m_showGrid = true;
    bool                             m_movingSelection = false;
    Sage::ScriptGameContext          m_ctx;           // shared with the C# scripts
    std::string                      m_status = "Stopped";

    // play mode
    bool           m_playing = false;
    bool           m_paused = false;
    bool           m_stepRequested = false;
    bool           m_restoring = false;
    bool           m_gameFocused = false;   // the Game panel has keyboard focus
    nlohmann::json m_playSnapshot;   // the scene as it was when Play was pressed

    // the two views
    ViewPanel                   m_sceneView, m_gameView;
    RHI::TexturePtr             m_sceneRT, m_gameRT;
    uint32_t                    m_sceneRTW = 0, m_sceneRTH = 0, m_gameRTW = 0, m_gameRTH = 0;
    std::vector<Retired>        m_retired;
};