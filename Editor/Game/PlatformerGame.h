#pragma once

#include "UI/InfiniteDrag.h"
#include "Application.h"
#include "Layer.h"

#include "Core/Log.h"
#include "Audio/AudioEngine.h"
#include "Game/DefaultLevel.h"
#include "UI/ActiveProject.h"
#include "Game/PlaceholderArt.h"
#include "Game/LevelPreview.h"
#include "Game/ScriptAttachments.h"
#include "Profiler.h"
#include "Physics2D/Physics2D.h"
#include "Renderer2D/Font.h"
#include "Renderer2D/Renderer2D.h"
#include "Renderer2D/SpriteSystem.h"
#include "Renderer2D/TextureLibrary.h"
#include "Scene/Camera2D.h"
#include "Scene/ComponentSystems.h"
#include "Scene/Components2D.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "Scene/ScriptComponent.h"
#include "Scene/Tilemap.h"
#include "Scripting/ScriptEngine.h"
#include "UI/ConsolePanel.h"
#include "UI/EditorContext.h"
#include "UI/EditorPanels.h"
#include "UI/EditorShell.h"
#include "UI/InputActionsPanel.h"
#include "UI/Profiler2DPanel.h"
#include "UI/ScriptBuild.h"
#include "UI/ExportPanel.h"
#include "UI/PlayerSettingsPanel.h"
#include "UI/ThumbnailCache.h"
#include "UI/UiCanvasPanel.h"
#include "UI/ScriptingPanel.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <utility>
#include <vector>

// ----------------------------------------------------------------------------
//  Phase 4 test game: the engine side of a small platformer. The GAME RULES are C#: Scripts/GameScripts/Platformer.cs.
//    C++ (this file): tilemap level -> Box2D static colliders, Renderer2D batching, SpriteSystem, Physics2D step,
//                     input action bindings, hot reload of the level file, collider debug drawing.
//    C#  (Platformer.cs): spawning from level symbols, movement, jump feel, coins, goal, death, camera, HUD, crate rain.
//  Phase 5: the editor. Panels (Hierarchy, Inspector, Project, Console, Scene, Game, Scripting,
//  Input Actions) are registered with the EditorShell. The Scene and Game panels show offscreen render targets.
//
//  PLAY MODE: the game does nothing until you press Play (menu bar). Play takes a snapshot of the scene, starts the C#
//  scripts and physics; Stop throws everything the game made away and restores the snapshot, so what you edited in the
//  Hierarchy / Inspector while stopped is kept, and what happened while playing is not.
//  Play first saves and builds the scripts if they changed. Which object runs which script is remembered in
//  Scripts/scene_scripts.json (Game/ScriptAttachments.h).
//  Controls live in Scripts/GameScripts/controls.input (Window > Input Actions). Defaults: A/D or arrows move,
//  Space/W/Up jump, R restart, F1 colliders, F2 crate rain.
//  The keyboard only reaches the game while the Game panel has focus (Play focuses it; click it to focus it again).
// ----------------------------------------------------------------------------

class PlatformerGame : public Layer {
public:
    PlatformerGame() : Layer("Platformer") {}

    bool WantsContinuousFrames() const override { return m_playing; }

