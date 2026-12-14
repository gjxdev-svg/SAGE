#include "Core/BasePath.h"
#include "Scene/Reflection.h"
#include <cstring>
#include "Scene/ComponentState.h"
#include "Scripting/ScriptEngine.h"
#include "Scene/Prefab.h"

#include "Audio/AudioEngine.h"
#include "Core/Log.h"
#include "Game/PlaceholderArt.h"
#include "Input/ControlsFile.h"
#include "InputManager.h"
#include "Physics2D/Physics2D.h"
#include "Profiler.h"
#include "Scripting/DotnetHost.h"   // finds the .NET runtime that ships with the engine (<exe>/dotnet)

#include <set>
#include <nethost.h>
#include <coreclr_delegates.h>
#include <hostfxr.h>

#include <algorithm>
#include <cmath>

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#undef DrawText   // windows.h renames DrawText to DrawTextW/A, which would break Renderer2D::DrawText
#define HOST_STR(s) L##s
static void* LoadLib(const char_t* p) { return reinterpret_cast<void*>(::LoadLibraryW(p)); }
static void* Symbol(void* lib, const char* n) { return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(lib), n)); }
#else
#include <dlfcn.h>
#define HOST_STR(s) s
static void* LoadLib(const char_t* p) { return ::dlopen(p, RTLD_LAZY | RTLD_LOCAL); }
static void* Symbol(void* lib, const char* n) { return ::dlsym(lib, n); }
#endif

namespace Sage {

    namespace fs = std::filesystem;

    // ----------------------------------------------------------------------------
    //  The two tables shared with C#. Keep the order identical to Scripts/SageScriptCore/Native.cs.
    // ----------------------------------------------------------------------------
    struct ScriptEngine::NativeApi {
        void     (*Log)(int level, const char* message);
        int      (*IsAlive)(uint64_t entity);
        uint64_t(*FindEntityByName)(const char* name);
        void     (*DestroyEntity)(uint64_t entity);
        int      (*GetPosition)(uint64_t entity, float* xyz);
        int      (*SetPosition)(uint64_t entity, float x, float y, float z);
        int      (*GetRotationZ)(uint64_t entity, float* radians);
        int      (*SetRotationZ)(uint64_t entity, float radians);
        uint32_t(*FindAction)(const char* name);
        float    (*GetActionValue)(uint32_t action);
        int      (*IsActionDown)(uint32_t action);
        int      (*IsActionPressed)(uint32_t action);
        int      (*GetVelocity)(uint64_t entity, float* xy);
        int      (*SetVelocity)(uint64_t entity, float x, float y);
        int      (*IsGrounded)(uint64_t entity);
        // ---- 2D game API ----
        uint64_t(*CreateSprite)(const char* name, float x, float y, float w, float h, int cell, int layer);
        int      (*SetSpriteSize)(uint64_t entity, float w, float h);
        int      (*SetSpriteFlipX)(uint64_t entity, int flip);
        int      (*AddRigidBody)(uint64_t entity, int type, float gravityScale, int fixedRotation, float damping);
        int      (*AddBoxCollider)(uint64_t entity, float sx, float sy, float ox, float oy, float density, float friction, float restitution);
        int      (*Teleport)(uint64_t entity, float x, float y);
        int      (*GetContacts)(uint64_t* pairs, int maxPairs);
        int      (*GetBodyCount)();
        int      (*GetLevelSpawnCount)();
        int      (*GetLevelSpawn)(int index, int* symbol, float* xy);
        void     (*GetLevelSize)(float* wh);
        void     (*SetCameraOrthoHeight)(float height);
        void     (*GetCameraHalfExtents)(float* xy);
        void     (*GetCameraPosition)(float* xy);
        void     (*CameraFollow)(float x, float y, float dt, float speed, int snap);
        void     (*GetScreen)(float* whd);
        void     (*DrawString)(const char* text, float x, float y, float size, float r, float g, float b, float a, int layer);
        void     (*MeasureText)(const char* text, float size, float* xy);
        void     (*SetStats)(int coins, int total, int deaths, float time);
        int      (*ConsumeCrateRain)();
        void     (*RequestRestart)();
        void     (*ToggleDebugDraw)();
        // ---- added with the flat script API ----
        int      (*IsActionReleased)(uint32_t action);
        int      (*GetKeyState)(const char* key, int state);
        int      (*GetMouseState)(int button, int state);
        void     (*Rumble)(int pad, float low, float high, int milliseconds);
        int      (*SetSpriteColor)(uint64_t entity, float r, float g, float b, float a);
        int      (*SetSpriteLayer)(uint64_t entity, int layer);
        void     (*SetGravity)(float x, float y);
        int      (*HasName)(uint64_t entity, const char* name);
        int      (*AddScript)(uint64_t entity, const char* className);
        void     (*ResetControls)();
        void     (*ClearControl)(const char* control);
        int      (*BindInput)(const char* control, int type, const char* input);
        // ---- added with the Console job ----
        void     (*LogAt)(int level, const char* category, const char* message, const char* file, int line);
        // ---- added with component on / off ----
        int      (*IsComponentEnabled)(uint64_t entity, int component);              // 1 on, 0 off, -1 no such object / component
        int      (*SetComponentEnabled)(uint64_t entity, int component, int enabled); // 1 done, -1 no such object / component
        // ---- added with the gameplay components ----
        int      (*SetComponentJson)(uint64_t entity, const char* component, const char* json);   // adds the component if missing, then sets the fields in json; 1 done, <= 0 failed
        int      (*RemoveComponent)(uint64_t entity, const char* component);                      // 1 removed, 0 it was not there, <0 failed
        // ---- added with data assets ----
        int      (*GetAssetRoot)(char* buffer, int capacity);                                    // the project's Assets folder (UTF-8): its length, or -1
        // ---- scripting API additions ----
        void     (*SetTimeScale)(float scale);
        float    (*GetTimeScale)();
        int      (*ApplyForce)(uint64_t entity, float x, float y, int impulse);                 // 1 done, 0 no body
        int      (*GetAngularVelocity)(uint64_t entity, float* radiansPerSecond);
        int      (*SetAngularVelocity)(uint64_t entity, float radiansPerSecond);
        int      (*GetMass)(uint64_t entity, float* mass);
        int      (*Raycast)(float ox, float oy, float dx, float dy, float maxDistance, uint64_t ignore, float* out5, uint64_t* entity);   // 1 hit: out5 = x, y, normal x, normal y, fraction
        int      (*OverlapCircle)(float x, float y, float radius, uint64_t* ids, int max);      // count; an id of 0 is level geometry
        int      (*OverlapBox)(float x, float y, float width, float height, float angle, uint64_t* ids, int max);
        int      (*FindAllByName)(const char* name, uint64_t* ids, int max);                    // count
        uint64_t (*CloneEntity)(uint64_t entity, float x, float y, int moveTo);                 // the copy's id, or 0
        int      (*GetPhysicsEvents)(int kind, uint64_t* pairs, int maxPairs);                  // 0 collision exit, 1 trigger enter, 2 trigger exit: count of pairs (a, b)
        uint64_t (*InstantiatePrefab)(const char* name, float x, float y, int moveTo);   // a copy of Assets/**/name.prefab: its id, or 0
        // ---- added with audio and UI ----
        uint32_t (*PlaySound)(const char* clip, float volume, float pitch, float pan, int loop, int bus);   // a voice id, 0 = not played
        int      (*VoiceOp)(uint32_t voice, int op, float a, float b, float* out);               // 1 done, 0 the voice is gone
        void     (*SetBusVolume)(int bus, float volume);
        float    (*GetBusVolume)(int bus);
        void     (*SetListener)(float x, float y);
        float    (*ClipLength)(const char* clip);
        void     (*StopAllSounds)();
        void     (*GetMouse)(float* out4);                                                       // x, y, wheel, inside (1 or 0)
        int      (*GetTypedText)(char* buffer, int capacity);                                    // UTF-8 typed this frame: its length
        void     (*DrawBox)(float x, float y, float w, float h, float r, float g, float b, float a, int layer);   // x, y = bottom-left
        int      (*DrawPicture)(const char* name, int cell, float x, float y, float w, float h,
                                float r, float g, float b, float a, int layer, int flipX);       // 1 drawn, 0 texture not found
    };

