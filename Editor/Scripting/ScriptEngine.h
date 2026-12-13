#pragma once

#include "Scene/ScriptComponent.h"
#include "Renderer2D/Font.h"
#include "Renderer2D/Renderer2D.h"
#include "Scene/Camera2D.h"
#include "Scene/Components2D.h"
#include "Scene/Scene.h"
#include "Scene/Tilemap.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>

class InputManager;

namespace Sage {

    class Physics2D;

    struct ScriptEngineConfig {
        std::filesystem::path runtimeConfig;   // SageScriptCore.runtimeconfig.json
        std::filesystem::path coreAssembly;    // SageScriptCore.dll
        std::filesystem::path gameAssembly;    // GameScripts.dll (watched for hot reload)
    };

    // ============================================================================
    //  Shared state between the game layer (C++) and the game scripts (C#).
    //  The game layer owns it and fills the first block; scripts write the second block through native calls.
    // ============================================================================
    struct ScriptGameContext {
        // ---- set by the game layer ----
        Camera2D* camera = nullptr;
        Level* level = nullptr;
        Renderer2D* renderer = nullptr;
        Font* font = nullptr;
        Guid        atlas{};                 // texture used by CreateSprite
        float       screenWidth = 0.0f;
        float       screenHeight = 0.0f;
        float       pixelDensity = 1.0f;
        // Mouse in game-screen pixels, (0, 0) at the bottom-left like DrawText; set every frame by the game layer.
        float       mouseX = 0.0f, mouseY = 0.0f, mouseWheel = 0.0f;
        bool        mouseInside = false;          // the pointer is over the game screen
        std::string typedText;                    // UTF-8 characters typed this frame
        bool        textWanted = false;           // set by the scripts while a text field has focus; the host turns OS text input on only then
        std::function<TextureAsset*(const std::string&)> findTexture;   // asset path -> texture; "" = the sprite atlas
        bool        rendering = false;    // true only while ScriptEngine::Render runs (DrawText is valid then)

        // ---- written by scripts, read by the game layer ----
        int   coins = 0, coinsTotal = 0, deaths = 0;
        float time = 0.0f;
        bool  debugDraw = false;
        bool  restartRequested = false;
        bool  crateRainRequested = false;    // also set by the ImGui button, consumed by the script
    };

    // ============================================================================
    //  ScriptEngine: hosts .NET, mirrors entities that have a Script component into managed
    //  Script instances, forwards Update / FixedUpdate / Render, reloads the game DLL when it changes.
    //  Main thread only. Destroy it BEFORE the Scene it was created with.
    // ============================================================================
    class ScriptEngine {
    public:
        ScriptEngine(Scene& scene, InputManager& input);
        ~ScriptEngine();

        ScriptEngine(const ScriptEngine&) = delete;
        ScriptEngine& operator=(const ScriptEngine&) = delete;

        bool Start(const ScriptEngineConfig& config);
        bool IsReady() const { return m_ready; }

        void SetPhysics(Physics2D* physics);              // the game may recreate it (level reload)
        void SetGameContext(ScriptGameContext* context);  // camera / level / text / stats shared with scripts
        void SetReloadHandler(std::function<void()> fn);  // called after the game DLL was unloaded, before it is loaded again

        void Update(float dt);                 // frame update: hot reload check, start/stop scripts, Update
        void FixedUpdate(float dt);
        void EndPlay();                        // the run is over: in-game UI and sounds are dropped
        void Render();                         // Draw() of every script; call between Renderer2D Begin/End
        void Reload();                         // unload + load the game assembly, scripts restart
        // The script class's editable fields as JSON [{"name","type","value"}], or "" if the class is not loaded.
        std::string DescribeScript(const std::string& className);   // also works for data asset classes
        std::string ListDataTypes();                                  // JSON array of the data asset class names
        void SetAssetRoot(const std::filesystem::path& root);        // the project's Assets folder (Assets.Load reads from it)
        void ReloadIfChanged();                // reload now if the game DLL was rebuilt (call before starting to play)
        static float TimeScale();              // Clock.Scale from scripts (1 = normal, 0 = paused): the game layer scales physics and systems with it
        static void  ResetTimeScale();         // back to 1; call when play stops

    private:
        struct NativeApi;
        struct ManagedApi;

        void Sync();
        void PollReload(float dt);
        bool LoadGameAssembly();

        Scene& m_scene;
        InputManager& m_input;
        flecs::query<const Script> m_query;
        ScriptEngineConfig m_cfg;

        NativeApi* m_native = nullptr;
        ManagedApi* m_managed = nullptr;
        bool        m_ready = false;

        std::function<void()> m_onReload;

        std::unordered_map<std::string, std::string> m_described;   // class name -> fields JSON, cleared on reload
        std::unordered_map<uint64_t, std::string> m_started;   // entity id -> class name
        std::filesystem::file_time_type m_loadedWrite{}, m_pendingWrite{};
        bool  m_pending = false;
        float m_pollTimer = 0.0f;
    };

} // namespace Sage