    void OnAttach() override {
        Application& app = GetApp();
        RHI::Device& device = app.GetDevice();
        Sage::AssetManager& assets = app.GetAssets();

        // Everything that is logged (engine, scripts, builds) also goes to the Console panel and, as before, to stderr.
        // (Log prints to stderr itself; the entry sink adds the Console.)
        Sage::Log::SetEntrySink([this](const Sage::LogEntry& entry) {
            Sage::LogEntry copy = entry;
            copy.text = ShortPaths(copy.text);
            copy.detail = ShortPaths(copy.detail);
            copy.file = ShortPaths(copy.file);   // scripts report absolute paths; the Console shows them relative to Scripts/GameScripts
            m_console.Add(std::move(copy));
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

        // The open project (chosen in main.cpp). Its Assets/ is the asset root, its Scripts/ holds the C#.
        m_project = Sage::ProjectHost::g_project;
        m_project.WriteMachineFiles(Sage::ProjectHost::ScriptCoreDll(), Sage::ProjectHost::DotnetRoot(),
                                    Sage::ProjectHost::ControlsTargets());
        {
            std::error_code ec;
            const auto core = Sage::ProjectHost::ScriptCoreDll();
            const auto targets = Sage::ProjectHost::ControlsTargets();
            SAGE_LOG_INFO("[scripting] engine library %s%s", core.string().c_str(), std::filesystem::exists(core, ec) ? "" : "  (MISSING: build the SageScripts target)");
            if (targets.empty()) SAGE_LOG_WARN("Scripts: Sage.Controls.targets was not found, so the Actions class will not exist and scripts that use it will not compile");
            else SAGE_LOG_INFO("[scripting] controls targets %s", targets.string().c_str());
        }

        std::filesystem::path fontPath = assets.Root() / "Fonts" / "Roboto-Medium.ttf";
        std::error_code fontEc;
        if (!std::filesystem::exists(fontPath, fontEc)) fontPath = Sage::ProjectHost::EngineAssetsDir() / "Fonts" / "Roboto-Medium.ttf";
        m_fontLoaded = m_font.Load(device, fontPath, 48.0f);
        if (!m_fontLoaded) SAGE_LOG_WARN("HUD text disabled: Roboto-Medium.ttf not found (%s)", fontPath.string().c_str());

        // Editor shell. The suggestions inbox is stored next to the Assets folder (<repo>/Suggestions/suggestions.json)
        // so it survives restarts and is tracked in Git.
        m_repoRoot = m_project.root;
        m_scriptsDir = m_project.ScriptsDir();

        // Console: session log file + saved settings in <repo>/Logs, and what a click on a message opens.
        m_console.SetStorageFolder(m_repoRoot / "Library" / "Logs");
        m_console.onOpenFile = [this](const std::string& file, int line) {
            std::filesystem::path path(reinterpret_cast<const char8_t*>(file.c_str()));   // the Console text is UTF-8
            if (path.is_relative()) path = m_scriptsDir / path;   // build errors are shown relative to Scripts/GameScripts
            std::error_code ec;
            if (!std::filesystem::exists(path, ec)) { SAGE_LOG_WARN("[console] cannot open %s: the file does not exist", file.c_str()); return; }
            m_editor->OpenPanel("Scripting", "Console");
            ImGui::SetWindowFocus("Scripting");
            m_scripting->Open(path, line);
            };
        m_console.onSelectObject = [this](const std::string& guid) {
            const Sage::Guid g = Sage::Guid::FromString(guid);
            if (g.IsValid() && m_scene->FindByGuid(g).id()) m_editorCtx.selected = g;
            else SAGE_LOG_WARN("[console] that object no longer exists");
            };
        m_editor = std::make_unique<Sage::EditorShell>(m_repoRoot / "Library" / "Suggestions" / "suggestions.json");
        m_editor->SetFileMenu([this] { DrawFileMenu(); });
        m_editor->SetEditMenu([this] {
            const bool has = m_scene && m_scene->FindByGuid(m_editorCtx.selected).id() != 0;
            if (ImGui::MenuItem("Copy", "Ctrl+C", false, has)) Sage::CopySelected(m_editorCtx);
            if (ImGui::MenuItem("Paste", "Ctrl+V", false, !m_playing && Sage::CanPaste())) Sage::PasteClipboard(m_editorCtx);
            if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, has && !m_playing)) Sage::DuplicateSelected(m_editorCtx);
            if (ImGui::MenuItem("Delete", "Del", false, has && !m_playing)) Sage::DeleteSelected(m_editorCtx);
            if (ImGui::MenuItem("Deselect", "Esc", false, has)) m_editorCtx.selected = Sage::Guid{};
            ImGui::Separator();
            if (ImGui::MenuItem("Player Settings...")) m_editor->OpenPanel("Player Settings", "Edit menu");
            if (ImGui::MenuItem("Rebuild Level Preview", nullptr, false, !m_playing && !m_project.previewMap.empty())) BuildMapPreview(/*replace=*/true);
            if (ImGui::BeginMenu("Performance")) {   // the frame rate is uncapped by default; these are for laptops that run hot
                ApplicationConfig& cfg = GetApp().MutableConfig();
                bool cap60 = cfg.targetFPS == 60;
                if (ImGui::MenuItem("Limit to 60 FPS", nullptr, &cap60)) cfg.targetFPS = cap60 ? 60 : 0;
                bool idle = cfg.idleFPS > 0;
                if (ImGui::MenuItem("Save power when idle (30 FPS)", nullptr, &idle)) cfg.idleFPS = idle ? 30 : 0;
                ImGui::EndMenu();
            }
        });

        // Window > Input Actions edits Scripts/GameScripts/controls.input and binds its actions in the engine.
        // The scripts look the actions up by name (Actions.Jump, Pressed("Jump") ...), so this panel must exist.
        m_inputActions = std::make_unique<Sage::InputActionsPanel>(app.GetInput(), *m_editor, (m_scriptsDir / "controls.input").string(), fontPath);
        m_editor->RegisterPanel("Input Actions", [this] { m_inputActions->Draw(); });

        // The level is a plain text file next to the other assets. Edit it while the game runs.
        // Only a project that ships Assets/Levels/level1.txt (the Platformer sample) has a tile level; every other
        // project starts with an empty world.
        const std::filesystem::path levelPath = assets.Root() / "Levels" / "level1.txt";
        std::error_code levelEc;
        m_hasLevel = std::filesystem::exists(levelPath, levelEc);
        assets.Poll();
        if (m_hasLevel) {
            m_levelGuid = assets.GetGuid("Levels/level1.txt");
            m_levelAsset = assets.Load<Sage::TextAsset>(m_levelGuid);
        }
        m_listener = assets.AddListener([this](const Sage::AssetEvent& e) {
            if (e.type == Sage::AssetEventType::Changed && e.guid == m_levelGuid) m_reloadLevel = true;
            });

        m_scenePath = m_project.StartScenePath();
        m_scene = std::make_unique<Sage::Scene>();
        m_sprites = std::make_unique<SpriteSystem>(*m_scene);

        // State shared with the C# scripts.
        m_ctx.camera = &m_camera;
        m_ctx.level = &m_level;
        m_ctx.renderer = m_renderer.get();
        m_ctx.font = &m_font;
        m_ctx.atlas = AtlasGuid();
        m_ctx.findTexture = [this](const std::string& name) -> TextureAsset* {
            if (name.empty()) return m_textures->Resolve(AtlasGuid());
            const Sage::Guid guid = GetApp().GetAssets().GetGuid(std::filesystem::path(name));
            return guid.IsValid() ? m_textures->Resolve(guid) : nullptr;
        };

        Sage::AudioEngine::Get().Init();
        Sage::AudioEngine::Get().SetAssetRoot(assets.Root());

        // C# scripting. The game DLL is built into SAGE_SCRIPT_DIR (by the SageScripts CMake target or the Build button).
        const std::filesystem::path scriptDir = Sage::ProjectHost::EngineScriptDir();
        Sage::ScriptEngineConfig cfg;
        cfg.runtimeConfig = scriptDir / "SageScriptCore.runtimeconfig.json";
        cfg.coreAssembly = scriptDir / "SageScriptCore.dll";
        cfg.gameAssembly = m_project.GameAssembly();

        m_systems = std::make_unique<Sage::ComponentSystems>(*m_scene);   // Mover, Follow, Lifetime, SpriteAnimator
        m_scripts = std::make_unique<Sage::ScriptEngine>(*m_scene, app.GetInput());
        m_scripts->SetGameContext(&m_ctx);
        m_scripts->SetAssetRoot(assets.Root());
        m_scripts->SetReloadHandler([this] {   // C# was rebuilt: restart the run so the new scripts spawn into a clean world
            if (m_inputActions) m_inputActions->ApplySaved();   // the saved file wins over the keys built into the older scripts
            if (m_playing) RestoreScene(/*stopScripts=*/false);
            });
        if (!m_scripts->Start(cfg)) SAGE_LOG_ERROR("The game rules are C# scripts, and scripting did not start: nothing will move");
        m_inputActions->ApplySaved();

        if (m_hasLevel) {
            if (!LoadLevel(m_levelAsset ? m_levelAsset->text : std::string(kDefaultLevelText)))
                LoadLevel(kDefaultLevelText);
            CreateController();
        }
        else {
            RebuildPhysics();   // an empty world
        }
        m_attachments = std::make_unique<Sage::ScriptAttachments>(m_repoRoot / "scene_scripts.json",
            m_hasLevel ? Sage::ScriptAttachments::Entry{ "GameController", "Platformer" } : Sage::ScriptAttachments::Entry{});
        m_attachments->Load();
        m_attachments->Apply(*m_scene);   // your objects come back with their scripts
        LoadSceneFromDisk();              // the saved scene, when there is one, replaces all of the above
        m_scene->UpdateTransforms();
        BuildMapPreview(/*replace=*/false);

        // Editor panels. While stopped the editor is in Edit mode (undo / redo work); while playing, changes apply
        // directly and are discarded on Stop.
        m_editorCtx.scene = m_scene.get();
        m_editorCtx.commands = &m_editor->Commands();
        m_editorCtx.assets = &assets;
        m_editorCtx.mode = Sage::EditorMode::Edit;
        m_editorCtx.scriptsDir = m_scriptsDir;

        m_scripting = std::make_unique<Sage::ScriptingPanel>(m_scriptsDir, Sage::ProjectHost::ScriptCoreSourceDir());
        m_scripting->onSelectFile = [this](const std::filesystem::path& file) { m_editorCtx.SelectFile(file); };
        m_editorCtx.openScene = [this](const std::filesystem::path& rel) { OpenScene(rel); };
        m_editorCtx.assetRenamed = [this](const std::string& from, const std::string& to) { FixAssetReferences(from, to); };
        m_editorCtx.listDataTypes = [this] { return m_scripts ? m_scripts->ListDataTypes() : std::string("[]"); };
        m_editorCtx.describeScript = [this](const std::string& cls) { return m_scripts ? m_scripts->DescribeScript(cls) : std::string(); };
        m_editorCtx.listScripts = [this] { return m_scripting->ScriptNames(); };
        m_thumbs.upload = [this](const uint8_t* rgba, int w, int h) -> ImTextureID {   // previews for the Project panel
            RHI::TextureDesc td;
            td.width = static_cast<uint32_t>(w); td.height = static_cast<uint32_t>(h);
            td.format = RHI::Format::RGBA8_UNorm; td.usage = RHI::TextureUsage::Sampled; td.name = "AssetPreview";
            RHI::TexturePtr tex = GetApp().GetDevice().CreateTexture(td, rgba);
            if (!tex) return 0;
            const ImTextureID id = TextureId(tex.get());
            m_thumbTextures.push_back(std::move(tex));   // kept until the editor closes: a frame in flight may still be drawing it
            return id;
            };
        m_editorCtx.thumbs = &m_thumbs;
        m_editorCtx.openFile = [this](const std::filesystem::path& file) {
            m_editor->OpenPanel("Scripting", "Console");
            m_scripting->Open(file);
            ImGui::SetWindowFocus("Scripting");
            };
        m_editorCtx.sceneName = [this] { return m_scenePath.stem().string(); };
        m_editorCtx.openUi = [this](const std::string& name) {
            m_editor->OpenPanel("UI Editor", "Inspector");
            m_uiCanvas->Open(name);
            ImGui::SetWindowFocus("UI Editor");
            };
        m_scripting->onBuild = [this] { BuildScripts(); };
        m_scripting->isBuilding = [this] { return m_build.IsRunning(); };
        m_scripting->runsOn = [this](const std::string& className) { return RunsOn(className); };
        m_scripting->onAttach = [this](const std::string& className) { return AttachToSelected(className); };
        m_scripting->onAddToGame = [this](const std::string& className) { return AddToGame(className); };
        m_scripting->onDetach = [this](const std::string& className, const Sage::ScriptingPanel::RunTarget& target) {
            return Detach(className, target);
            };
        m_scripting->selectionName = [this] {
            const flecs::entity e = m_scene->FindByGuid(m_editorCtx.selected);
            return e.id() != 0 ? Sage::ScriptAttachments::NameOf(e) : std::string();
            };
        m_scripting->isPlaying = [this] { return m_playing; };
        m_scripting->onOpenInput = [this](const std::string& action) {
            m_editor->OpenPanel("Input Actions", "Scripting");
            if (!action.empty()) m_inputActions->Show(action);
            ImGui::SetWindowFocus("Input Actions");
            };

        constexpr int kViewFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        m_editor->RegisterPanel("Hierarchy", [this] { Sage::DrawHierarchyPanel(m_editorCtx); }, true);
        m_editor->RegisterPanel("Inspector", [this] { Sage::DrawInspectorPanel(m_editorCtx); }, true);
        m_editor->RegisterPanel("Project", [this] { Sage::DrawAssetBrowserPanel(m_editorCtx); }, true);
        m_editor->RegisterPanel("Console", [this] { m_console.Draw(); }, true);
        m_editor->RegisterPanel("Scene", [this] { DrawSceneView(); }, true, kViewFlags, /*noPadding=*/true);
        m_editor->RegisterPanel("Game", [this] { DrawGameView(); }, true, kViewFlags | ImGuiWindowFlags_NoNavInputs,
            /*noPadding=*/true);
        m_playerSettings = std::make_unique<Sage::PlayerSettingsPanel>(m_project, [this] { ApplyPlayerSettings(); });
        m_playerSettings->SetThumbnails(&m_thumbs);
        m_uiCanvas = std::make_unique<Sage::UiCanvasPanel>([this] { return GetApp().GetAssets().Root(); });
        m_editor->RegisterPanel("UI Editor", [this] { m_uiCanvas->Draw(); }, false);
        m_editor->RegisterPanel("Player Settings", [this] { m_playerSettings->Draw(); }, false);
        m_exportPanel = std::make_unique<Sage::ExportPanel>(m_project, GetApp().GetWindow(), [this] { SaveEditors(); });
        m_editor->RegisterPanel("Build Game", [this] { m_exportPanel->Draw(); }, false);
        m_editor->HideFromWindowMenu("Build Game");   // it is in the File menu
        ApplyPlayerSettings();
        m_editor->RegisterPanel("Scripting", [this] { m_scripting->Draw(); }, true, ImGuiWindowFlags_NoScrollbar);
        if (m_hasLevel) m_editor->RegisterPanel("Platformer", [this] { DrawGameInfo(); }, true);
        m_editor->RegisterPanel("2D Profiler", [this] { m_profiler.DrawContents(); }, false);
        m_editor->SetMenuBarWidget([this] { DrawPlayControls(); });
        m_editor->SetStatusBarWidget([this] { DrawStatusBarContents(); });

        if (NeedsBuild()) BuildScripts();   // a project that was just opened or created has no compiled scripts yet
    }

    // Nothing is left unsaved: open files are written every couple of seconds and when the window loses focus (and on Play
    // and on close). Scripts that changed on disk, from here or from another editor, are rebuilt once the changes settle.
    // Settings the editor uses right away. The rest are read at launch or by the exported game.
    float m_audioApplied[3] = {-1.0f, -1.0f, -1.0f};
    bool  m_audioForce = true;
    bool  m_textInputStarted = false;
    std::filesystem::path m_scenePath;   // the scene being edited
    std::string           m_savedScene;  // its text as last written or read, to tell when something changed

    void ApplyPlayerSettings() {
        const Sage::PlayerSettings& ps = m_project.player;
        ApplicationConfig& cfg = GetApp().MutableConfig();
        cfg.targetFPS = ps.targetFPS;
        cfg.idleFPS = ps.idleFPS;
        m_editorCtx.warnMissingScript = ps.warnOnMissingScript;
        m_audioForce = true;
    }

    void AutoSaveAndRebuild(float dt) {
        const bool focused = (SDL_GetWindowFlags(GetApp().GetWindow()) & SDL_WINDOW_INPUT_FOCUS) != 0;
        if (m_hadFocus && !focused) SaveEditors();
        m_hadFocus = focused;

        m_autoTimer += dt;
        if (m_autoTimer < 1.0f) return;
        m_autoTimer = 0.0f;
        const Sage::PlayerSettings& ps = m_project.player;
        if (ps.autoSave && ++m_autoSaveTick % ps.autoSaveSeconds == 0) SaveEditors();

        if (!ps.autoRebuild || m_build.IsRunning() || !NeedsBuild()) { m_settleSeconds = 0.0f; return; }
        const Stamp now = SourceStamp();
        if (now == m_failedStamp) return;                      // already tried these exact files: wait for the next edit
        if (now != m_seenStamp) { m_seenStamp = now; m_settleSeconds = 0.0f; return; }
        m_settleSeconds += 1.0f;
        if (m_settleSeconds >= 1.0f) { m_settleSeconds = 0.0f; BuildScripts(); }
    }