    struct ScriptEngine::ManagedApi {
        int  (*LoadGameAssembly)(const char* pathUtf8);
        void (*UnloadGameAssembly)();
        int  (*CreateScript)(uint64_t entity, const char* className, const char* fieldsJson);
        void (*DestroyScript)(uint64_t entity);
        void (*Update)(float dt);
        void (*FixedUpdate)(float dt);
        void (*Render)();
        int  (*DescribeScript)(const char* className, char* buffer, int capacity);
        int  (*ListDataTypes)(char* buffer, int capacity);
        void (*EndPlay)();
    };

    // ----------------------------------------------------------------------------
    //  Native functions exposed to C#. They all validate the entity: scripts hold ids that can die.
    // ----------------------------------------------------------------------------
    namespace {

        struct Bindings {
            Scene* scene = nullptr;
            InputManager* input = nullptr;
            Physics2D* physics = nullptr;
            ScriptGameContext* game = nullptr;
            std::string assetRoot;   // UTF-8
        } g;

        flecs::entity Find(uint64_t id) {
            if (!g.scene || id == 0) return flecs::entity{};
            flecs::entity e(g.scene->World().c_ptr(), id);
            return e.is_alive() ? e : flecs::entity{};
        }

        void BLog(int level, const char* msg) {
            if (level >= 2)      SAGE_LOG_ERROR("[script] %s", msg);
            else if (level == 1) SAGE_LOG_WARN("[script] %s", msg);
            else                 SAGE_LOG_INFO("[script] %s", msg);
        }

        // Like BLog, but the script says which Console source it belongs to (category, may be empty) and which line of
        // which file wrote it (file may be empty). The Console makes the row clickable when there is a file.
        void BLogAt(int level, const char* category, const char* msg, const char* file, int line) {
            LogEntry entry;
            entry.level = level >= 2 ? LogLevel::Error : level == 1 ? LogLevel::Warn : LogLevel::Info;
            entry.source = (category && *category) ? category : "script";
            entry.text = msg ? msg : "";
            if (file && *file) { entry.file = file; entry.line = line > 0 ? line : 0; }
            Log::WriteEntry(std::move(entry));
        }

        int      BIsAlive(uint64_t id) { return Find(id).id() != 0; }
        uint64_t BFindByName(const char* name) { return g.scene ? g.scene->FindByName(name).id() : 0; }
        void     BDestroy(uint64_t id) { flecs::entity e = Find(id); if (e.id()) g.scene->DestroyEntity(e); }

        int BGetPosition(uint64_t id, float* out) {
            flecs::entity e = Find(id);
            const Transform* t = e.id() ? e.try_get<Transform>() : nullptr;
            if (!t) return 0;
            out[0] = t->position.x; out[1] = t->position.y; out[2] = t->position.z;
            return 1;
        }

        int BSetPosition(uint64_t id, float x, float y, float z) {
            flecs::entity e = Find(id);
            const Transform* t = e.id() ? e.try_get<Transform>() : nullptr;
            if (!t) return 0;
            Transform next = *t;
            next.position = Vec3(x, y, z);
            e.set<Transform>(next);
            return 1;
        }

