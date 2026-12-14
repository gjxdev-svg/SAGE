#pragma once

// The game as a player sees it: the engine runtime and the game's own data, nothing of the editor.
//
// One layer that opens a game folder (project.sage, Assets/, GameScripts.dll, controls.input, scene_scripts.json), loads
// its start scene and runs it: scripts, physics, sound and the in-game UI, drawn straight to the window. It shares its
// rules with the editor's Play mode (same script engine, same systems, same renderer) but has no panels, no undo and no
// asset editing. A development build (SAGE_PLAYER_DEV) adds the debug overlay in Player/DevOverlay.h.

#include "Core/BasePath.h"
#include "Application.h"
#include "Audio/AudioEngine.h"
#include "Core/Log.h"
#include "Game/PlaceholderArt.h"
#include "Game/ScriptAttachments.h"
#include "Input/ControlsFile.h"
#include "Layer.h"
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
#include "UI/EditorProject.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#ifdef SAGE_PLAYER_DEV
#include "Player/DevOverlay.h"
#endif

namespace Sage {

// Where a packaged game keeps its parts, relative to the executable (SDL's base path: the folder next to the program,
// Contents/Resources inside a macOS app).
struct PlayerPaths {
    std::filesystem::path gameRoot;       // project.sage, Assets/, GameScripts.dll ...
    std::filesystem::path runtimeDir;     // SageScriptCore.dll and its runtimeconfig

    std::filesystem::path GameAssembly() const { return gameRoot / "GameScripts.dll"; }
    std::filesystem::path Controls() const     { return gameRoot / "controls.input"; }
    std::filesystem::path Attachments() const  { return gameRoot / "scene_scripts.json"; }
};

}  // namespace Sage

class PlayerGame : public Layer {
public:
    PlayerGame(Sage::EditorProject project, Sage::PlayerPaths paths)
        : Layer("Player"), m_project(std::move(project)), m_paths(std::move(paths)) {}

    bool WantsContinuousFrames() const override { return true; }

    void OnAttach() override {
        Application& app = GetApp();
        RHI::Device& device = app.GetDevice();
        Sage::AssetManager& assets = app.GetAssets();

        auto factory = [&device] { return std::make_shared<TextureAsset>(&device); };
        for (const char* ext : { ".png", ".jpg", ".jpeg", ".bmp", ".tga" }) assets.RegisterLoader(ext, factory);

        m_renderer = std::make_unique<Renderer2D>(device);
        m_textures = std::make_unique<TextureLibrary>(&assets);

        m_atlas = std::make_shared<TextureAsset>(&device);
        const std::vector<uint8_t> atlasPixels = PlaceholderArt::BuildAtlas();
        m_atlas->CreateFromPixels(device, PlaceholderArt::kAtlasWidth, PlaceholderArt::kAtlasHeight,
                                  atlasPixels.data(), /*pixelated=*/true, "Placeholder atlas");
        m_textures->Register(AtlasGuid(), m_atlas);

        std::filesystem::path fontPath = assets.Root() / "Fonts" / "Roboto-Medium.ttf";
        std::error_code ec;
        if (!std::filesystem::exists(fontPath, ec)) {
            if (const char* base = Sage::BasePath()) fontPath = std::filesystem::path(base) / "Assets" / "Fonts" / "Roboto-Medium.ttf";
        }
        m_fontLoaded = m_font.Load(device, fontPath, 48.0f);
        if (!m_fontLoaded) SAGE_LOG_WARN("No HUD font found (%s): in-game text is off", fontPath.string().c_str());

        m_scene = std::make_unique<Sage::Scene>();
        m_sprites = std::make_unique<SpriteSystem>(*m_scene);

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

        Sage::ScriptEngineConfig cfg;
        cfg.runtimeConfig = m_paths.runtimeDir / "SageScriptCore.runtimeconfig.json";
        cfg.coreAssembly = m_paths.runtimeDir / "SageScriptCore.dll";
        cfg.gameAssembly = m_paths.GameAssembly();

        m_systems = std::make_unique<Sage::ComponentSystems>(*m_scene);
        m_scripts = std::make_unique<Sage::ScriptEngine>(*m_scene, app.GetInput());
        m_scripts->SetGameContext(&m_ctx);
        m_scripts->SetAssetRoot(assets.Root());
        if (!m_scripts->Start(cfg)) SAGE_LOG_ERROR("Scripting did not start: the game rules are C# scripts, so nothing will run");

        ApplyControls();

        // A tile level next to the other assets (the Platformer sample ships one); other games start with an empty world.
        m_hasLevel = LoadLevel();
        if (!m_hasLevel) RebuildPhysics();

        m_attachments = std::make_unique<Sage::ScriptAttachments>(m_paths.Attachments(), Sage::ScriptAttachments::Entry{});
        m_attachments->Load();

        std::string error;
        if (!Sage::SceneSerializer::Load(*m_scene, m_project.StartScenePath(), &error))
            SAGE_LOG_ERROR("Could not open the start scene %s: %s", m_project.startScene.c_str(), error.c_str());
        m_startScene = Sage::SceneSerializer::ToJson(*m_scene);
        m_scene->UpdateTransforms();

        const Sage::PlayerSettings& ps = m_project.player;
        SDL_Window* window = app.GetWindow();
        if (!ps.showCursor) SDL_HideCursor();
        if (ps.confineCursor) SDL_SetWindowMouseGrab(window, true);
        // Text input stays off until a text field has focus: with it on, macOS shows the accent picker when a key is held.

        LoadSplash();

#ifdef SAGE_PLAYER_DEV
        m_dev = std::make_unique<Sage::DevOverlay>();
        m_dev->Attach();
#endif
    }