    // Shows the project's map in the Scene view as real objects (under "Level Preview"), so the world is not empty before Play.
    void BuildMapPreview(bool replace) {
        if (m_project.previewMap.empty() || !m_scene || m_playing) return;
        flecs::entity existing = m_scene->FindByName(Sage::kLevelPreviewName);
        if (existing.id() && !replace) return;
        const std::filesystem::path file = m_project.AssetsDir() / m_project.previewMap;
        std::ifstream in(file, std::ios::binary);
        if (!in) return;
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto build = [&] {
            if (existing.id()) m_scene->DestroyEntity(existing);
            Sage::BuildLevelPreview(*m_scene, text, AtlasGuid());
        };
        if (replace) m_editorCtx.Structural("Rebuild Level Preview", build); else build();
    }

    void OnDetach() override {
        SaveEditors();
        if (!m_playing && m_attachments && m_scene) m_attachments->SyncFrom(*m_scene);
        GetApp().GetAssets().RemoveListener(m_listener);
        Sage::Log::SetEntrySink(nullptr);   // the console is about to go away
        m_inputActions.reset();
        m_editor.reset();
        m_systems.reset();
        m_scripts.reset();    // first: runs OnDestroy on the scripts while the scene and physics still exist
        Sage::AudioEngine::Get().Shutdown();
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
        AutoSaveAndRebuild(dt);

        // The scripts size the camera and the HUD from the Game panel (pixels), not from the whole window.
        m_ctx.screenWidth = m_gameView.w > 1.0f ? m_gameView.w : 1280.0f;
        m_ctx.screenHeight = m_gameView.h > 1.0f ? m_gameView.h : 720.0f;
        m_ctx.pixelDensity = SDL_GetWindowPixelDensity(GetApp().GetWindow());

        // Sound: volumes from Player Settings, the listener follows the camera.
        {
            Sage::AudioEngine& audio = Sage::AudioEngine::Get();
            const Sage::PlayerSettings& ps = m_project.player;
            const bool windowFocused = (SDL_GetWindowFlags(GetApp().GetWindow()) & SDL_WINDOW_INPUT_FOCUS) != 0;
            // Only pushed when the settings or the focus change, so a script that sets Mixer volumes keeps its values.
            const float master = (ps.muteInBackground && !windowFocused) ? 0.0f : ps.masterVolume;
            if (m_audioForce || master != m_audioApplied[0] || ps.musicVolume != m_audioApplied[1] || ps.effectsVolume != m_audioApplied[2]) {
                audio.SetBusVolume(Sage::AudioBus::Master, master);
                audio.SetBusVolume(Sage::AudioBus::Music, ps.musicVolume);
                audio.SetBusVolume(Sage::AudioBus::Effects, ps.effectsVolume);
                m_audioApplied[0] = master; m_audioApplied[1] = ps.musicVolume; m_audioApplied[2] = ps.effectsVolume;
                m_audioForce = false;
            }
            audio.SetListener(m_camera.position.x, m_camera.position.y);
            audio.PauseAll(m_playing && m_paused);
            audio.Update(dt);
        }

        if (m_reloadLevel) {
            m_reloadLevel = false;
            if (m_levelAsset && LoadLevel(m_levelAsset->text)) {
                if (m_playing) RestoreScene(/*stopScripts=*/true);
                m_status = "Level reloaded from disk";
            }
        }
        if (m_editorCtx.selected.IsValid()) m_editorCtx.selectedFile.clear();   // an object is selected: the Inspector shows it, not a file

        if (m_ctx.restartRequested) {    // set by the script (R key) or the Platformer panel; done here, never inside a script call
            m_ctx.restartRequested = false;
            if (m_playing) RestoreScene(/*stopScripts=*/true);
        }

        if (!m_playing) {   // remember what was attached (Inspector, undo, Scripting ...)
            m_syncTimer += dt;
            if (m_syncTimer >= 0.5f) {
                m_syncTimer = 0.0f;
                m_attachments->SyncFrom(*m_scene);
            }
        }
        else if (!(m_holdAttach && m_build.IsRunning())) {
            m_attachments->AttachToSpawned(*m_scene);   // the Player and friends appear while the game runs
        }

        if (m_playing) {
            constexpr float kStepDt = 1.0f / 60.0f;
            if (!m_paused) {
                if (m_scripts) m_scripts->Update(dt);   // starts the Platformer script after a (re)load, then runs OnUpdate (the scripts apply Clock.Scale themselves)
                if (m_systems) m_systems->Update(dt * Sage::ScriptEngine::TimeScale());   // movers, followers, animations, lifetimes
            }
            else if (m_stepRequested) {               // one frame while paused
                if (m_physics) {
                    m_physics->Update(kStepDt, m_project.player.subSteps);
                    if (m_scripts) m_scripts->FixedUpdate(kStepDt);
                }
                if (m_scripts) m_scripts->Update(kStepDt);
                if (m_systems) m_systems->Update(kStepDt);
            }
        }
        m_stepRequested = false;
        m_ctx.typedText.clear();   // consumed by the scripts this frame
        {
            // OS text input only while a text field in the game has focus: left on, holding a key shows the macOS accent picker.
            SDL_Window* window = GetApp().GetWindow();
            const bool want = m_ctx.textWanted && m_gameFocused;
            if (want && !SDL_TextInputActive(window)) { SDL_StartTextInput(window); m_textInputStarted = true; }
            else if (!want && m_textInputStarted) {
                m_textInputStarted = false;
                if (!ImGui::GetIO().WantTextInput) SDL_StopTextInput(window);
            }
            m_ctx.textWanted = false;
        }
        m_ctx.mouseWheel = 0.0f;
        m_scene->UpdateTransforms();
    }

    // Physics at a fixed 60 Hz, then the scripts react: they read fresh contacts / grounded state and set velocities.
    void OnFixedUpdate(float dt) override {
        if (!m_physics || !m_playing || m_paused) return;
        SAGE_ZONE_N("Game fixed update");
        m_physics->Update(dt * Sage::ScriptEngine::TimeScale(), m_project.player.subSteps);   // Clock.Scale: 0.5 = slow motion, 0 = frozen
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
        m_console.Update();   // queued messages become rows (also when the Console panel is closed)
        if (m_console.TakePauseRequest() && m_playing && !m_paused) {
            m_paused = true;
            SAGE_LOG_WARN("[editor] paused: an error was logged (Console > Options > Pause on Error)");
        }
        if (!ImGui::GetCurrentContext() || !m_renderer || !m_physics) return;

        {   // The editor's bars turn orange while the game runs, so nobody edits in play mode by mistake.
            ImGuiStyle& st = ImGui::GetStyle();
            static ImVec4 baseMenu, baseOverline, baseTitle;
            static bool haveBase = false;
            if (!haveBase) {
                baseMenu = st.Colors[ImGuiCol_MenuBarBg];
                baseOverline = st.Colors[ImGuiCol_TabSelectedOverline];
                baseTitle = st.Colors[ImGuiCol_DockingEmptyBg];
                haveBase = true;
            }
            const bool tint = m_playing && m_project.player.tintOnPlay;
            st.Colors[ImGuiCol_MenuBarBg] = tint ? ImVec4(0.42f, 0.24f, 0.07f, 1.0f) : baseMenu;
            st.Colors[ImGuiCol_TabSelectedOverline] = tint ? ImVec4(1.0f, 0.6f, 0.1f, 1.0f) : baseOverline;
            st.Colors[ImGuiCol_DockingEmptyBg] = tint ? ImVec4(0.16f, 0.10f, 0.05f, 1.0f) : baseTitle;
        }

        DrawProjectPopups();
        if (m_startAfterBuild) {   // the build that Play started has finished
            m_startAfterBuild = false;
            StartPlay();
        }
        if (m_showConsole) {
            m_showConsole = false;
            m_editor->OpenPanel("Console", "Build");
            ImGui::SetWindowFocus("Console");
        }

        if (m_inputActions) m_inputActions->Update();   // before EditorShell::Draw, open or not
        if (m_editor) m_editor->Draw();   // dockspace, menu bar, registered panels

        m_profiler.Record(static_cast<float>(GetApp().GetTime().delta * 1000.0), m_renderer->GetStats(), m_physics->Stats());
    }

private:
    static constexpr float kGravity = -25.0f;

    static Sage::Guid AtlasGuid() { return Sage::Guid{ 0x5341474500000001ull, 0x41544c4153000001ull }; }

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
        m_physics = std::make_unique<Sage::Physics2D>(*m_scene, Sage::Vec2(0.0f, m_project.player.gravityY));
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
        m_physics = std::make_unique<Sage::Physics2D>(*m_scene, Sage::Vec2(0.0f, m_project.player.gravityY));
        if (m_scripts) m_scripts->SetPhysics(m_physics.get());
        m_physics->CreateStaticBoxes(m_tileBoxes);
        if (stopScripts && m_scripts) m_scripts->Update(0.0f);   // the old scripts notice their entities are gone
        if (m_scripts) m_scripts->EndPlay();
        m_audioForce = true;   // volumes a script changed go back to the project settings

        std::string error;
        if (!Sage::SceneSerializer::FromJson(*m_scene, m_playSnapshot, &error)) {
            SAGE_LOG_ERROR("Could not restore the scene: %s", error.c_str());
            if (m_hasLevel) CreateController();
            m_attachments->Apply(*m_scene);
        }
        m_scene->UpdateTransforms();