        int BGetRotationZ(uint64_t id, float* out) {
            flecs::entity e = Find(id);
            const Transform* t = e.id() ? e.try_get<Transform>() : nullptr;
            if (!t) return 0;
            const Quat& q = t->rotation;
            *out = std::atan2(2.0f * (q.w * q.z + q.x * q.y), 1.0f - 2.0f * (q.y * q.y + q.z * q.z));
            return 1;
        }

        int BSetRotationZ(uint64_t id, float radians) {
            flecs::entity e = Find(id);
            const Transform* t = e.id() ? e.try_get<Transform>() : nullptr;
            if (!t) return 0;
            Transform next = *t;
            next.rotation = glm::angleAxis(radians, Vec3(0.0f, 0.0f, 1.0f));
            e.set<Transform>(next);
            return 1;
        }

        uint32_t BFindAction(const char* name) { return g.input ? g.input->FindAction(name) : InputManager::kInvalidAction; }
        float    BActionValue(uint32_t a) { return g.input ? g.input->GetActionValue(a) : 0.0f; }
        int      BActionDown(uint32_t a) { return g.input && g.input->IsActionDown(a); }
        int      BActionPressed(uint32_t a) { return g.input && g.input->IsActionPressed(a); }

        int BGetVelocity(uint64_t id, float* out) {
            flecs::entity e = Find(id);
            if (!g.physics || !e.id() || !g.physics->HasBody(e)) return 0;
            const Vec2 v = g.physics->GetVelocity(e);
            out[0] = v.x; out[1] = v.y;
            return 1;
        }

        int BSetVelocity(uint64_t id, float x, float y) {
            flecs::entity e = Find(id);
            if (!g.physics || !e.id() || !g.physics->HasBody(e)) return 0;
            g.physics->SetVelocity(e, Vec2(x, y));
            return 1;
        }

        int BIsGrounded(uint64_t id) {
            flecs::entity e = Find(id);
            return g.physics && e.id() && g.physics->IsGrounded(e);
        }

        // ---- entities --------------------------------------------------------------------------------------------------
        uint64_t BCreateSprite(const char* name, float x, float y, float w, float h, int cell, int layer) {
            if (!g.scene || !g.game) return 0;
            flecs::entity e = g.scene->CreateEntity(name);
            e.set<Transform>(Transform{ Vec3(x, y, 0.0f), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });
            e.set<Sprite>(Sprite{ g.game->atlas, Vec2(w, h), PlaceholderArt::CellUV(cell), Vec4(1, 1, 1, 1), layer, false });
            return e.id();
        }

        int BSetSpriteSize(uint64_t id, float w, float h) {
            flecs::entity e = Find(id);
            const Sprite* s = e.id() ? e.try_get<Sprite>() : nullptr;
            if (!s) return 0;
            Sprite next = *s;
            next.size = Vec2(w, h);
            e.set<Sprite>(next);
            return 1;
        }

        int BSetSpriteFlipX(uint64_t id, int flip) {
            flecs::entity e = Find(id);
            const Sprite* s = e.id() ? e.try_get<Sprite>() : nullptr;
            if (!s) return 0;
            Sprite next = *s;
            next.flipX = flip != 0;
            e.set<Sprite>(next);
            return 1;
        }

        int BAddRigidBody(uint64_t id, int type, float gravityScale, int fixedRotation, float damping) {
            flecs::entity e = Find(id);
            if (!e.id()) return 0;
            e.set<RigidBody2D>(RigidBody2D{ static_cast<decltype(RigidBody2D::type)>(type), gravityScale, fixedRotation != 0, damping });
            return 1;
        }

        int BAddBoxCollider(uint64_t id, float sx, float sy, float ox, float oy, float density, float friction, float restitution) {
            flecs::entity e = Find(id);
            if (!e.id()) return 0;
            e.set<BoxCollider2D>(BoxCollider2D{ Vec2(sx, sy), Vec2(ox, oy), density, friction, restitution });
            return 1;
        }

        int BTeleport(uint64_t id, float x, float y) {
            flecs::entity e = Find(id);
            if (!g.physics || !e.id()) return 0;
            if (!g.physics->HasBody(e)) {
                // No body right now (the object is switched off, or the body is not created yet): move the transform, so the body
                // appears at the new spot when it is created instead of at the old one.
                const Transform* current = e.try_get<Transform>();
                if (!current) return 0;
                Transform next = *current;
                next.position.x = x;
                next.position.y = y;
                e.set<Transform>(next);
                return 1;
            }
            g.physics->Teleport(e, Vec2(x, y));
            return 1;
        }

        int BGetContacts(uint64_t* pairs, int maxPairs) {
            if (!g.physics || !pairs) return 0;
            int n = 0;
            for (const ContactEvent2D& c : g.physics->ContactEvents()) {
                if (n >= maxPairs) break;
                pairs[2 * n] = c.a.id();
                pairs[2 * n + 1] = c.b.id();
                ++n;
            }
            return n;
        }

        int BGetPhysicsEvents(int kind, uint64_t* pairs, int maxPairs) {
            if (!g.physics || !pairs) return 0;
            const std::vector<ContactEvent2D>& list = kind == 0 ? g.physics->ContactEndEvents()
                                                    : kind == 1 ? g.physics->TriggerBeginEvents()
                                                                : g.physics->TriggerEndEvents();
            int n = 0;
            for (const ContactEvent2D& c : list) {
                if (n >= maxPairs) break;
                pairs[2 * n] = c.a.id();
                pairs[2 * n + 1] = c.b.id();
                ++n;
            }
            return n;
        }

        int BGetBodyCount() { return g.physics ? static_cast<int>(g.physics->BodyCount()) : 0; }

        // ---- more input / sprites / physics ----------------------------------------------------------------------------
        int BActionReleased(uint32_t a) { return g.input && g.input->IsActionReleased(a); }