    void OnDetach() override {
#ifdef SAGE_PLAYER_DEV
        m_dev.reset();
#endif
        m_systems.reset();
        m_scripts.reset();   // first: scripts get OnDestroy while the scene and physics still exist
        Sage::AudioEngine::Get().Shutdown();
        m_sprites.reset();
        m_physics.reset();
        m_scene.reset();
        m_textures.reset();
        m_renderer.reset();
        m_atlas.reset();
        m_splash.reset();
    }

    bool OnEvent(const SDL_Event& event) override {
        if (event.type == SDL_EVENT_TEXT_INPUT && event.text.text) m_ctx.typedText += event.text.text;
        else if (event.type == SDL_EVENT_MOUSE_WHEEL) m_ctx.mouseWheel += event.wheel.y;
        if (m_splashOn && (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) && m_splashTime > 0.8f) {
            m_splashTime = std::max(m_splashTime, m_splashTotal - kSplashFade);   // a key or click moves on to the fade out
            return true;
        }
#ifdef SAGE_PLAYER_DEV
        if (m_dev && m_dev->OnEvent(event, m_paused, m_stepRequested, m_ctx)) return true;
#endif
        return false;
    }

    void OnUpdate(float dt) override {
        SDL_Window* window = GetApp().GetWindow();
        const Sage::PlayerSettings& ps = m_project.player;
        const bool focused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        const bool background = !focused && !ps.runInBackground;

        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window, &pw, &ph);
        const float density = SDL_GetWindowPixelDensity(window);
        m_ctx.screenWidth = static_cast<float>(std::max(pw, 1));
        m_ctx.screenHeight = static_cast<float>(std::max(ph, 1));
        m_ctx.pixelDensity = density;

        float mx = 0.0f, my = 0.0f;
        SDL_GetMouseState(&mx, &my);
        m_ctx.mouseX = mx * density;
        m_ctx.mouseY = m_ctx.screenHeight - my * density;
        m_ctx.mouseInside = (SDL_GetWindowFlags(window) & SDL_WINDOW_MOUSE_FOCUS) != 0;