        m_ctx.coins = m_ctx.coinsTotal = m_ctx.deaths = 0;
        m_ctx.time = 0.0f;
        Sage::ScriptEngine::ResetTimeScale();   // a script that set Clock.Scale = 0 must not leave the next run frozen
        m_restoring = false;
    }

    // The Play button: saves everything, builds the scripts if they changed, then starts.
    void RequestPlay() {
        if (m_playing) return;
        SaveEditors();
        if (m_build.IsRunning()) {
            m_playWhenBuilt = true;
            return;
        }
        m_playWhenBuilt = false;
        if (NeedsBuild()) {
            if (SourceStamp() == m_failedStamp) {
                SAGE_LOG_WARN("Playing with the last scripts that built: the newest changes still have errors (see above)");
            }
            else {
                BuildScripts();
                if (m_build.IsRunning()) {
                    m_playWhenBuilt = true;
                    m_status = "Building scripts, the game starts when they are ready";
                    return;
                }
            }
        }
        StartPlay();
    }

    void StartPlay() {
        if (m_playing) return;
        m_console.OnPlayStarted();   // clears the Console when "Clear on Play" is on
        if (m_project.player.saveOnPlay) SaveEditors();
        SAGE_LOG_INFO("[editor] Play started");
        if (m_scripts) m_scripts->ReloadIfChanged();   // use what was just built
        m_attachments->SyncFrom(*m_scene);
        m_authored.clear();
        for (flecs::entity e : m_scene->AllEntities()) m_authored.insert(m_scene->GetGuid(e));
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
        SAGE_LOG_INFO("[editor] Play stopped");
        m_playing = false;
        m_paused = false;
        m_holdAttach = false;
        Sage::AudioEngine::Get().StopAll();
        if (m_systems) m_systems->StopSounds();
        RestoreScene(/*stopScripts=*/true);
        m_editorCtx.mode = Sage::EditorMode::Edit;
        m_editor->Commands().Clear();   // old undo steps may point at entities the run created
        m_status = "Stopped";
        ImGui::SetWindowFocus("Scene");
    }

    // ---- which object runs which script ------------------------------------------------------------------------------
    using RunTarget = Sage::ScriptingPanel::RunTarget;
    using Result = Sage::ScriptingPanel::Result;

    std::vector<RunTarget> RunsOn(const std::string& className) const {
        std::vector<RunTarget> out;
        for (const auto& e : m_attachments->Objects()) if (e.script == className) out.push_back({ e.name, false });
        for (const auto& e : m_attachments->Spawned()) if (e.script == className) out.push_back({ e.name, true });
        return out;
    }

    // "Add to game": a new object that runs the script.
    Result AddToGame(const std::string& className) {
        if (m_playing) return { false, "Stop the game first, then press Add to game." };
        Sage::Guid created;
        m_editorCtx.Structural("Add Script To Game", [&] {
            flecs::entity e = m_scene->CreateEntity(className);
            e.set<Sage::Script>(Sage::Script{ className });
            created = m_scene->GetGuid(e);
            });
        m_editorCtx.selected = created;
        m_attachments->SyncFrom(*m_scene);
        SAGE_LOG_INFO("%s is in the game: the new object '%s' runs it", className.c_str(), className.c_str());
        return { true, "Added a new object that runs it. Press Play. (To control the character instead: press Play, "
                       "select Player in the Hierarchy, then Attach.)" };
    }

    // "Attach": the object selected in the Hierarchy runs the script.
    Result AttachToSelected(const std::string& className) {
        flecs::entity e = m_scene->FindByGuid(m_editorCtx.selected);
        if (e.id() == 0) return { false, "Select an object in the Hierarchy first." };
        const std::string name = Sage::ScriptAttachments::NameOf(e);
        if (const Sage::Script* current = e.try_get<Sage::Script>(); current && !current->className.empty()) {
            if (current->className == className) return { true, name + " already runs this." };
            return { false, name + " already runs the script '" + current->className +
                            "' and an object runs only one. Pick another object, or use Add to game." };
        }

        if (!m_playing) {
            m_editorCtx.Structural("Attach Script", [&] { e.set<Sage::Script>(Sage::Script{ className }); });
            m_attachments->SyncFrom(*m_scene);
            SAGE_LOG_INFO("%s is now attached to '%s'", className.c_str(), name.c_str());
            return { true, "Attached to " + name + ". Press Play to run it." };
        }

        if (m_authored.count(m_editorCtx.selected))
            return { false, "Stop the game first: changes to " + name + " made while playing are thrown away." };

        // An object the game created: remember it by name, so every new one gets the script too.
        std::vector<std::string> replaced;
        for (const auto& entry : m_attachments->Spawned()) if (entry.name == name) replaced.push_back(entry.script);
        for (const std::string& old : replaced) m_attachments->RemoveSpawned(name, old);
        m_attachments->AddSpawned(name, className);
        SAGE_LOG_INFO("%s is now attached to every '%s' the game creates", className.c_str(), name.c_str());

        SaveEditors();
        if (NeedsBuild()) {
            BuildScripts();
            if (m_build.IsRunning()) {
                m_holdAttach = true;
                return { true, "Attached to " + name + ". Building, then the game restarts with it." };
            }
        }
        e.set<Sage::Script>(Sage::Script{ className });
        return { true, "Attached to " + name + ", now and every time you play." };
    }

    Result Detach(const std::string& className, const RunTarget& target) {
        if (!target.spawned && m_playing) return { false, "Stop the game first, then remove it." };

        auto runsIt = [&](flecs::entity e) {
            const Sage::Script* script = e.try_get<Sage::Script>();
            return script && script->className == className && Sage::ScriptAttachments::NameOf(e) == target.name;
            };
        if (target.spawned) {
            m_attachments->RemoveSpawned(target.name, className);
            if (m_playing)
                for (flecs::entity e : m_scene->AllEntities()) if (runsIt(e)) e.remove<Sage::Script>();
        }
        else {
            m_editorCtx.Structural("Remove Script", [&] {
                for (flecs::entity e : m_scene->AllEntities()) {
                    if (!runsIt(e)) continue;
                    // An object made by "Add to game" has nothing else: remove all of it.
                    const bool bare = target.name == className && m_scene->Children(e).empty() &&
                        !e.try_get<Sage::Sprite>() && !e.try_get<Sage::RigidBody2D>();
                    if (bare) m_scene->DestroyEntity(e);
                    else      e.remove<Sage::Script>();
                    break;
                }
                });
            m_attachments->SyncFrom(*m_scene);
        }
        return { true, "Removed from " + target.name + "." };
    }


    // ---- building C# ---------------------------------------------------------------------------------------------
    using Stamp = std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>>;

    // Every file the script build reads, with the time it was last written.
    Stamp SourceStamp() const {
        Stamp stamp;
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator it(m_scriptsDir, ec), end; !ec && it != end; it.increment(ec)) {
            const std::filesystem::path name = it->path().filename();
            if (it->is_directory(ec)) {
                if (name == "obj" || name == "bin") it.disable_recursion_pending();
                continue;
            }
            if (name.extension() != ".cs" && name != "controls.input") continue;
            const auto written = it->last_write_time(ec);
            if (!ec) stamp.emplace_back(it->path(), written);
        }
        std::sort(stamp.begin(), stamp.end());
        return stamp;
    }

    // Do the scripts on disk differ from the game DLL?
    bool NeedsBuild() const {
        std::error_code ec;
        const auto built = std::filesystem::last_write_time(m_project.GameAssembly(), ec);
        if (ec) return true;
        const Stamp now = SourceStamp();
        if (!m_builtStamp.empty()) return now != m_builtStamp;
        return std::any_of(now.begin(), now.end(), [&](const auto& file) { return file.second > built; });
    }

    void SaveEditors() {
        if (m_scripting) m_scripting->SaveAll();   // code and nodes are the same file
        SaveScene();
    }

    // ---- the scene file (Assets/<startScene>, Scenes/Main.scene by default) ---------------------------------------------
    // The scene as it goes to disk: what the author placed, without the level preview that is rebuilt on every start.
    std::string SceneText() {
        nlohmann::json doc = Sage::SceneSerializer::ToJson(*m_scene);
        std::set<std::string> drop;
        if (flecs::entity preview = m_scene->FindByName(Sage::kLevelPreviewName); preview.id()) drop.insert(m_scene->GetGuid(preview).ToString());
        for (bool grew = !drop.empty(); grew;) {
            grew = false;
            for (const nlohmann::json& item : doc["entities"])
                if (item.contains("parent") && drop.count(item["parent"].get<std::string>()) && drop.insert(item["guid"].get<std::string>()).second) grew = true;
        }
        nlohmann::json kept = nlohmann::json::array();
        for (nlohmann::json& item : doc["entities"])
            if (!drop.count(item["guid"].get<std::string>())) kept.push_back(std::move(item));
        doc["entities"] = std::move(kept);
        return doc.dump(2) + "\n";
    }

    // Writes the scene when it changed. Never while the game runs: play-mode edits are thrown away on Stop.
    void SaveScene() {
        if (m_playing || !m_scene || m_restoring || m_scenePath.empty()) return;
        const std::string text = SceneText();
        if (text == m_savedScene) return;
        std::error_code ec;
        std::filesystem::create_directories(m_scenePath.parent_path(), ec);
        std::filesystem::path temp = m_scenePath;
        temp += ".tmp";
        {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            out << text;
            if (!out) ec = std::make_error_code(std::errc::io_error);
        }
        if (!ec) std::filesystem::rename(temp, m_scenePath, ec);
        if (ec) { SAGE_LOG_ERROR("Could not save the scene %s: %s", m_scenePath.string().c_str(), ec.message().c_str()); return; }
        m_savedScene = text;
    }

    bool LoadSceneFromDisk() {
        std::error_code ec;
        if (m_scenePath.empty() || !std::filesystem::exists(m_scenePath, ec)) return false;
        std::string error;
        if (!Sage::SceneSerializer::Load(*m_scene, m_scenePath, &error)) {
            SAGE_LOG_ERROR("Could not open the scene %s: %s", m_scenePath.string().c_str(), error.c_str());
            return false;
        }
        m_savedScene = SceneText();
        m_editorCtx.selected = Sage::Guid{};
        return true;
    }

    // Project panel: double click on a .scene file.
    void OpenScene(const std::filesystem::path& relativeToAssets) {
        if (m_playing) { SAGE_LOG_WARN("Stop the game before opening another scene"); return; }
        SaveScene();
        const std::filesystem::path before = m_scenePath;
        m_scenePath = m_project.AssetsDir() / relativeToAssets;
        if (!LoadSceneFromDisk()) { m_scenePath = before; return; }
        m_editor->Commands().Clear();
        BuildMapPreview(/*replace=*/false);
        m_status = "Scene: " + Sage::PathToUtf8(relativeToAssets);
    }

    void BuildScripts() {
        if (m_build.IsRunning()) return;
        SaveEditors();
        m_buildingStamp = SourceStamp();

        const std::filesystem::path dotnetRoot = Sage::ProjectHost::DotnetRoot();
#ifdef CMAKE_BUILD_CONFIG
        const std::string config = CMAKE_BUILD_CONFIG;
#else
        const std::string config = "Debug";
#endif
        std::string error;
        if (m_build.Start(dotnetRoot, m_project.ScriptsProject(), m_project.ScriptsOutputDir(), config, &error)) {
            SAGE_LOG_INFO("[scripting] building %s ...", m_project.ScriptsProject().filename().string().c_str());
        }
        else {
            SAGE_LOG_ERROR("Scripts: cannot build: %s", error.c_str());
        }
    }

    // The strip along the bottom of the window: script build status, how many errors / warnings / messages the Console
    // holds (click to open it) and the newest message.
    void DrawStatusBarContents() {
        ImGui::AlignTextToFramePadding();
        if (m_build.IsRunning())               ImGui::TextColored(ImVec4(1.0f, 0.81f, 0.29f, 1.0f), "Scripts: building...");
        else if (!m_failedStamp.empty())       ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.38f, 1.0f), "Scripts: build errors");
        else                                   ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1.0f), "Scripts: OK");

        const Sage::ConsoleCounts counts = m_console.Counts();
        auto chip = [&](const char* word, int n, ImVec4 color) {
            ImGui::SameLine(0.0f, 14.0f);
            char label[48];
            std::snprintf(label, sizeof(label), "%s %d###status_%s", word, n, word);
            ImGui::PushStyleColor(ImGuiCol_Text, n > 0 ? color : ImVec4(color.x, color.y, color.z, 0.45f));
            if (ImGui::SmallButton(label)) m_showConsole = true;
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open the Console");
            };
        chip("Errors", counts.errors, ImVec4(1.0f, 0.42f, 0.38f, 1.0f));
        chip("Warnings", counts.warnings, ImVec4(1.0f, 0.81f, 0.29f, 1.0f));
        chip("Messages", counts.messages, ImVec4(0.68f, 0.69f, 0.72f, 1.0f));

        Sage::LogLevel level{};
        std::string latest;
        if (m_console.Latest(level, latest)) {
            ImGui::SameLine(0.0f, 18.0f);
            const ImVec4 color = level == Sage::LogLevel::Error ? ImVec4(1.0f, 0.42f, 0.38f, 1.0f)
                : level == Sage::LogLevel::Warn ? ImVec4(1.0f, 0.81f, 0.29f, 1.0f)
                : ImVec4(0.68f, 0.69f, 0.72f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(latest.c_str());   // clipped by the bar when it is too long
            ImGui::PopStyleColor();
        }

        {   // the frame rate, right-aligned, uncapped: whatever the machine reaches
            const FrameTime& t = GetApp().GetTime();
            char fpsText[48];
            std::snprintf(fpsText, sizeof(fpsText), "%.0f FPS  %.2f ms", t.fps, t.fps > 0.0 ? 1000.0 / t.fps : 0.0);
            const float w = ImGui::CalcTextSize(fpsText).x;
            ImGui::SameLine(ImGui::GetWindowWidth() - w - ImGui::GetStyle().WindowPadding.x - 6.0f);
            ImGui::TextDisabled("%s", fpsText);
        }
    }

    // "C:\...\Scripts\GameScripts\Player.cs(3,7): error" -> "Player.cs(3,7): error"
    std::string ShortPaths(std::string line) const {
        if (m_scriptsDir.empty()) return line;   // logged before the scripts folder is known
        std::filesystem::path folder = m_scriptsDir;
        folder.make_preferred();
        const std::string prefix = Sage::PathToUtf8(folder / "");
        for (size_t at = line.find(prefix); at != std::string::npos; at = line.find(prefix, at)) line.erase(at, prefix.size());
        return line;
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
                // MSBuild writes "File.cs(3,7): error CS0103: ... [GameScripts.csproj]"
                const bool isError = line.find(": error ") != std::string::npos || line.rfind("error", 0) == 0 ||
                    line.find("Build FAILED") != std::string::npos;
                const bool isWarn = !isError && line.find(": warning ") != std::string::npos;
                const size_t project = line.rfind(" [");
                if ((isError || isWarn) && project != std::string::npos && line.back() == ']' &&
                    line.find("proj", project) != std::string::npos)
                    line.erase(project);
                m_console.Add(isError ? Sage::LogLevel::Error : isWarn ? Sage::LogLevel::Warn : Sage::LogLevel::Info,
                    "[build] " + ShortPaths(line));
            }
            start = end + 1;
        }
        m_holdAttach = false;
        if (r.ok) {
            m_builtStamp = m_buildingStamp;
            m_failedStamp.clear();
            SAGE_LOG_INFO("[scripting] build succeeded in %.1f s", r.seconds);
            if (m_scripts) m_scripts->ReloadIfChanged();   // loads the new scripts (and restarts the run if the game is playing)
        }
        else {
            m_failedStamp = m_buildingStamp;
            SAGE_LOG_ERROR("Scripts: build FAILED (exit code %d), see the red lines above", r.exitCode);
            m_showConsole = true;
        }
        if (m_playWhenBuilt) {
            m_playWhenBuilt = false;
            if (r.ok) m_startAfterBuild = true;   // started from OnUI
            else {
                m_status = "Not started: the scripts have errors";
                SAGE_LOG_ERROR("Play was cancelled. Fix the errors, or press Play again to run the last scripts that built");
            }
        }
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

        if (IconButton("##play", m_playing ? Icon::Stop : Icon::Play, m_playing || m_playWhenBuilt, true)) {
            if (m_playing)            StopPlay();
            else if (m_playWhenBuilt) m_playWhenBuilt = false;   // pressed again while building: do not start
            else                      RequestPlay();
        }
        ImGui::SameLine();
        if (IconButton("##pause", Icon::Pause, m_paused, m_playing)) m_paused = !m_paused;
        ImGui::SameLine();
        if (IconButton("##step", Icon::Step, false, m_playing)) { m_paused = true; m_stepRequested = true; }
        if (m_playWhenBuilt) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.35f, 1.0f), "Building scripts...");
        }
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
        float minX = 0.0f, minY = 0.0f, maxX = static_cast<float>(std::max(1, m_level.tilemap.width)), maxY = static_cast<float>(std::max(1, m_level.tilemap.height));
        if (m_level.tilemap.width <= 0) {   // no built-in level: frame whatever the scene holds
            bool any = false;
            m_scene->World().each([&](const Sage::Sprite&, const Sage::WorldTransform& wt) {
                const float x = wt.matrix[3][0], y = wt.matrix[3][1];
                if (!any) { minX = maxX = x; minY = maxY = y; any = true; }
                minX = std::min(minX, x); maxX = std::max(maxX, x); minY = std::min(minY, y); maxY = std::max(maxY, y);
            });
            if (!any) { minX = 0.0f; minY = 0.0f; maxX = 20.0f; maxY = 12.0f; }
            minX -= 0.5f; minY -= 0.5f; maxX += 0.5f; maxY += 0.5f;
        }
        const float w = maxX - minX, h = maxY - minY;
        m_sceneCamera.position = Sage::Vec2((minX + maxX) * 0.5f, (minY + maxY) * 0.5f);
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

    // Moves every selected object by a world-space delta (a child moves by the same world amount as its parent).
    void MoveSelected(Sage::Vec2 worldDelta) {
        const Sage::ComponentInfo* info = Sage::ComponentRegistry::Get().Find("Transform");
        if (!info) return;
        std::vector<Sage::MultiSetComponentCommand::Item> items;
        for (const Sage::Guid& g : Sage::SelectedTopLevel(m_editorCtx)) {
            flecs::entity e = m_scene->FindByGuid(g);
            nlohmann::json before;
            if (e.id() == 0 || !info->toJson(e, before)) continue;
            items.push_back({ g, before, MovedTransform(e, before, worldDelta) });
        }
        m_editorCtx.SetComponentOnMany("Transform", std::move(items), "Move Entity");
    }

    // `before` with the position shifted by a world-space delta, expressed in the parent's space.
    static nlohmann::json MovedTransform(flecs::entity e, const nlohmann::json& before, Sage::Vec2 worldDelta) {
        Sage::Vec2 d = worldDelta;
        const flecs::entity parent = e.parent();
        if (parent.id() != 0)
            if (const Sage::WorldTransform* pw = parent.try_get<Sage::WorldTransform>()) {
                const Sage::Vec4 v = glm::inverse(pw->matrix) * Sage::Vec4(worldDelta.x, worldDelta.y, 0.0f, 0.0f);
                d = Sage::Vec2(v.x, v.y);
            }
        nlohmann::json after = before;
        after["position"] = nlohmann::json::array({ before["position"][0].get<float>() + d.x,
                                                    before["position"][1].get<float>() + d.y,
                                                    before["position"][2].get<float>() });
        return after;
    }

    void DrawSceneView() {
        ImGui::SetScrollY(0.0f);   // the view fills the window; never let a few pixels of overflow scroll the toolbar away
        // The docked window's content starts below its tab bar: offset from where the cursor is, not from 0.
        ImGui::SetCursorPos(ImVec2(ImGui::GetStyle().ItemSpacing.x, ImGui::GetCursorPosY() + ImGui::GetStyle().ItemSpacing.y));
        {   // tool buttons: Q hand, W move, E rotate, R scale
            static const char* const names[4] = { "Hand (Q)", "Move (W)", "Rotate (E)", "Scale (R)" };
            for (int t = 0; t < 4; ++t) {
                const bool on = m_tool == t;
                if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
                if (ImGui::Button(names[t])) m_tool = t;
                if (on) ImGui::PopStyleColor();
                ImGui::SameLine();
            }
        }
        ImGui::Checkbox("Colliders", &m_ctx.debugDraw);
        ImGui::SameLine();
        ImGui::Checkbox("Grid", &m_showGrid);
        ImGui::SameLine();
        ImGui::Checkbox("Trackpad", &m_trackpadNav);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("On: two-finger scroll pans, pinch (or Ctrl + scroll) zooms.\nOff: the wheel zooms (mouse).");
        ImGui::SameLine();
        const bool frame = ImGui::Button("Frame level");
        ImGui::SameLine();
        bool frameSelected = ImGui::Button("Frame selected (F)");
        ImGui::SameLine();
        ImGui::TextDisabled("Pan: right / middle drag, Space or Alt + left drag    Zoom: wheel (Trackpad on: pinch)    Left: select and move    F: frame selected    Ctrl+D: duplicate    Del: delete%s", m_playing ? "    (playing: edits are discarded on Stop)" : "");
        ImGui::SetCursorPosX(0.0f);

        ImVec2 size;
        const ImVec2 p0 = BeginView(m_sceneView, size);
        if (frame || !m_sceneCameraFramed) FrameLevel(size.x / size.y);

        if (m_sceneRT) ImGui::Image(ImTextureRef(TextureId(m_sceneRT.get())), size);
        else           ImGui::Dummy(size);

        ImGui::SetCursorScreenPos(p0);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);   // keyboard navigation must not scroll the window to "reveal" this huge item
        ImGui::InvisibleButton("##sceneinput", size,
            ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        ImGui::PopItemFlag();
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        const ImGuiIO& io = ImGui::GetIO();
        const Sage::Vec2 viewport(size.x, size.y);
        const Sage::Vec2 mouse(io.MousePos.x - p0.x, io.MousePos.y - p0.y);
        if (m_editorCtx.Editing() && ImGui::BeginDragDropTarget()) {   // a prefab dragged from the Project panel
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SAGE_PREFAB")) {
                const std::string rel(static_cast<const char*>(payload->Data));
                const Sage::Vec2 at = m_sceneCamera.ScreenToWorld(mouse, viewport);
                Sage::InstantiatePrefabAsset(m_editorCtx, rel, at.x, at.y, true);
            }
            ImGui::EndDragDropTarget();
        }

        const float perPixel = m_sceneCamera.orthoHeight / size.y;
        // A trackpad sends the wheel as two-finger scroll; a pinch arrives as Ctrl + wheel.
        const bool zoomWheel = m_trackpadNav ? io.KeyCtrl : !io.KeyShift;
        if (hovered && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f)) {
            if (zoomWheel) {   // zoom around the cursor
                const float amount = io.MouseWheel != 0.0f ? io.MouseWheel : io.MouseWheelH;
                const Sage::Vec2 before = m_sceneCamera.ScreenToWorld(mouse, viewport);
                m_sceneCamera.orthoHeight = std::clamp(m_sceneCamera.orthoHeight * std::exp(-amount * 0.12f), 1.0f, 500.0f);
                const Sage::Vec2 after = m_sceneCamera.ScreenToWorld(mouse, viewport);
                m_sceneCamera.position = m_sceneCamera.position + (before - after);
            } else {           // pan (about 50 pixels per wheel notch)
                float dx = io.MouseWheelH, dy = io.MouseWheel;
                if (!m_trackpadNav && io.KeyShift && dx == 0.0f) { dx = dy; dy = 0.0f; }   // Shift + wheel = sideways
                m_sceneCamera.position.x -= dx * 50.0f * perPixel;
                m_sceneCamera.position.y += dy * 50.0f * perPixel;
            }
        }
        // Pan with the right / middle button, or Space / Alt + left button (for a trackpad with no other buttons).
        const bool leftPan = (ImGui::IsKeyDown(ImGuiKey_Space) || io.KeyAlt) && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && (ImGui::IsKeyDown(ImGuiKey_Space) || io.KeyAlt)) m_panningLeft = true;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_panningLeft = false;
        if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) ||
                       (m_panningLeft && leftPan))) {
            m_sceneCamera.position.x -= io.MouseDelta.x * perPixel;
            m_sceneCamera.position.y += io.MouseDelta.y * perPixel;
            Sage::InfiniteDrag::Request();   // the pointer wraps at the window edge so the pan can go on
        }

        // Shortcuts while the pointer is over the Scene view: F frames the selection, Delete removes it,
        // Ctrl+D duplicates it, Escape deselects.
        if (hovered && !io.WantTextInput) {
            if (ImGui::IsKeyPressed(ImGuiKey_F, false) && !io.KeyCtrl) frameSelected = true;
            if (!io.KeyCtrl && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) m_tool = 0;
                if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_tool = 1;
                if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_tool = 2;
                if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_tool = 3;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) m_editorCtx.selected = Sage::Guid{};
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) Sage::DeleteSelected(m_editorCtx);
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) Sage::DuplicateSelected(m_editorCtx);
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) {
                std::vector<Sage::Guid> all;
                for (flecs::entity e : m_scene->AllEntities()) all.push_back(m_scene->GetGuid(e));
                m_editorCtx.SetSelection(all);
            }
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) Sage::CopySelected(m_editorCtx);
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) {   // pastes at the pointer
                const Sage::Vec2 at = m_sceneCamera.ScreenToWorld(mouse, viewport);
                Sage::PasteClipboard(m_editorCtx, true, at.x, at.y);
            }
        }
        if (frameSelected) {
            const flecs::entity sel = m_scene->FindByGuid(m_editorCtx.selected);
            if (const Sage::WorldTransform* wt = sel.id() ? sel.try_get<Sage::WorldTransform>() : nullptr) {
                m_sceneCamera.position = Sage::Vec2(wt->matrix[3].x, wt->matrix[3].y);
                m_sceneCamera.orthoHeight = std::clamp(m_sceneCamera.orthoHeight, 1.0f, 12.0f);
                if (const Sage::Sprite* sp = sel.try_get<Sage::Sprite>())
                    m_sceneCamera.orthoHeight = std::clamp(std::max(sp->size.x, sp->size.y) * 4.0f, 4.0f, 60.0f);
            }
        }

        // ---- tools -------------------------------------------------------------------------------------------------
        const Sage::Vec2 mouseWorld = m_sceneCamera.ScreenToWorld(mouse, viewport);
        const flecs::entity selEnt = m_scene->FindByGuid(m_editorCtx.selected);
        const Sage::WorldTransform* selWt = selEnt.id() ? selEnt.try_get<Sage::WorldTransform>() : nullptr;
        const Sage::Vec2 selPos = selWt ? Sage::Vec2(selWt->matrix[3][0], selWt->matrix[3][1]) : Sage::Vec2(0, 0);
        const bool canGizmo = selWt && m_tool >= 1 && m_editorCtx.Editing();

        m_gizmoHover = (canGizmo && hovered && m_gizmoDrag == 0 && !m_panningLeft) ? HitGizmo(mouseWorld, selPos, perPixel) : 0;
        if (m_tool == 0 && hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !m_panningLeft) {
            if (m_tool == 0) {
                // hand: left drag pans (below)
            } else if (canGizmo && m_gizmoHover != 0) {
                BeginGizmoDrag(m_gizmoHover, mouseWorld, selPos);
            } else {
                const flecs::entity hit = PickEntity(mouseWorld);
                const bool additive = io.KeyCtrl || io.KeySuper || io.KeyShift;   // Ctrl / Cmd / Shift: add to or remove from the selection
                const Sage::Guid hitGuid = hit.id() != 0 ? m_scene->GetGuid(hit) : Sage::Guid{};
                if (hit.id() == 0) {
                    if (!additive) m_editorCtx.selected = Sage::Guid{};
                    m_marquee = true;   // dragging on empty space draws a selection box
                    m_marqueeStartScreen = io.MousePos;
                    m_marqueeStartWorld = mouseWorld;
                    m_movingSelection = false;
                } else if (additive) {
                    m_editorCtx.ToggleSelect(hitGuid);
                    m_movingSelection = false;
                } else {
                    if (!m_editorCtx.IsSelected(hitGuid)) m_editorCtx.selected = hitGuid;   // clicking inside a group keeps the group, so it can be dragged
                    m_movingSelection = m_tool == 1 && m_editorCtx.Editing();               // dragging the object itself moves it with the Move tool
                }
            }
        }
        if (m_tool == 0 && active && !m_panningLeft && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
            m_sceneCamera.position.x -= io.MouseDelta.x * perPixel;
            m_sceneCamera.position.y += io.MouseDelta.y * perPixel;
            Sage::InfiniteDrag::Request();
        }
        if (m_gizmoDrag != 0) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && selWt) ApplyGizmoDrag(mouseWorld, io.KeyCtrl);
            else { m_gizmoDrag = 0; Sage::EndEditorGesture(); }   // the whole drag is one undo step
        }
        if (m_movingSelection && !m_panningLeft && active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) &&
            (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
            MoveSelected(Sage::Vec2(io.MouseDelta.x * perPixel, -io.MouseDelta.y * perPixel));
        }
        if (m_marquee) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(m_marqueeStartScreen, io.MousePos, IM_COL32(60, 140, 220, 40));
                dl->AddRect(m_marqueeStartScreen, io.MousePos, IM_COL32(90, 170, 255, 220));
            } else {
                m_marquee = false;
                const Sage::Vec2 lo(std::min(m_marqueeStartWorld.x, mouseWorld.x), std::min(m_marqueeStartWorld.y, mouseWorld.y));
                const Sage::Vec2 hi(std::max(m_marqueeStartWorld.x, mouseWorld.x), std::max(m_marqueeStartWorld.y, mouseWorld.y));
                if (hi.x - lo.x > perPixel * 3.0f || hi.y - lo.y > perPixel * 3.0f) {   // a plain click is not a box
                    std::vector<Sage::Guid> picked;
                    if (io.KeyCtrl || io.KeySuper || io.KeyShift) picked = m_editorCtx.Selection();
                    for (flecs::entity e : m_scene->AllEntities()) {
                        const Sage::WorldTransform* wt = e.try_get<Sage::WorldTransform>();
                        if (!wt) continue;
                        Sage::Vec2 half(0.0f, 0.0f);
                        if (const Sage::Sprite* sp = e.try_get<Sage::Sprite>())
                            half = Sage::Vec2(sp->size.x * std::hypot(wt->matrix[0][0], wt->matrix[0][1]),
                                              sp->size.y * std::hypot(wt->matrix[1][0], wt->matrix[1][1])) * 0.5f;
                        const float cx = wt->matrix[3][0], cy = wt->matrix[3][1];
                        if (cx + half.x < lo.x || cx - half.x > hi.x || cy + half.y < lo.y || cy - half.y > hi.y) continue;   // outside the box
                        const Sage::Guid g = m_scene->GetGuid(e);
                        if (std::find(picked.begin(), picked.end(), g) == picked.end()) picked.push_back(g);
                    }
                    m_editorCtx.SetSelection(picked);
                }
            }
        }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_movingSelection) {
            m_movingSelection = false;
            Sage::EndEditorGesture();   // the whole drag is one undo step
        }
    }

    // ---- gizmos (Move / Rotate / Scale handles) ----------------------------------------------------------------------
    // Handle ids: 1 = X axis, 2 = Y axis, 3 = free move / uniform scale, 4 = rotation ring.
    static constexpr float kArmPx = 70.0f, kRingPx = 60.0f;

    int HitGizmo(Sage::Vec2 m, Sage::Vec2 pos, float pp) const {
        const float arm = kArmPx * pp;
        const Sage::Vec2 d = m - pos;
        if (m_tool == 2) {
            const float r = std::hypot(d.x, d.y);
            return std::fabs(r - kRingPx * pp) <= 8.0f * pp ? 4 : 0;
        }
        if (std::fabs(d.x) <= 9.0f * pp && std::fabs(d.y) <= 9.0f * pp) return 3;
        if (std::hypot(d.x - arm, d.y) <= 12.0f * pp || (std::fabs(d.y) <= 6.0f * pp && d.x > 0 && d.x < arm)) return 1;
        if (std::hypot(d.x, d.y - arm) <= 12.0f * pp || (std::fabs(d.x) <= 6.0f * pp && d.y > 0 && d.y < arm)) return 2;
        return 0;
    }

    void BeginGizmoDrag(int handle, Sage::Vec2 mouseWorld, Sage::Vec2 pos) {
        const Sage::ComponentInfo* info = Sage::ComponentRegistry::Get().Find("Transform");
        if (!info) return;
        m_gizmoStarts.clear();
        for (const Sage::Guid& g : Sage::SelectedTopLevel(m_editorCtx)) {   // the whole selection moves / turns / scales together
            flecs::entity e = m_scene->FindByGuid(g);
            nlohmann::json j;
            if (e.id() != 0 && info->toJson(e, j)) m_gizmoStarts.emplace_back(g, std::move(j));
        }
        if (m_gizmoStarts.empty()) return;
        m_gizmoDrag = handle;
        m_gizmoStartMouse = mouseWorld;
        m_gizmoPivot = pos;
        m_gizmoStartAngle = std::atan2(mouseWorld.y - pos.y, mouseWorld.x - pos.x);
        const Sage::Vec2 d = mouseWorld - pos;
        m_gizmoStartDist = handle == 1 ? d.x : handle == 2 ? d.y : std::hypot(d.x, d.y);
        if (std::fabs(m_gizmoStartDist) < 1e-3f) m_gizmoStartDist = 1.0f;
    }

    void ApplyGizmoDrag(Sage::Vec2 mouseWorld, bool snap) {
        const Sage::ComponentInfo* info = Sage::ComponentRegistry::Get().Find("Transform");
        if (!info || m_gizmoStarts.empty()) return;
        const auto snapTo = [&](float v, float step) { return snap ? std::round(v / step) * step : v; };

        // What the drag means, the same for every selected object.
        Sage::Vec2 worldDelta(0, 0);
        float angle = 0.0f, factor = 1.0f;
        if (m_tool == 1) {
            Sage::Vec2 d = mouseWorld - m_gizmoStartMouse;
            if (m_gizmoDrag == 1) d.y = 0.0f;
            if (m_gizmoDrag == 2) d.x = 0.0f;
            Sage::Vec2 p = m_gizmoPivot + d;   // snapping moves the primary object onto the grid; the others keep their distance to it
            if (m_gizmoDrag != 2) p.x = snapTo(p.x, 0.5f);
            if (m_gizmoDrag != 1) p.y = snapTo(p.y, 0.5f);
            worldDelta = p - m_gizmoPivot;
        }
        else if (m_tool == 2) {
            angle = std::atan2(mouseWorld.y - m_gizmoPivot.y, mouseWorld.x - m_gizmoPivot.x) - m_gizmoStartAngle;
            if (snap) angle = std::round(angle / (3.14159265f / 12.0f)) * (3.14159265f / 12.0f);   // 15 degree steps
        }
        else if (m_tool == 3) {
            const Sage::Vec2 d = mouseWorld - m_gizmoPivot;
            const float cur = m_gizmoDrag == 1 ? d.x : m_gizmoDrag == 2 ? d.y : std::hypot(d.x, d.y);
            factor = std::max(0.02f, cur / m_gizmoStartDist);
        }

        std::vector<Sage::MultiSetComponentCommand::Item> items;
        for (const auto& [guid, start] : m_gizmoStarts) {
            flecs::entity e = m_scene->FindByGuid(guid);
            nlohmann::json before;
            if (e.id() == 0 || !info->toJson(e, before)) continue;
            nlohmann::json after = start;
            if (m_tool == 1) {
                after = MovedTransform(e, start, worldDelta);
            }
            else if (m_tool == 2) {   // each object turns around its own centre
                const Sage::Quat q0(start["rotation"][3].get<float>(), start["rotation"][0].get<float>(),
                                    start["rotation"][1].get<float>(), start["rotation"][2].get<float>());
                const Sage::Quat q = glm::normalize(glm::angleAxis(angle, Sage::Vec3(0, 0, 1)) * q0);
                after["rotation"] = nlohmann::json::array({ q.x, q.y, q.z, q.w });
            }
            else if (m_tool == 3) {
                float sx = start["scale"][0].get<float>(), sy = start["scale"][1].get<float>();
                if (m_gizmoDrag != 2) sx = snapTo(sx * factor, 0.1f);
                if (m_gizmoDrag != 1) sy = snapTo(sy * factor, 0.1f);
                after["scale"] = nlohmann::json::array({ sx, sy, start["scale"][2].get<float>() });
            }
            items.push_back({ guid, before, after });
        }
        m_editorCtx.SetComponentOnMany("Transform", std::move(items), m_tool == 1 ? "Move Entity" : m_tool == 2 ? "Rotate Entity" : "Scale Entity");
    }

    void DrawGizmo(Sage::Vec2 pos, float pp) {
        const Sage::Vec4 red(0.95f, 0.3f, 0.3f, 1.0f), green(0.4f, 0.9f, 0.4f, 1.0f), blue(0.4f, 0.65f, 1.0f, 1.0f), yellow(1.0f, 0.9f, 0.2f, 1.0f);
        const auto col = [&](int id, const Sage::Vec4& c) { return (m_gizmoDrag == id || (m_gizmoDrag == 0 && m_gizmoHover == id)) ? yellow : c; };
        const float arm = kArmPx * pp, t = 2.0f * pp, h = 5.0f * pp;
        if (m_tool == 2) {
            const float r = kRingPx * pp;
            const int n = 64;
            for (int i = 0; i < n; ++i) {
                const float a0 = 6.2831853f * i / n, a1 = 6.2831853f * (i + 1) / n;
                m_renderer->DrawLine(Sage::Vec2(pos.x + r * std::cos(a0), pos.y + r * std::sin(a0)),
                                     Sage::Vec2(pos.x + r * std::cos(a1), pos.y + r * std::sin(a1)), t, col(4, blue), 101);
            }
            return;
        }
        m_renderer->DrawLine(pos, Sage::Vec2(pos.x + arm, pos.y), t, col(1, red), 101);
        m_renderer->DrawLine(pos, Sage::Vec2(pos.x, pos.y + arm), t, col(2, green), 101);
        m_renderer->DrawQuad(Sage::Vec2(pos.x + arm, pos.y), Sage::Vec2(h * 2, h * 2), m_tool == 1 ? 0.7853982f : 0.0f, col(1, red), 102);
        m_renderer->DrawQuad(Sage::Vec2(pos.x, pos.y + arm), Sage::Vec2(h * 2, h * 2), m_tool == 1 ? 0.7853982f : 0.0f, col(2, green), 102);
        m_renderer->DrawQuad(pos, Sage::Vec2(h * 1.8f, h * 1.8f), 0.0f, col(3, Sage::Vec4(0.9f, 0.9f, 0.9f, 1.0f)), 102);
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
        if (lw > 0 && lh > 0) m_renderer->DrawRect(Sage::Vec2(lw * 0.5f, lh * 0.5f), Sage::Vec2(lw, lh), 0.0f, perPixel * 2.0f, Sage::Vec4(0.35f, 0.7f, 1.0f, 0.6f), -40);
    }

    void DrawSelection(float h) {
        const float perPixel = m_sceneCamera.orthoHeight / h;
        const std::vector<Sage::Guid> all = m_editorCtx.Selection();
        for (const Sage::Guid& g : all) {
            const bool primary = g == m_editorCtx.selected;
            const flecs::entity e = m_scene->FindByGuid(g);
            if (e.id() == 0) continue;
            const Sage::WorldTransform* wt = e.try_get<Sage::WorldTransform>();
            if (!wt) continue;

            const Sage::Vec4 orange = primary ? Sage::Vec4(1.0f, 0.6f, 0.1f, 1.0f) : Sage::Vec4(1.0f, 0.8f, 0.45f, 0.9f);   // the primary is the strongest
            const Sage::Vec2 pos(wt->matrix[3][0], wt->matrix[3][1]);
            if (const Sage::Sprite* sprite = e.try_get<Sage::Sprite>()) {
                const float angle = std::atan2(wt->matrix[0][1], wt->matrix[0][0]);
                const Sage::Vec2 size(sprite->size.x * std::hypot(wt->matrix[0][0], wt->matrix[0][1]),
                    sprite->size.y * std::hypot(wt->matrix[1][0], wt->matrix[1][1]));
                m_renderer->DrawRect(pos, size, angle, perPixel * (primary ? 2.5f : 1.8f), orange, 100);
            }
            else {
                const float arm = perPixel * 10.0f;
                m_renderer->DrawLine(Sage::Vec2(pos.x - arm, pos.y), Sage::Vec2(pos.x + arm, pos.y), perPixel * 2.0f, orange, 100);
                m_renderer->DrawLine(Sage::Vec2(pos.x, pos.y - arm), Sage::Vec2(pos.x, pos.y + arm), perPixel * 2.0f, orange, 100);
            }
            if (primary && m_tool >= 1 && m_editorCtx.Editing()) DrawGizmo(pos, perPixel);
        }
    }

    // ---- Game view -----------------------------------------------------------------------------------------------
    void DrawGameView() {
        m_gameFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

        // The Game panel is an ImGui window, so ImGui "wants" the keyboard and mouse, and the engine hides them from the
        // game. The engine reads them at the start of a frame, before any game code runs, so the request to let them
        // through has to be made here, during the UI, every frame.
        if (m_playing && m_gameFocused && !ImGui::GetIO().WantTextInput) ImGui::SetNextFrameWantCaptureKeyboard(false);
        if (m_playing && ImGui::IsWindowHovered()) ImGui::SetNextFrameWantCaptureMouse(false);

        ImVec2 size;
        const ImVec2 p0 = BeginView(m_gameView, size);

        if (m_playing && m_gameRT) {
            ImGui::Image(ImTextureRef(TextureId(m_gameRT.get())), size);

            // Pointer and typed characters for the in-game UI (pixels of the game screen, origin at the bottom-left).
            ImGuiIO& io = ImGui::GetIO();
            const ImVec2 mp = io.MousePos;
            m_ctx.mouseX = (mp.x - p0.x) * io.DisplayFramebufferScale.x;
            m_ctx.mouseY = m_gameView.h - (mp.y - p0.y) * io.DisplayFramebufferScale.y;
            m_ctx.mouseInside = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) || m_gameFocused;
            m_ctx.mouseInside = m_ctx.mouseInside && mp.x >= p0.x && mp.y >= p0.y && mp.x < p0.x + size.x && mp.y < p0.y + size.y;
            if (m_ctx.mouseInside) m_ctx.mouseWheel += io.MouseWheel;
            // SDL only reports typed characters while text input is on; the in-game text fields need them.
            if (m_gameFocused)
                for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
                    const ImWchar c = io.InputQueueCharacters[i];
                    if (c < 32 || c == 127) continue;
                    const uint32_t cp = c;
                    if (cp < 0x80) m_ctx.typedText += static_cast<char>(cp);
                    else if (cp < 0x800) { m_ctx.typedText += static_cast<char>(0xC0 | (cp >> 6)); m_ctx.typedText += static_cast<char>(0x80 | (cp & 0x3F)); }
                    else { m_ctx.typedText += static_cast<char>(0xE0 | (cp >> 12)); m_ctx.typedText += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); m_ctx.typedText += static_cast<char>(0x80 | (cp & 0x3F)); }
                }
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
        pass.colors[0].clearColor[0] = m_project.player.background[0]; pass.colors[0].clearColor[1] = m_project.player.background[1];
        pass.colors[0].clearColor[2] = m_project.player.background[2]; pass.colors[0].clearColor[3] = 1.0f;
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


    // A data asset was renamed: every reference to "Enemies/Orc" in another asset file or in a script field becomes the new path.
    void FixAssetReferences(const std::string& from, const std::string& to) {
        const std::string oldText = "\"" + from + "\"", oldTextExt = "\"" + from + ".asset\"", newText = "\"" + to + "\"";
        auto replaceAll = [](std::string& text, const std::string& a, const std::string& b) {
            bool any = false;
            for (size_t at = text.find(a); at != std::string::npos; at = text.find(a, at + b.size())) { text.replace(at, a.size(), b); any = true; }
            return any;
        };
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator it(m_project.AssetsDir(), ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec) || it->path().extension() != ".asset") continue;
            std::string text;
            { std::ifstream in(it->path(), std::ios::binary); text.assign(std::istreambuf_iterator<char>(in), {}); }
            const bool changed = replaceAll(text, oldTextExt, newText) | replaceAll(text, oldText, newText);
            if (changed) std::ofstream(it->path(), std::ios::binary | std::ios::trunc) << text;
        }
        if (m_scene) m_scene->World().each([&](flecs::entity e, Sage::Script& sc) {
            (void)e;
            if (sc.fields.empty()) return;
            replaceAll(sc.fields, oldTextExt, newText);
            replaceAll(sc.fields, oldText, newText);
        });
    }

    // ---- projects (File menu) -----------------------------------------------------------------------------------
    void SwitchProject(const std::filesystem::path& root) {
        Sage::EditorProject next;
        std::string error;
        if (!Sage::EditorProject::Load(root, next, &error)) { m_projectError = error; return; }
        SaveEditors();
        if (!m_playing && m_attachments && m_scene) m_attachments->SyncFrom(*m_scene);
        Sage::ProjectRegistry registry;
        registry.Load();
        registry.Touch(next);
        registry.Save();
        if (!Sage::ProjectHost::Relaunch(next.root)) { m_projectError = "Could not start the editor on " + Sage::PathToUtf8(next.root); return; }
        GetApp().Quit();   // the new editor window takes over
    }

    void DrawFileMenu() {
        ImGui::TextDisabled("Project: %s", m_project.name.c_str());
        if (ImGui::MenuItem("Save Scene", "Ctrl+S", false, !m_playing)) SaveScene();
        ImGui::Separator();
        if (ImGui::MenuItem("Build Game...", nullptr, false, !m_playing)) m_editor->OpenPanel("Build Game", "File menu");
        ImGui::Separator();
        if (ImGui::MenuItem("New Project...")) {
            m_openNewProject = true;
            m_newProjectError.clear();
            if (m_newProjectFolder[0] == 0) {
                const std::string def = Sage::PathToUtf8(Sage::ProjectHost::DefaultProjectsFolder());
                std::snprintf(m_newProjectFolder, sizeof(m_newProjectFolder), "%s", def.c_str());
            }
        }
        if (ImGui::MenuItem("Open Project...")) m_folderPick.Show(GetApp().GetWindow(), Sage::ProjectHost::DefaultProjectsFolder());
        if (ImGui::BeginMenu("Open Recent")) {
            Sage::ProjectRegistry registry;
            registry.Load();
            bool any = false;
            for (const auto& entry : registry.Entries()) {
                const std::filesystem::path path = Sage::PathFromUtf8(entry.path);
                std::error_code ec;
                if (!std::filesystem::exists(path / Sage::kProjectFileName, ec)) continue;
                any = true;
                const bool current = path.lexically_normal() == m_project.root.lexically_normal();
                const std::string label = entry.name + "   " + entry.path + "###recent_" + entry.path;
                if (ImGui::MenuItem(label.c_str(), nullptr, current, !current)) m_pendingOpen = path;
            }
            if (!any) ImGui::TextDisabled("No other projects yet");
            ImGui::EndMenu();
        }
    }

    void DrawProjectPopups() {
        std::string picked;
        if (m_folderPick.Take(picked)) {
            if (std::filesystem::exists(Sage::PathFromUtf8(picked) / Sage::kProjectFileName)) m_pendingOpen = Sage::PathFromUtf8(picked);
            else m_projectError = picked + " is not a SAGE project (no project.sage inside)";
        }
        std::string folderForNew;
        if (m_newFolderPick.Take(folderForNew))
            std::snprintf(m_newProjectFolder, sizeof(m_newProjectFolder), "%s", folderForNew.c_str());

        if (m_openNewProject) { ImGui::OpenPopup("New Project"); m_openNewProject = false; }
        if (ImGui::BeginPopupModal("New Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Name");
            ImGui::SetNextItemWidth(360.0f);
            ImGui::InputText("##pname", m_newProjectName, sizeof(m_newProjectName));
            ImGui::TextUnformatted("Location");
            ImGui::SetNextItemWidth(300.0f);
            ImGui::InputText("##pfolder", m_newProjectFolder, sizeof(m_newProjectFolder));
            ImGui::SameLine();
            if (ImGui::Button("Browse...")) m_newFolderPick.Show(GetApp().GetWindow(), Sage::PathFromUtf8(m_newProjectFolder));
            ImGui::TextDisabled("Creates <location>/<name>/ with Assets/ and Scripts/. You only write C#.");
            if (!m_newProjectError.empty()) ImGui::TextColored(ImVec4(1, 0.42f, 0.38f, 1), "%s", m_newProjectError.c_str());
            if (ImGui::Button("Create", ImVec2(120, 0))) {
                Sage::EditorProject created;
                if (Sage::ProjectHost::CreateProject(Sage::PathFromUtf8(m_newProjectFolder), m_newProjectName, created, &m_newProjectError)) {
                    m_pendingOpen = created.root;
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(120, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        if (!m_projectError.empty()) { ImGui::OpenPopup("Project problem"); }
        if (ImGui::BeginPopupModal("Project problem", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("%s", m_projectError.c_str());
            if (ImGui::Button("OK", ImVec2(120, 0))) { m_projectError.clear(); ImGui::CloseCurrentPopup(); }
            ImGui::EndPopup();
        }

        if (!m_pendingOpen.empty()) {
            const std::filesystem::path root = std::move(m_pendingOpen);
            m_pendingOpen.clear();
            SwitchProject(root);
        }
    }

    // ---- the "Platformer" panel ----------------------------------------------------------------------------------
    void DrawGameInfo() {
        ImGui::Text("Coins %d/%d   Deaths %d   Time %.1f s", m_ctx.coins, m_ctx.coinsTotal, m_ctx.deaths, m_ctx.time);
        ImGui::TextDisabled("%s", m_status.c_str());
        if (!m_scripts || !m_scripts->IsReady())
            ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "C# scripting is not running: press Build scripts in the Scripting panel");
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
    std::unique_ptr<Sage::ComponentSystems> m_systems;
    std::unique_ptr<SpriteSystem>       m_sprites;
    std::unique_ptr<Sage::ScriptEngine> m_scripts;
    std::unique_ptr<Sage::EditorShell>  m_editor;
    std::unique_ptr<Sage::InputActionsPanel> m_inputActions;
    Sage::EditorContext                 m_editorCtx;     // what the editor panels edit (separate from m_ctx, the script context)
    Sage::ConsoleLog                    m_console;
    std::unique_ptr<Sage::ScriptingPanel> m_scripting;
    Sage::ScriptBuild                   m_build;
    std::unique_ptr<Sage::ScriptAttachments> m_attachments;
    std::filesystem::path               m_scriptsDir;
    Stamp                               m_builtStamp, m_buildingStamp, m_failedStamp, m_seenStamp;
    float                               m_autoTimer = 0.0f, m_settleSeconds = 0.0f;
    int                                 m_autoSaveTick = 0;
    bool                                m_hadFocus = true;
    std::set<Sage::Guid>                m_authored;        // the objects that existed when Play was pressed
    float                               m_syncTimer = 0.0f;
    bool                                m_playWhenBuilt = false;
    bool                                m_startAfterBuild = false;
    bool                                m_showConsole = false;
    bool                                m_holdAttach = false;
    Profiler2DPanel                     m_profiler;
    std::filesystem::path               m_repoRoot;

    std::shared_ptr<Sage::TextAsset> m_levelAsset;
    Sage::Guid                       m_levelGuid;
    uint32_t                         m_listener = 0;
    bool                             m_reloadLevel = false;

    Sage::EditorProject              m_project;
    std::unique_ptr<Sage::PlayerSettingsPanel> m_playerSettings;
    Sage::ThumbnailCache m_thumbs;
    std::vector<RHI::TexturePtr> m_thumbTextures;
    std::unique_ptr<Sage::ExportPanel> m_exportPanel;
    std::unique_ptr<Sage::UiCanvasPanel> m_uiCanvas;
    bool                             m_hasLevel = false;   // the project ships Assets/Levels/level1.txt (Platformer sample)
    Sage::ProjectHost::FolderPick    m_folderPick, m_newFolderPick;
    std::filesystem::path            m_pendingOpen;
    std::string                      m_projectError;
    bool                             m_openNewProject = false;
    std::string                      m_newProjectError;
    char                             m_newProjectName[128] = "My Game";
    char                             m_newProjectFolder[512] = "";

    Sage::Level                      m_level;
    std::vector<Sage::Rect2D>        m_tileBoxes;

    Sage::Camera2D                   m_camera;        // the game camera, driven by the C# script through the native camera API
    Sage::Camera2D                   m_sceneCamera;   // the editor's Scene view camera
    bool                             m_sceneCameraFramed = false;
    bool                             m_showGrid = true;
    bool                             m_movingSelection = false;
    int            m_tool = 1;                 // 0 hand, 1 move, 2 rotate, 3 scale
    int            m_gizmoDrag = 0, m_gizmoHover = 0;
    Sage::Vec2     m_gizmoStartMouse{ 0, 0 }, m_gizmoPivot{ 0, 0 };
    float          m_gizmoStartAngle = 0.0f, m_gizmoStartDist = 1.0f;
    std::vector<std::pair<Sage::Guid, nlohmann::json>> m_gizmoStarts;   // the Transform of every selected object when the drag began
    bool           m_marquee = false;            // box select in progress
    ImVec2         m_marqueeStartScreen{ 0, 0 };
    Sage::Vec2     m_marqueeStartWorld{ 0, 0 };
    bool                             m_panningLeft = false;   // Space / Alt + left drag pans instead of selecting
    bool                             m_trackpadNav = false;   // scroll pans, pinch zooms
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