        // state: 0 held, 1 pressed this frame, 2 released this frame
        int BKeyState(const char* name, int state) {
            const SDL_Scancode key = SDL_GetScancodeFromName(name);
            if (key == SDL_SCANCODE_UNKNOWN) return -1;
            if (!g.input) return 0;
            if (state == 1) return g.input->IsKeyPressed(key);
            if (state == 2) return g.input->IsKeyReleased(key);
            return g.input->IsKeyDown(key);
        }

        int BMouseState(int button, int state) {
            if (!g.input) return 0;
            if (state == 1) return g.input->IsMousePressed(button);
            if (state == 2) return g.input->IsMouseReleased(button);
            return g.input->IsMouseDown(button);
        }

        void BRumble(int pad, float low, float high, int ms) {
            if (g.input && ms > 0) g.input->RumbleGamepad(pad, low, high, static_cast<uint32_t>(ms));
        }

        int BSetSpriteColor(uint64_t id, float r, float gr, float b, float a) {
            flecs::entity e = Find(id);
            const Sprite* s = e.id() ? e.try_get<Sprite>() : nullptr;
            if (!s) return 0;
            Sprite next = *s;
            next.color = Vec4(r, gr, b, a);
            e.set<Sprite>(next);
            return 1;
        }

        int BSetSpriteLayer(uint64_t id, int layer) {
            flecs::entity e = Find(id);
            const Sprite* s = e.id() ? e.try_get<Sprite>() : nullptr;
            if (!s) return 0;
            Sprite next = *s;
            next.layer = layer;
            e.set<Sprite>(next);
            return 1;
        }

        // component: ComponentToggle::Id (0 Sprite, 1 RigidBody2D, 2 BoxCollider2D, 3 Script).
        int BIsComponentEnabled(uint64_t id, int component) {
            flecs::entity e = Find(id);
            if (!e.id() || component < 0 || component >= ComponentToggle::Count) return -1;
            return ComponentToggle::IsEnabled(e, component) ? 1 : 0;
        }

        int BSetComponentEnabled(uint64_t id, int component, int enabled) {
            flecs::entity e = Find(id);
            if (!e.id() || component < 0 || component >= ComponentToggle::Count) return -1;
            ComponentToggle::SetEnabled(e, component, enabled != 0);
            return 1;
        }

        // Components that scripts may not change through the generic calls: they have their own API (or must not change).
        bool ProtectedComponent(const std::string& name) {
            return name == "Name" || name == "ComponentState" || name == "Script" || name == "Transform" || name == "Identity";
        }

        // The generic way a script sets a component: {"fps":12,"loop":true}. Fields not in the json keep their value.
        int BSetComponentJson(uint64_t id, const char* component, const char* json) {
            flecs::entity e = Find(id);
            if (!e.id() || !component || !json) return -1;
            const std::string name = component;
            if (ProtectedComponent(name)) return -2;
            const ComponentInfo* info = ComponentRegistry::Get().Find(name);
            if (!info) return -3;
            const nlohmann::json parsed = nlohmann::json::parse(json, nullptr, false);
            if (parsed.is_discarded() || !parsed.is_object()) return -4;
            info->fromJson(e, parsed);
            return 1;
        }

        int BRemoveComponent(uint64_t id, const char* component) {
            flecs::entity e = Find(id);
            if (!e.id() || !component) return -1;
            const std::string name = component;
            if (ProtectedComponent(name)) return -2;
            const ComponentInfo* info = ComponentRegistry::Get().Find(name);
            if (!info) return -3;
            if (!info->has(e)) return 0;
            info->remove(e);
            return 1;
        }

        int BGetAssetRoot(char* buffer, int capacity) {
            const int n = static_cast<int>(g.assetRoot.size());
            if (!buffer || n + 1 > capacity) return -1;
            std::memcpy(buffer, g.assetRoot.c_str(), static_cast<size_t>(n) + 1);
            return n;
        }

        void BSetGravity(float x, float y) { if (g.physics) g.physics->SetGravity(Vec2(x, y)); }

        int BHasName(uint64_t id, const char* name) {
            flecs::entity e = Find(id);
            const Name* n = e.id() ? e.try_get<Name>() : nullptr;
            return n && n->value == name;
        }

        // The new script is picked up by the next Sync().
        int BAddScript(uint64_t id, const char* className) {
            flecs::entity e = Find(id);
            if (!e.id()) return 0;
            e.set<Script>(Script{ className });
            return 1;
        }

        // ---- Scripting API: time scale, forces, queries, clone ----------------------------------------------------------
        float g_timeScale = 1.0f;

        void  BSetTimeScale(float scale) { g_timeScale = std::isfinite(scale) ? std::clamp(scale, 0.0f, 100.0f) : 1.0f; }
        float BGetTimeScale() { return g_timeScale; }

        int BApplyForce(uint64_t id, float x, float y, int impulse) {
            flecs::entity e = Find(id);
            return (g.physics && e.id() && g.physics->ApplyForce(e, Vec2(x, y), impulse != 0)) ? 1 : 0;
        }

        int BGetAngularVelocity(uint64_t id, float* out) {
            flecs::entity e = Find(id);
            return (g.physics && e.id() && out && g.physics->GetAngularVelocity(e, *out)) ? 1 : 0;
        }

        int BSetAngularVelocity(uint64_t id, float radiansPerSecond) {
            flecs::entity e = Find(id);
            return (g.physics && e.id() && g.physics->SetAngularVelocity(e, radiansPerSecond)) ? 1 : 0;
        }

        int BGetMass(uint64_t id, float* out) {
            flecs::entity e = Find(id);
            return (g.physics && e.id() && out && g.physics->GetMass(e, *out)) ? 1 : 0;
        }