        if (m_splashOn) {   // the game has not started: no scripts, no physics, nothing of the game is heard or seen yet
            m_splashTime += dt;
            if (m_splashTime >= m_splashTotal) m_splashOn = false;
            m_ctx.typedText.clear();
            m_ctx.mouseWheel = 0.0f;
            return;
        }

        UpdateAudio(dt, focused, background);

        if (m_ctx.restartRequested) {
            m_ctx.restartRequested = false;
            Restart();
        }

        if (!background) {
            m_attachments->AttachToSpawned(*m_scene);   // the Player and friends appear while the game runs
            if (!m_paused) {
                m_scripts->Update(dt);
                m_systems->Update(dt * Sage::ScriptEngine::TimeScale());
            }
            else if (m_stepRequested) {
                constexpr float kStep = 1.0f / 60.0f;
                m_physics->Update(kStep, ps.subSteps);
                m_scripts->FixedUpdate(kStep);
                m_scripts->Update(kStep);
                m_systems->Update(kStep);
            }
        }
        m_stepRequested = false;
        m_ctx.typedText.clear();   // consumed by the scripts this frame
        {
            SDL_Window* window = GetApp().GetWindow();
            if (m_ctx.textWanted != SDL_TextInputActive(window)) {
                if (m_ctx.textWanted) SDL_StartTextInput(window); else SDL_StopTextInput(window);
            }
            m_ctx.textWanted = false;
        }
        m_ctx.mouseWheel = 0.0f;
        m_scene->UpdateTransforms();

#ifdef SAGE_PLAYER_DEV
        if (m_dev) m_dev->Update(dt, *m_renderer, m_physics->Stats());
#endif
    }

    // Physics at a fixed rate, then the scripts react to the fresh contacts.
    void OnFixedUpdate(float dt) override {
        if (!m_physics || m_paused || m_splashOn) return;
        const bool focused = (SDL_GetWindowFlags(GetApp().GetWindow()) & SDL_WINDOW_INPUT_FOCUS) != 0;
        if (!focused && !m_project.player.runInBackground) return;
        m_physics->Update(dt * Sage::ScriptEngine::TimeScale(), m_project.player.subSteps);
        m_scripts->FixedUpdate(dt);
    }

    void OnRender(float) override {
        RHI::CommandList* cmd = GetApp().GetCommandList();
        if (!cmd || !m_renderer || !m_renderer->IsValid()) return;
        RHI::Device& device = GetApp().GetDevice();

        const float fw = m_ctx.screenWidth, fh = m_ctx.screenHeight;
        const Sage::PlayerSettings& ps = m_project.player;

        if (m_splashOn) { RenderSplash(*cmd, device, fw, fh); return; }

        m_renderer->BeginFrame();
        RHI::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = device.GetBackbuffer();
        pass.colors[0].clearColor[0] = ps.background[0]; pass.colors[0].clearColor[1] = ps.background[1];
        pass.colors[0].clearColor[2] = ps.background[2]; pass.colors[0].clearColor[3] = 1.0f;
        cmd->BeginRenderPass(pass);

        m_renderer->Begin(*cmd, m_camera, fw, fh);   // world
        m_renderer->DrawTilemap(m_level.tilemap, *m_atlas, PlaceholderArt::kColumns, PlaceholderArt::kRows, Sage::Vec2(0, 0), 1.0f, 0);
        m_sprites->Submit(*m_renderer, *m_textures);
#ifdef SAGE_PLAYER_DEV
        if ((m_dev && m_dev->DrawColliders()) || m_ctx.debugDraw) DrawColliders();
#endif
        m_renderer->End();

        if (m_fontLoaded && m_scripts) {             // HUD and in-game UI, in pixels: drawn by the C# scripts
            m_renderer->Begin(*cmd, Sage::Camera2D::Screen(fw, fh), fw, fh);
            m_scripts->Render();
            m_renderer->End();
        }
        cmd->EndRenderPass();
    }