        int BRaycast(float ox, float oy, float dx, float dy, float maxDistance, uint64_t ignore, float* out5, uint64_t* entity) {
            if (!g.physics || !out5 || !entity) return 0;
            const Physics2D::RayHit hit = g.physics->RayCast(Vec2(ox, oy), Vec2(dx, dy), maxDistance, Find(ignore));
            if (!hit.hit) return 0;
            out5[0] = hit.point.x; out5[1] = hit.point.y; out5[2] = hit.normal.x; out5[3] = hit.normal.y; out5[4] = hit.fraction;
            *entity = hit.entity.id();
            return 1;
        }

        int CopyIds(const std::vector<flecs::entity>& found, uint64_t* ids, int max) {
            const int n = std::min(static_cast<int>(found.size()), std::max(max, 0));
            for (int i = 0; i < n; ++i) ids[i] = found[static_cast<size_t>(i)].id();
            return n;
        }

        int BOverlapCircle(float x, float y, float radius, uint64_t* ids, int max) {
            if (!g.physics || !ids) return 0;
            std::vector<flecs::entity> found;
            g.physics->OverlapCircle(Vec2(x, y), radius, found);
            return CopyIds(found, ids, max);
        }

        int BOverlapBox(float x, float y, float w, float h, float angle, uint64_t* ids, int max) {
            if (!g.physics || !ids) return 0;
            std::vector<flecs::entity> found;
            g.physics->OverlapBox(Vec2(x, y), Vec2(w, h), angle, found);
            return CopyIds(found, ids, max);
        }

        int BFindAllByName(const char* name, uint64_t* ids, int max) {
            if (!g.scene || !name || !ids || max <= 0) return 0;
            int n = 0;
            g.scene->World().each([&](flecs::entity e, const Name& nm) {
                if (n < max && nm.value == name && e.has<Identity>()) ids[n++] = e.id();
            });
            return n;
        }

        // Copies an object with all its components and children. A copied Script starts on the next frame.
        flecs::entity CloneRec(flecs::entity src, flecs::entity parent, int depth) {
            if (depth > 32) return flecs::entity{};
            const Name* n = src.try_get<Name>();
            flecs::entity dst = g.scene->CreateEntity(n ? n->value : std::string{}, parent);
            for (const ComponentInfo& info : ComponentRegistry::Get().All()) {
                if (info.name == "Identity" || info.name == "Name" || info.name == "WorldTransform") continue;
                if (!info.has(src)) continue;
                nlohmann::json j;
                if (info.toJson(src, j)) info.fromJson(dst, j);
            }
            for (flecs::entity child : g.scene->Children(src)) CloneRec(child, dst, depth + 1);
            return dst;
        }

        uint64_t BInstantiatePrefab(const char* name, float x, float y, int moveTo) {
            if (!g.scene || !name) return 0;
            const std::filesystem::path file = Prefab::Find(g.assetRoot, name);
            if (file.empty()) return 0;
            std::optional<Vec2> at;
            if (moveTo) at = Vec2(x, y);
            return Prefab::InstantiateFile(*g.scene, file, flecs::entity{}, at).id();
        }

        uint64_t BCloneEntity(uint64_t id, float x, float y, int moveTo) {
            flecs::entity src = Find(id);
            if (!src.id()) return 0;
            const flecs::entity parent = src.parent();
            flecs::entity dst = CloneRec(src, parent.id() ? parent : flecs::entity{}, 0);
            if (!dst.id()) return 0;
            if (moveTo) {
                if (const Transform* t = dst.try_get<Transform>()) {
                    Transform next = *t;
                    next.position = Vec3(x, y, t->position.z);
                    dst.set<Transform>(next);
                }
            }
            return dst.id();
        }

        // ---- controls --------------------------------------------------------------------------------------------------
        // Actions bound by scripts, so a hot reload can drop old keys without touching actions the engine bound itself.
        std::set<InputManager::ActionId> g_scriptControls;

        void BClearControl(const char* control) {
            if (!g.input) return;
            Controls::Clear(*g.input, control);
            g_scriptControls.insert(g.input->FindAction(control));
        }

        void BResetControls() {
            if (g.input)
                for (InputManager::ActionId id : g_scriptControls) g.input->ClearBindings(id);
            g_scriptControls.clear();
        }

        int BBindInput(const char* control, int type, const char* input) {
            if (!g.input) return 0;
            std::vector<InputManager::ActionId> bound;
            const bool ok = Controls::Bind(*g.input, control, static_cast<Controls::ActionType>(type), input, &bound);
            g_scriptControls.insert(bound.begin(), bound.end());
            return ok ? 1 : 0;
        }

        // ---- level -----------------------------------------------------------------------------------------------------
        int BLevelSpawnCount() {
            return (g.game && g.game->level) ? static_cast<int>(g.game->level->spawns.size()) : 0;
        }

        int BLevelSpawn(int index, int* symbol, float* xy) {
            if (!g.game || !g.game->level) return 0;
            Level& level = *g.game->level;
            if (index < 0 || index >= static_cast<int>(level.spawns.size())) return 0;
            const LevelSpawn& s = level.spawns[static_cast<size_t>(index)];
            const Vec2 p = level.tilemap.TileCenter(s.column, s.row, 1.0f);
            *symbol = static_cast<int>(s.symbol);
            xy[0] = p.x; xy[1] = p.y;
            return 1;
        }

        void BLevelSize(float* wh) {
            wh[0] = wh[1] = 0.0f;
            if (!g.game || !g.game->level) return;
            wh[0] = static_cast<float>(g.game->level->tilemap.width);
            wh[1] = static_cast<float>(g.game->level->tilemap.height);
        }

        // ---- camera ----------------------------------------------------------------------------------------------------
        void BSetCameraOrthoHeight(float h) { if (g.game && g.game->camera) g.game->camera->orthoHeight = h; }