#ifdef SAGE_PLAYER_DEV
    void OnUI() override { if (m_dev) m_dev->Draw(m_paused, m_ctx); }
#endif

private:
    static constexpr float kSplashFade = 0.5f;

    // The splash: the game's icon and two lines of text (Player Settings), shown first, before any of the game runs.
    // The icon is the game's own; an export that fell back to the engine icon shows text only.
    void LoadSplash() {
        const Sage::PlayerSettings& ps = m_project.player;
        if (!ps.showSplash || !m_fontLoaded) return;
        m_splashTitle = !ps.splashTitle.empty() ? ps.splashTitle : (!ps.productName.empty() ? ps.productName : m_project.name);
        m_splashSub = ps.splashSubtitle;
        if (ps.splashShowIcon) {
            namespace fs = std::filesystem;
            std::error_code ec;
            fs::path icon;
            // 1. the splash's own icon (copied into the game by the export), 2. the one named in Player Settings,
            // 3. the game icon, unless that is only the engine's fallback
            if (fs::is_regular_file(m_paths.gameRoot / "splash_icon.png", ec)) icon = m_paths.gameRoot / "splash_icon.png";
            if (icon.empty() && !ps.splashIconPath.empty()) {
                fs::path chosen = Sage::PathFromUtf8(ps.splashIconPath);
                if (chosen.is_relative()) chosen = m_paths.gameRoot / chosen;
                if (fs::is_regular_file(chosen, ec)) icon = chosen;
            }
            if (icon.empty() && !fs::exists(m_paths.gameRoot / "icon_is_default", ec)) {
                if (!ps.iconPath.empty()) {
                    fs::path chosen = Sage::PathFromUtf8(ps.iconPath);
                    if (chosen.is_relative()) chosen = m_paths.gameRoot / chosen;
                    if (fs::is_regular_file(chosen, ec)) icon = chosen;
                }
                if (icon.empty() && fs::is_regular_file(m_paths.gameRoot / "icon.png", ec)) icon = m_paths.gameRoot / "icon.png";
            }
            if (!icon.empty()) {
                auto tex = std::make_shared<TextureAsset>(&GetApp().GetDevice());
                if (tex->Load(icon)) { tex->SetPixelated(false); m_splash = std::move(tex); }
            }
        }
        m_splashTotal = std::max(ps.splashSeconds, 2.0f * kSplashFade);
        m_splashOn = true;
    }

    void RenderSplash(RHI::CommandList& cmd, RHI::Device& device, float fw, float fh) {
        m_renderer->BeginFrame();
        RHI::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = device.GetBackbuffer();
        pass.colors[0].clearColor[0] = 0.004f; pass.colors[0].clearColor[1] = 0.004f;
        pass.colors[0].clearColor[2] = 0.006f; pass.colors[0].clearColor[3] = 1.0f;
        cmd.BeginRenderPass(pass);

        const float alpha = std::clamp(std::min(m_splashTime / kSplashFade, (m_splashTotal - m_splashTime) / kSplashFade), 0.0f, 1.0f);
        const bool hasSub = !m_splashSub.empty();
        const float unit = std::clamp(std::min(fw * 0.07f, fh * 0.16f), 28.0f, 150.0f);   // icon size; text scales from it
        const float titleH = unit * 0.62f, subH = unit * 0.24f, gap = unit * 0.22f;
        Sage::Vec2 titleSize = m_font.Measure(m_splashTitle, titleH);
        Sage::Vec2 subSize   = hasSub ? m_font.Measure(m_splashSub, subH) : Sage::Vec2(0, 0);
        float textW = std::max(titleSize.x, subSize.x);
        const float maxW = fw * 0.9f;                       // long text shrinks to fit the window
        const float iconW = m_splash ? unit : 0.0f;
        const float fit = std::min(1.0f, maxW / std::max(iconW + (m_splash ? gap : 0.0f) + textW, 1.0f));
        const float k = fit;
        const float tH = titleH * k, sH = subH * k, g = gap * k, iw = iconW * k;
        titleSize = m_font.Measure(m_splashTitle, tH);
        subSize   = hasSub ? m_font.Measure(m_splashSub, sH) : Sage::Vec2(0, 0);
        textW = std::max(titleSize.x, subSize.x);
        const float textBlockH = titleSize.y + (hasSub ? g * 0.5f + subSize.y : 0.0f);
        const float blockW = iw + (m_splash ? g : 0.0f) + textW;
        const float blockH = std::max(iw, textBlockH);
        const float x0 = (fw - blockW) * 0.5f, y0 = (fh - blockH) * 0.5f;

        m_renderer->Begin(cmd, Sage::Camera2D::Screen(fw, fh), fw, fh);
        if (m_splash)
            m_renderer->DrawSprite(m_splash.get(), Sage::Vec2(x0 + iw * 0.5f, fh - (y0 + blockH * 0.5f)), Sage::Vec2(iw, iw), 0.0f,
                                   Sage::Vec4(0, 0, 1, 1), Sage::Vec4(1, 1, 1, alpha), 0);
        // layout is top-down in pixels; the screen camera is y-up, so positions are flipped when drawn
        const float tx = x0 + (m_splash ? iw + g : 0.0f);
        const float ty = y0 + (blockH - textBlockH) * 0.5f;
        m_renderer->DrawText(m_font, m_splashTitle, Sage::Vec2(tx, fh - ty), tH, Sage::Vec4(0.93f, 0.93f, 0.96f, alpha), 0);
        if (hasSub)
            m_renderer->DrawText(m_font, m_splashSub, Sage::Vec2(tx, fh - (ty + titleSize.y + g * 0.5f)), sH, Sage::Vec4(0.62f, 0.64f, 0.72f, alpha), 0);
        m_renderer->End();
        cmd.EndRenderPass();
    }

    static Sage::Guid AtlasGuid() { return Sage::Guid{ 0x5341474500000001ull, 0x41544c4153000001ull }; }

    void ApplyControls() {
        std::error_code ec;
        if (!std::filesystem::exists(m_paths.Controls(), ec)) return;   // none shipped: the keys built into the scripts are used
        Sage::Controls::File file;
        std::vector<std::string> errors;
        if (Sage::Controls::LoadFile(m_paths.Controls(), file, errors)) Sage::Controls::Apply(GetApp().GetInput(), file);
        else for (const std::string& e : errors) SAGE_LOG_WARN("controls.input: %s", e.c_str());
    }

    bool LoadLevel() {
        const std::filesystem::path file = GetApp().GetAssets().Root() / "Levels" / "level1.txt";
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Sage::Level level;
        std::string error;
        if (!Sage::ParseLevel(text, level, &error)) { SAGE_LOG_ERROR("Level error: %s", error.c_str()); return false; }
        m_level = std::move(level);
        m_tileBoxes.clear();
        Sage::MergeSolidTiles(m_level.tilemap, 1.0f, m_tileBoxes);
        RebuildPhysics();
        return true;
    }

    void RebuildPhysics() {
        if (m_scripts) m_scripts->SetPhysics(nullptr);
        m_physics.reset();
        m_physics = std::make_unique<Sage::Physics2D>(*m_scene, Sage::Vec2(0.0f, m_project.player.gravityY));
        if (m_scripts) m_scripts->SetPhysics(m_physics.get());
        m_physics->CreateStaticBoxes(m_tileBoxes);
    }

    // The game asked to start over: everything it made goes away and the start scene comes back.
    void Restart() {
        m_scripts->SetPhysics(nullptr);
        m_physics.reset();
        m_scene->Clear();
        RebuildPhysics();
        m_scripts->Update(0.0f);   // the old scripts notice their entities are gone
        m_scripts->EndPlay();
        std::string error;
        if (!Sage::SceneSerializer::FromJson(*m_scene, m_startScene, &error)) SAGE_LOG_ERROR("Could not restore the start scene: %s", error.c_str());
        m_scene->UpdateTransforms();
        m_ctx.coins = m_ctx.coinsTotal = m_ctx.deaths = 0;
        m_ctx.time = 0.0f;
        Sage::ScriptEngine::ResetTimeScale();
    }

    void UpdateAudio(float dt, bool focused, bool background) {
        Sage::AudioEngine& audio = Sage::AudioEngine::Get();
        const Sage::PlayerSettings& ps = m_project.player;
        const float master = (ps.muteInBackground && !focused) ? 0.0f : ps.masterVolume;
        if (m_audioForce || master != m_audioApplied[0] || ps.musicVolume != m_audioApplied[1] || ps.effectsVolume != m_audioApplied[2]) {
            audio.SetBusVolume(Sage::AudioBus::Master, master);
            audio.SetBusVolume(Sage::AudioBus::Music, ps.musicVolume);
            audio.SetBusVolume(Sage::AudioBus::Effects, ps.effectsVolume);
            m_audioApplied[0] = master; m_audioApplied[1] = ps.musicVolume; m_audioApplied[2] = ps.effectsVolume;
            m_audioForce = false;
        }
        audio.SetListener(m_camera.position.x, m_camera.position.y);
        audio.PauseAll(m_paused || background);
        audio.Update(dt);
    }

    void DrawColliders() {
        const Sage::Vec4 green(0.2f, 1.0f, 0.3f, 1), yellow(1.0f, 0.9f, 0.2f, 1);
        for (const Sage::Rect2D& r : m_tileBoxes) m_renderer->DrawRect(r.center, r.halfSize * 2.0f, 0.0f, 0.05f, green, 20);
        m_scene->World().each([&](const Sage::RigidBody2D& rb, const Sage::BoxCollider2D& col, const Sage::WorldTransform& wt) {
            const float angle = std::atan2(wt.matrix[0][1], wt.matrix[0][0]);
            const float c = std::cos(angle), s = std::sin(angle);
            const Sage::Vec2 centre(wt.matrix[3][0] + c * col.offset.x - s * col.offset.y, wt.matrix[3][1] + s * col.offset.x + c * col.offset.y);
            m_renderer->DrawRect(centre, col.size, angle, 0.04f, rb.type == 0 ? green : yellow, 20);
        });
    }

    Sage::EditorProject m_project;
    Sage::PlayerPaths   m_paths;

    std::unique_ptr<Renderer2D>      m_renderer;
    std::unique_ptr<TextureLibrary>  m_textures;
    std::shared_ptr<TextureAsset>    m_atlas;
    Font                             m_font;
    bool                             m_fontLoaded = false;
    std::shared_ptr<TextureAsset>    m_splash;
    bool                             m_splashOn = false;
    std::string                      m_splashTitle, m_splashSub;
    float                            m_splashTime = 0.0f, m_splashTotal = 0.0f;

    std::unique_ptr<Sage::Scene>             m_scene;
    std::unique_ptr<SpriteSystem>            m_sprites;
    std::unique_ptr<Sage::Physics2D>         m_physics;
    std::unique_ptr<Sage::ComponentSystems>  m_systems;
    std::unique_ptr<Sage::ScriptEngine>      m_scripts;
    std::unique_ptr<Sage::ScriptAttachments> m_attachments;
    Sage::ScriptGameContext                  m_ctx;
    Sage::Camera2D                           m_camera;
    Sage::Level                              m_level;
    std::vector<Sage::Rect2D>                m_tileBoxes;
    nlohmann::json                           m_startScene;
    bool                                     m_hasLevel = false;

    float m_audioApplied[3] = { -1.0f, -1.0f, -1.0f };
    bool  m_audioForce = true;
    bool  m_paused = false;
    bool  m_stepRequested = false;

#ifdef SAGE_PLAYER_DEV
    std::unique_ptr<Sage::DevOverlay> m_dev;
#endif
};