        void BCameraHalfExtents(float* xy) {
            xy[0] = xy[1] = 0.0f;
            if (!g.game || !g.game->camera) return;
            const float aspect = g.game->screenWidth / std::max(1.0f, g.game->screenHeight);
            const Vec2 half = g.game->camera->HalfExtents(aspect);
            xy[0] = half.x; xy[1] = half.y;
        }

        void BCameraPosition(float* xy) {
            xy[0] = xy[1] = 0.0f;
            if (!g.game || !g.game->camera) return;
            xy[0] = g.game->camera->position.x; xy[1] = g.game->camera->position.y;
        }

        void BCameraFollow(float x, float y, float dt, float speed, int snap) {
            if (!g.game || !g.game->camera) return;
            if (snap) g.game->camera->position = Vec2(x, y);
            else      g.game->camera->FollowSmooth(Vec2(x, y), dt, speed);
        }

        // ---- screen / text / stats -------------------------------------------------------------------------------------
        void BGetScreen(float* whd) {
            whd[0] = whd[1] = 0.0f; whd[2] = 1.0f;
            if (!g.game) return;
            whd[0] = g.game->screenWidth; whd[1] = g.game->screenHeight; whd[2] = g.game->pixelDensity;
        }

        void BDrawString(const char* text, float x, float y, float size, float r, float gr, float b, float a, int layer) {
            if (!g.game || !g.game->rendering || !g.game->renderer || !g.game->font) return;
            g.game->renderer->DrawText(*g.game->font, text, Vec2(x, y), size, Vec4(r, gr, b, a), layer);
        }

        void BMeasureText(const char* text, float size, float* xy) {
            xy[0] = xy[1] = 0.0f;
            if (!g.game || !g.game->font) return;
            const Vec2 s = g.game->font->Measure(text, size);
            xy[0] = s.x; xy[1] = s.y;
        }

        void BSetStats(int coins, int total, int deaths, float time) {
            if (!g.game) return;
            g.game->coins = coins; g.game->coinsTotal = total; g.game->deaths = deaths; g.game->time = time;
        }

        int BConsumeCrateRain() {
            if (!g.game || !g.game->crateRainRequested) return 0;
            g.game->crateRainRequested = false;
            return 1;
        }

        // ---- audio ------------------------------------------------------------------------------------------------------
        uint32_t BPlaySound(const char* clip, float volume, float pitch, float pan, int loop, int bus) {
            return AudioEngine::Get().Play(clip ? clip : "", volume, pitch, pan, loop != 0, static_cast<AudioBus>(std::clamp(bus, 1, 2)));
        }
        int BVoiceOp(uint32_t voice, int op, float a, float b, float* out) {
            return AudioEngine::Get().VoiceOp(voice, static_cast<VoiceOpKind>(op), a, b, out) ? 1 : 0;
        }
        void  BSetBusVolume(int bus, float volume) { AudioEngine::Get().SetBusVolume(static_cast<AudioBus>(std::clamp(bus, 0, 2)), volume); }
        float BGetBusVolume(int bus) { return AudioEngine::Get().GetBusVolume(static_cast<AudioBus>(std::clamp(bus, 0, 2))); }
        void  BSetListener(float x, float y) { AudioEngine::Get().SetListener(x, y); }
        float BClipLength(const char* clip) { return AudioEngine::Get().ClipLength(clip ? clip : ""); }
        void  BStopAllSounds() { AudioEngine::Get().StopAll(); }

        // ---- mouse, typing and flat drawing for the UI ------------------------------------------------------------------
        void BGetMouse(float* out4) {
            out4[0] = out4[1] = out4[2] = out4[3] = 0.0f;
            if (!g.game) return;
            out4[0] = g.game->mouseX; out4[1] = g.game->mouseY; out4[2] = g.game->mouseWheel; out4[3] = g.game->mouseInside ? 1.0f : 0.0f;
        }
        int BGetTypedText(char* buffer, int capacity) {
            if (!g.game || !buffer || capacity < 1) return 0;
            g.game->textWanted = true;   // only asked for while a text field is focused
            const std::string& t = g.game->typedText;
            const int n = std::min(static_cast<int>(t.size()), capacity - 1);
            std::memcpy(buffer, t.data(), static_cast<size_t>(n));
            buffer[n] = 0;
            return n;
        }
        void BDrawBox(float x, float y, float w, float h, float r, float gr, float b, float a, int layer) {
            if (!g.game || !g.game->rendering || !g.game->renderer || a <= 0.0f || w <= 0.0f || h <= 0.0f) return;
            g.game->renderer->DrawQuad(Vec2(x + w * 0.5f, y + h * 0.5f), Vec2(w, h), 0.0f, Vec4(r, gr, b, a), layer);
        }
        int BDrawPicture(const char* name, int cell, float x, float y, float w, float h, float r, float gr, float b, float a, int layer, int flipX) {
            if (!g.game || !g.game->rendering || !g.game->renderer || !g.game->findTexture) return 0;
            TextureAsset* texture = g.game->findTexture(name ? name : "");
            if (!texture) return 0;
            const Vec4 uv = (name && name[0]) ? Vec4(0, 0, 1, 1) : PlaceholderArt::CellUV(cell);
            g.game->renderer->DrawSprite(texture, Vec2(x + w * 0.5f, y + h * 0.5f), Vec2(w, h), 0.0f, uv, Vec4(r, gr, b, a), layer, flipX != 0);
            return 1;
        }

        void BRequestRestart() { if (g.game) g.game->restartRequested = true; }
        void BToggleDebugDraw() { if (g.game) g.game->debugDraw = !g.game->debugDraw; }

        std::string Utf8(const fs::path& p) {
            const auto u = p.u8string();
            return std::string(u.begin(), u.end());
        }

        // The compiled scripts live in <exeDir>/Scripts (SageScripts builds them there). Prefer that folder over the absolute
        // build-time path baked in by CMake, so a copied or packaged build finds its own scripts. Falls back to the configured path.
        fs::path BesideExe(const fs::path& configured) {
            if (const char* base = Sage::BasePath()) {
                std::error_code ec;
                const fs::path dir = fs::path(base) / "Scripts";
                if (fs::is_directory(dir, ec)) return dir / configured.filename();
            }
            return configured;
        }

    } // namespace

    // ----------------------------------------------------------------------------
    ScriptEngine::ScriptEngine(Scene& scene, InputManager& input)
        : m_scene(scene), m_input(input), m_query(scene.World().query<const Script>()) {
    }

    ScriptEngine::~ScriptEngine() {
        if (m_ready) m_managed->UnloadGameAssembly();   // runs End() on every script
        g = Bindings{};
        delete m_native;
        delete m_managed;
    }

    void ScriptEngine::SetPhysics(Physics2D* physics) { g.physics = physics; }
    void ScriptEngine::SetGameContext(ScriptGameContext* context) { g.game = context; }
    void ScriptEngine::SetAssetRoot(const std::filesystem::path& root) { g.assetRoot = Utf8(root); }

    std::string ScriptEngine::ListDataTypes() {
        if (!m_ready || !m_managed->ListDataTypes) return "[]";
        std::vector<char> buffer(32768);
        const int n = m_managed->ListDataTypes(buffer.data(), static_cast<int>(buffer.size()));
        return n >= 0 ? std::string(buffer.data(), static_cast<size_t>(n)) : std::string("[]");
    }
    void ScriptEngine::SetReloadHandler(std::function<void()> fn) { m_onReload = std::move(fn); }

    bool ScriptEngine::Start(const ScriptEngineConfig& cfg) {
        SAGE_ZONE();
        m_cfg = cfg;
        g.scene = &m_scene;
        g.input = &m_input;

        // 0. Where are the compiled scripts? <exeDir>/Scripts when it exists, else the configured (build-time) folder.
        m_cfg.runtimeConfig = BesideExe(m_cfg.runtimeConfig);
        m_cfg.coreAssembly = BesideExe(m_cfg.coreAssembly);
        // gameAssembly stays where the project put it (<project>/Library/Scripts), it is not part of the engine folder.

        // 1. Find and load hostfxr from the .NET runtime that ships with the engine (<exeDir>/dotnet).
        //    The machine's own .NET install is never used, so players do not have to install anything.
        fs::path hostfxrPath;
        if (!Dotnet::GetHostfxrPath(hostfxrPath)) {
            SAGE_LOG_ERROR("Scripting: the bundled .NET runtime was not found next to the executable");
            return false;
        }
        SAGE_LOG_INFO("Scripting: using bundled .NET host %s", Utf8(hostfxrPath).c_str());

        void* lib = LoadLib(hostfxrPath.c_str());
        auto init = reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(lib ? Symbol(lib, "hostfxr_initialize_for_runtime_config") : nullptr);
        auto getDel = reinterpret_cast<hostfxr_get_runtime_delegate_fn>(lib ? Symbol(lib, "hostfxr_get_runtime_delegate") : nullptr);
        auto close = reinterpret_cast<hostfxr_close_fn>(lib ? Symbol(lib, "hostfxr_close") : nullptr);
        if (!init || !getDel || !close) { SAGE_LOG_ERROR("Scripting: cannot load hostfxr"); return false; }

        // 2. Start the runtime from SageScriptCore.runtimeconfig.json.
        //    hostfxr works out the .NET root from its own location (dotnet/host/fxr/<version>/), so the framework
        //    Microsoft.NETCore.App resolves to the bundled dotnet/shared folder.
        hostfxr_handle ctx = nullptr;
        int rc = init(m_cfg.runtimeConfig.c_str(), nullptr, &ctx);
        if (rc < 0 || !ctx) {
            SAGE_LOG_ERROR("Scripting: runtime init failed (0x%x) for %s", static_cast<unsigned>(rc), Utf8(m_cfg.runtimeConfig).c_str());
            if (ctx) close(ctx);
            return false;
        }
        load_assembly_and_get_function_pointer_fn load = nullptr;
        rc = getDel(ctx, hdt_load_assembly_and_get_function_pointer, reinterpret_cast<void**>(&load));
        close(ctx);
        if (rc != 0 || !load) { SAGE_LOG_ERROR("Scripting: cannot get the assembly loader (0x%x)", static_cast<unsigned>(rc)); return false; }

        // 3. Bootstrap.Initialize(native table, managed table)
        using InitFn = void (CORECLR_DELEGATE_CALLTYPE*)(NativeApi*, ManagedApi*, int);
        InitFn initialize = nullptr;
        rc = load(m_cfg.coreAssembly.c_str(), HOST_STR("Sage.Interop.Bootstrap, SageScriptCore"), HOST_STR("Initialize"),
            UNMANAGEDCALLERSONLY_METHOD, nullptr, reinterpret_cast<void**>(&initialize));
        if (rc != 0 || !initialize) {
            SAGE_LOG_ERROR("Scripting: cannot find Bootstrap.Initialize in %s (0x%x)", Utf8(m_cfg.coreAssembly).c_str(), static_cast<unsigned>(rc));
            return false;
        }

        m_native = new NativeApi{
            BLog, BIsAlive, BFindByName, BDestroy, BGetPosition, BSetPosition, BGetRotationZ, BSetRotationZ,
            BFindAction, BActionValue, BActionDown, BActionPressed, BGetVelocity, BSetVelocity, BIsGrounded,
            BCreateSprite, BSetSpriteSize, BSetSpriteFlipX, BAddRigidBody, BAddBoxCollider, BTeleport,
            BGetContacts, BGetBodyCount, BLevelSpawnCount, BLevelSpawn, BLevelSize,
            BSetCameraOrthoHeight, BCameraHalfExtents, BCameraPosition, BCameraFollow,
            BGetScreen, BDrawString, BMeasureText, BSetStats, BConsumeCrateRain, BRequestRestart, BToggleDebugDraw,
            BActionReleased, BKeyState, BMouseState, BRumble, BSetSpriteColor, BSetSpriteLayer, BSetGravity,
            BHasName, BAddScript, BResetControls, BClearControl, BBindInput,
            BLogAt, BIsComponentEnabled, BSetComponentEnabled, BSetComponentJson, BRemoveComponent,
            BGetAssetRoot,
            BSetTimeScale, BGetTimeScale, BApplyForce, BGetAngularVelocity, BSetAngularVelocity, BGetMass,
            BRaycast, BOverlapCircle, BOverlapBox, BFindAllByName, BCloneEntity, BGetPhysicsEvents, BInstantiatePrefab,
            BPlaySound, BVoiceOp, BSetBusVolume, BGetBusVolume, BSetListener, BClipLength, BStopAllSounds,
            BGetMouse, BGetTypedText, BDrawBox, BDrawPicture };
        m_managed = new ManagedApi{};
        initialize(m_native, m_managed, static_cast<int>(sizeof(NativeApi)));
        if (!m_managed->LoadGameAssembly) { SAGE_LOG_ERROR("Scripting: managed side did not initialize"); return false; }

        m_ready = true;
        if (!LoadGameAssembly()) SAGE_LOG_WARN("Scripting: game assembly not loaded yet; will retry when %s appears", Utf8(m_cfg.gameAssembly).c_str());
        SAGE_LOG_INFO("Scripting: .NET runtime started");
        return true;
    }

    bool ScriptEngine::LoadGameAssembly() {
        std::error_code ec;
        m_loadedWrite = fs::last_write_time(m_cfg.gameAssembly, ec);
        if (ec) return false;
        return m_managed->LoadGameAssembly(Utf8(m_cfg.gameAssembly).c_str()) != 0;
    }

    void ScriptEngine::Reload() {
        if (!m_ready) return;
        SAGE_ZONE();
        m_managed->UnloadGameAssembly();
        m_described.clear();
        m_started.clear();   // every Script component is recreated by the next Sync()
        if (m_onReload) m_onReload();   // the game resets its world so the new scripts do not spawn everything twice
        if (LoadGameAssembly()) SAGE_LOG_INFO("Scripting: reloaded");
    }

    std::string ScriptEngine::DescribeScript(const std::string& className) {
        if (!m_ready || !m_managed->DescribeScript || className.empty()) return {};
        if (const auto it = m_described.find(className); it != m_described.end()) return it->second;
        std::vector<char> buffer(32768);
        const int n = m_managed->DescribeScript(className.c_str(), buffer.data(), static_cast<int>(buffer.size()));
        std::string json = n >= 0 ? std::string(buffer.data(), static_cast<size_t>(n)) : std::string();
        if (n >= 0) m_described[className] = json;   // a class that is not loaded yet is asked again next time
        return json;
    }

    void ScriptEngine::ReloadIfChanged() {
        if (!m_ready) return;
        std::error_code ec;
        const auto t = fs::last_write_time(m_cfg.gameAssembly, ec);
        if (ec || t == m_loadedWrite) return;
        m_pending = false;
        Reload();
    }

    void ScriptEngine::PollReload(float dt) {
        m_pollTimer += dt;
        if (m_pollTimer < 0.5f) return;
        m_pollTimer = 0.0f;

        std::error_code ec;
        const auto t = fs::last_write_time(m_cfg.gameAssembly, ec);
        if (ec || t == m_loadedWrite) { m_pending = false; return; }
        if (m_pending && t == m_pendingWrite) { m_pending = false; Reload(); }   // stable for two polls: the build finished
        else { m_pending = true; m_pendingWrite = t; }
    }

    // Make the managed instances match the entities that currently have a Script component.
    void ScriptEngine::Sync() {
        std::unordered_map<uint64_t, std::string> now;
        std::unordered_map<uint64_t, std::string> fieldsOf;
        m_query.each([&](flecs::entity e, const Script& s) {
            if (s.className.empty()) return;
            now.emplace(e.id(), s.className);
            fieldsOf.emplace(e.id(), s.fields);
            });

        for (auto it = m_started.begin(); it != m_started.end();) {
            const auto found = now.find(it->first);
            if (found == now.end() || found->second != it->second) {   // destroyed, component removed, or class changed
                m_managed->DestroyScript(it->first);
                it = m_started.erase(it);
            }
            else {
                ++it;
            }
        }
        for (const auto& [id, name] : now) {
            if (m_started.count(id)) continue;
            m_started.emplace(id, name);                  // recorded even if creation fails, so errors are not repeated every frame
            m_managed->CreateScript(id, name.c_str(), fieldsOf[id].c_str());
        }
    }

    float ScriptEngine::TimeScale() { return BGetTimeScale(); }
    void  ScriptEngine::ResetTimeScale() { BSetTimeScale(1.0f); }

    void ScriptEngine::EndPlay() {
        if (m_ready && m_managed && m_managed->EndPlay) m_managed->EndPlay();
    }

    void ScriptEngine::Update(float dt) {
        if (!m_ready) return;
        SAGE_ZONE_N("Scripts update");
        PollReload(dt);
        Sync();
        m_managed->Update(dt);
    }

    void ScriptEngine::FixedUpdate(float dt) {
        if (!m_ready) return;
        SAGE_ZONE_N("Scripts fixed update");
        m_managed->FixedUpdate(dt);
    }

    void ScriptEngine::Render() {
        if (!m_ready || !m_managed->Render || !g.game) return;
        SAGE_ZONE_N("Scripts render");
        g.game->rendering = true;
        m_managed->Render();
        g.game->rendering = false;
    }

} // namespace Sage