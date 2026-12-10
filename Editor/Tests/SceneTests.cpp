#include "Tests/TestFramework.h"

#include "Scene/ComponentState.h"
#include "Scene/ComponentSystems.h"
#include "Scene/Components2D.h"
#include "Scene/Reflection.h"
#include "Scene/Prefab.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "UI/EditorContext.h"

#include <cmath>
#include <functional>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace Sage;
using nlohmann::json;

namespace {

bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

// Parent at (1,2,3); child at local (1,0,0) rotated 90 degrees around Z; grandchild.
void BuildSampleScene(Scene& scene) {
    flecs::entity parent = scene.CreateEntity("Parent");
    flecs::entity child  = scene.CreateEntity("Child", parent);
    flecs::entity leaf   = scene.CreateEntity("Leaf", child);
    scene.CreateEntity("Other");

    parent.set<Transform>(Transform{ Vec3(1, 2, 3), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });
    child.set<Transform>(Transform{ Vec3(1, 0, 0), glm::angleAxis(glm::radians(90.0f), Vec3(0, 0, 1)), Vec3(2, 2, 2) });
    leaf.set<Transform>(Transform{ Vec3(0.5f, 0, 0), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });
    scene.UpdateTransforms();
}

} // namespace

TEST(Scene_HierarchyAndWorldTransforms) {
    Scene scene;
    BuildSampleScene(scene);

    flecs::entity child = scene.FindByName("Child");
    flecs::entity leaf  = scene.FindByName("Leaf");
    CHECK(child.id() != 0 && leaf.id() != 0);
    CHECK(scene.GetParent(leaf).id() == child.id());

    // child world position = parent (1,2,3) + local (1,0,0)
    const WorldTransform* cw = child.try_get<WorldTransform>();
    CHECK(cw && Near(cw->matrix[3][0], 2.0f) && Near(cw->matrix[3][1], 2.0f) && Near(cw->matrix[3][2], 3.0f));

    // leaf local (0.5,0,0) is rotated 90 degrees about Z and scaled x2 by the child: world = (2, 2+1, 3)
    const WorldTransform* lw = leaf.try_get<WorldTransform>();
    CHECK(lw && Near(lw->matrix[3][0], 2.0f) && Near(lw->matrix[3][1], 3.0f) && Near(lw->matrix[3][2], 3.0f));
}

TEST(Scene_GuidLookupAndDestroy) {
    Scene scene;
    BuildSampleScene(scene);
    CHECK(scene.EntityCount() == 4);

    flecs::entity parent = scene.FindByName("Parent");
    const Guid parentGuid = scene.GetGuid(parent);
    CHECK(scene.FindByGuid(parentGuid).id() == parent.id());
    CHECK(scene.Roots().size() == 2);

    flecs::entity leaf = scene.FindByName("Leaf");
    scene.DestroyEntity(parent);   // takes Child and Leaf with it
    CHECK(scene.EntityCount() == 1);
    CHECK(scene.FindByGuid(parentGuid).id() == 0);
    CHECK(!leaf.is_alive());

    scene.Clear();
    CHECK(scene.EntityCount() == 0);
}

TEST(Scene_RejectsHierarchyCycles) {
    Scene scene;
    flecs::entity a = scene.CreateEntity("A");
    flecs::entity b = scene.CreateEntity("B", a);
    CHECK(!scene.SetParent(a, b));   // would make A its own descendant
    CHECK(!scene.SetParent(a, a));
    CHECK(scene.SetParent(b, flecs::entity{}));   // back to root
    CHECK(scene.Roots().size() == 2);
}

TEST(Serializer_RoundTripIsExact) {
    Scene a;
    BuildSampleScene(a);
    const json first = SceneSerializer::ToJson(a);

    Scene b;
    std::string error;
    CHECK(SceneSerializer::FromJson(b, first, &error));
    CHECK(error.empty());
    CHECK(b.EntityCount() == 4);
    CHECK(SceneSerializer::ToJson(b) == first);   // identical GUIDs, names, parents, transforms

    flecs::entity leaf = b.FindByName("Leaf");
    CHECK(b.GetParent(leaf).id() == b.FindByName("Child").id());
    const WorldTransform* lw = leaf.try_get<WorldTransform>();   // transforms are recomputed on load
    CHECK(lw && Near(lw->matrix[3][1], 3.0f));
}

TEST(Serializer_FileSaveAndLoad) {
    namespace fs = std::filesystem;
    const fs::path path = fs::temp_directory_path() / ("sage_scene_" + Guid::Generate().ToString()) / "test.scene";

    Scene a;
    BuildSampleScene(a);
    std::string error;
    CHECK(SceneSerializer::Save(a, path, &error));
    CHECK(fs::exists(path));
    CHECK(!fs::exists(path.string() + ".tmp"));

    Scene b;
    CHECK(SceneSerializer::Load(b, path, &error));
    CHECK(SceneSerializer::ToJson(a) == SceneSerializer::ToJson(b));

    // saving twice produces byte-identical files (Git-friendly)
    const fs::path path2 = path.parent_path() / "again.scene";
    CHECK(SceneSerializer::Save(b, path2, &error));
    auto read = [](const fs::path& p) { std::ifstream f(p, std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {}); };
    CHECK(read(path) == read(path2));

    std::error_code ec;
    fs::remove_all(path.parent_path(), ec);
}

TEST(Serializer_RejectsBadFilesWithoutTouchingTheScene) {
    Scene scene;
    BuildSampleScene(scene);
    const json before = SceneSerializer::ToJson(scene);
    std::string error;

    json newer = before;
    newer["version"] = 999;
    CHECK(!SceneSerializer::FromJson(scene, newer, &error));
    CHECK(error.find("newer") != std::string::npos);

    json wrongFormat = before;
    wrongFormat["format"] = "something.else";
    CHECK(!SceneSerializer::FromJson(scene, wrongFormat));

    json duplicate = before;
    duplicate["entities"].push_back(duplicate["entities"][0]);
    CHECK(!SceneSerializer::FromJson(scene, duplicate, &error));

    json badGuid = before;
    badGuid["entities"][0]["guid"] = "zzz";
    CHECK(!SceneSerializer::FromJson(scene, badGuid));

    CHECK(SceneSerializer::ToJson(scene) == before);   // still intact after every failure
}

TEST(Serializer_ToleratesUnknownAndMissingData) {
    Scene source;
    BuildSampleScene(source);
    json doc = SceneSerializer::ToJson(source);

    doc["entities"][0]["components"]["FromTheFuture"] = { { "x", 1 } };       // unknown component
    doc["entities"][0]["components"]["Transform"]["newField"] = 5;            // unknown field
    doc["entities"][1]["components"]["Transform"].erase("scale");             // missing field -> default

    Scene loaded;
    CHECK(SceneSerializer::FromJson(loaded, doc));
    CHECK(loaded.EntityCount() == 4);
}

TEST(Serializer_MigratesOldVersions) {
    // Version 0 stored the position as "pos"; version 1 calls it "position".
    const Guid guid = Guid::Generate();
    const std::string text =
        R"({"format":"sage.scene","version":0,"entities":[{"guid":")" + guid.ToString() +
        R"(","components":{"Transform":{"pos":[1,2,3]}}}]})";

    FormatMigrator migrator;
    migrator.Register(0, [](json& doc) {
        for (json& entity : doc["entities"]) {
            json& t = entity["components"]["Transform"];
            t["position"] = t["pos"];
            t.erase("pos");
        }
    });

    Scene scene;
    std::string error;
    CHECK(SceneSerializer::FromJson(scene, json::parse(text), &error, &migrator));

    const Transform* t = scene.FindByGuid(guid).try_get<Transform>();
    CHECK(t && Near(t->position.x, 1.0f) && Near(t->position.y, 2.0f) && Near(t->position.z, 3.0f));

    // without the migration step the old file is rejected, not misread
    Scene other;
    CHECK(!SceneSerializer::FromJson(other, json::parse(text), &error));
}

TEST(Reflection_CustomComponent) {
    struct Health { float current = 100.0f; int armor = 3; bool alive = true; };
    ComponentRegistry::Get().Register<Health>("TestHealth", {
        SAGE_FIELD(Health, current), SAGE_FIELD(Health, armor), SAGE_FIELD(Health, alive),
    });

    Scene a;
    flecs::entity e = a.CreateEntity("Hero");
    e.set<Health>(Health{ 42.5f, 9, false });

    Scene b;
    CHECK(SceneSerializer::FromJson(b, SceneSerializer::ToJson(a)));
    const Health* h = b.FindByName("Hero").try_get<Health>();
    CHECK(h && Near(h->current, 42.5f) && h->armor == 9 && !h->alive);
}
TEST(ComponentToggle_SwitchAndKeepInSceneFile) {
    Scene a;
    flecs::entity e = a.CreateEntity("Hero");
    CHECK(ComponentToggle::IsEnabled(e, "Sprite"));            // on unless switched off
    ComponentToggle::SetEnabled(e, ComponentToggle::Sprite, false);
    ComponentToggle::SetEnabled(e, ComponentToggle::Script, false);
    CHECK(!ComponentToggle::IsEnabled(e, "Sprite"));
    CHECK(!ComponentToggle::IsEnabled(e, "Script"));
    CHECK(ComponentToggle::IsEnabled(e, "BoxCollider2D"));     // the others are untouched
    CHECK(ComponentToggle::IndexOf("Transform") < 0);          // cannot be switched off

    Scene b;
    CHECK(SceneSerializer::FromJson(b, SceneSerializer::ToJson(a)));   // survives Save / Play / Undo
    flecs::entity h = b.FindByName("Hero");
    CHECK(!ComponentToggle::IsEnabled(h, "Sprite"));
    CHECK(!ComponentToggle::IsEnabled(h, "Script"));

    ComponentToggle::SetEnabled(h, ComponentToggle::Sprite, true);
    CHECK(ComponentToggle::IsEnabled(h, "Sprite"));
}

TEST(ComponentToggle_InactiveObjectSwitchesOffItsChildren) {
    Scene a;
    flecs::entity parent = a.CreateEntity("Parent");
    flecs::entity child = a.CreateEntity("Child", parent);
    CHECK(ComponentToggle::IsObjectActive(child));
    ComponentToggle::SetEnabled(parent, ComponentToggle::Object, false);
    CHECK(!ComponentToggle::IsObjectActive(parent));
    CHECK(!ComponentToggle::IsObjectActive(child));                   // children follow the parent
    CHECK(!ComponentToggle::IsEnabled(child, "Sprite"));              // so nothing on them runs
    CHECK(ComponentToggle::IsSwitchedOn(child, ComponentToggle::Sprite));   // their own switches are untouched
    ComponentToggle::SetEnabled(parent, ComponentToggle::Object, true);
    CHECK(ComponentToggle::IsEnabled(child, "Sprite"));
}

TEST(ComponentSystems_ParseFrames) {
    CHECK(ComponentSystems::ParseFrames("0,1,2") == std::vector<int>({ 0, 1, 2 }));
    CHECK(ComponentSystems::ParseFrames("4-7") == std::vector<int>({ 4, 5, 6, 7 }));
    CHECK(ComponentSystems::ParseFrames("0, 2-4 ,1") == std::vector<int>({ 0, 2, 3, 4, 1 }));
    CHECK(ComponentSystems::ParseFrames("3-1") == std::vector<int>({ 3, 2, 1 }));   // counts backwards
    CHECK(ComponentSystems::ParseFrames("x,,").empty());
}

TEST(ComponentSystems_MoverFollowLifetimeAnimator) {
    Scene scene;
    ComponentSystems systems(scene);

    flecs::entity mover = scene.CreateEntity("Mover");
    mover.set<Mover>(Mover{ Vec2(2.0f, 0.0f), 90.0f });
    flecs::entity target = scene.CreateEntity("Target");
    target.set<Transform>(Transform{ Vec3(10, 5, 0), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });
    flecs::entity follower = scene.CreateEntity("Follower");
    follower.set<Follow>(Follow{ "Target", Vec2(1.0f, 0.0f), 0.0f });   // speed 0 = stick at once
    flecs::entity temp = scene.CreateEntity("Temp");
    temp.set<Lifetime>(Lifetime{ 0.5f });
    flecs::entity anim = scene.CreateEntity("Anim");
    anim.set<Sprite>(Sprite{});
    anim.set<SpriteAnimator>(SpriteAnimator{ "0,1", 2, 1, 2.0f, true, true, 0.0f });
    scene.UpdateTransforms();

    systems.Update(1.0f);
    CHECK(Near(mover.try_get<Transform>()->position.x, 2.0f));                       // 2 units per second
    CHECK(Near(glm::eulerAngles(mover.try_get<Transform>()->rotation).z, glm::radians(90.0f)));
    CHECK(Near(follower.try_get<Transform>()->position.x, 11.0f) && Near(follower.try_get<Transform>()->position.y, 5.0f));
    CHECK(!temp.is_alive());                                                         // the lifetime ran out
    CHECK(Near(anim.try_get<Sprite>()->uv.x, 0.0005f));                              // time 1.0 at 2 fps: index 2 wraps to frame 0, cell 0
    systems.Update(0.5f);
    CHECK(Near(anim.try_get<Sprite>()->uv.x, 0.5f + 0.0005f));                       // time 1.5: index 3 wraps to frame 1, cell 1 (second column)

    {   // named clips: "idle=0,1@2, run=2-3@4, jump=3@1!"
        SpriteAnimator a = *anim.try_get<SpriteAnimator>();
        a.clips = "idle=0,1@2, run=2-3@4, jump=3@1!";
        a.clip = "run"; a.columns = 4; a.rows = 1;
        anim.set<SpriteAnimator>(a);
        systems.Update(0.3f);                                                        // restarts at 0, 4 fps: index 1 -> cell 3
        CHECK(Near(anim.try_get<Sprite>()->uv.x, 0.75f + 0.0005f));
        a = *anim.try_get<SpriteAnimator>(); a.clip = "jump"; anim.set<SpriteAnimator>(a);
        systems.Update(5.0f);                                                        // plays once and stops on its last frame
        CHECK(!anim.try_get<SpriteAnimator>()->playing);
        std::string f; float fps = 0; bool loop = true;
        CHECK(ComponentSystems::FindClip("idle=0,2-3@2, run=4@8", "run", f, fps, loop) && f == "4" && Near(fps, 8.0f) && loop);
        CHECK(!ComponentSystems::FindClip("idle=0", "fly", f, fps, loop));
    }

    ComponentToggle::SetEnabled(mover, ComponentToggle::Mover, false);              // switched off: it stops
    const float x = mover.try_get<Transform>()->position.x;
    systems.Update(1.0f);
    CHECK(Near(mover.try_get<Transform>()->position.x, x));
}

TEST(Prefab_SaveInstantiateAndFind) {
    Scene scene;
    BuildSampleScene(scene);
    flecs::entity parent = scene.FindByName("Parent");
    CHECK(parent.id() != 0);
    const size_t before = scene.EntityCount();

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "sage_prefab_test";
    std::filesystem::remove_all(dir);
    CHECK(Prefab::Save(scene, parent, dir / "Sub" / "Tree.prefab"));
    CHECK(!Prefab::Find(dir, "Tree").empty());          // found without the folder
    CHECK(!Prefab::Find(dir, "Sub/Tree").empty());      // and with it
    CHECK(Prefab::Find(dir, "Nope").empty());

    flecs::entity copy = Prefab::InstantiateFile(scene, Prefab::Find(dir, "Tree"), flecs::entity{}, Vec2(10.0f, 20.0f));
    CHECK(copy.id() != 0);
    size_t subtree = 0;
    std::function<void(flecs::entity)> count = [&](flecs::entity e) { ++subtree; for (flecs::entity c : scene.Children(e)) count(c); };
    count(parent);
    CHECK(scene.EntityCount() == before + subtree);     // the whole subtree was copied
    CHECK(scene.GetGuid(copy) != scene.GetGuid(parent)); // with a new identity
    scene.UpdateTransforms();
    const Transform* t = copy.try_get<Transform>();
    CHECK(t && Near(t->position.x, 10.0f) && Near(t->position.y, 20.0f));
    CHECK(scene.Children(copy).size() == scene.Children(parent).size());

    CHECK(!Prefab::Instantiate(scene, nlohmann::json::object()).id());   // not a prefab
    std::filesystem::remove_all(dir);
}


TEST(Selection_MultiSelectAndGroupUndo) {
    Scene scene;
    Guid ids[3];
    for (int i = 0; i < 3; ++i) {
        flecs::entity e = scene.CreateEntity("E" + std::to_string(i));
        e.set<Transform>(Transform{ Vec3(float(i), 0, 0), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });
        ids[i] = scene.GetGuid(e);
    }
    CommandStack stack;
    EditorContext ctx;
    ctx.scene = &scene;
    ctx.commands = &stack;

    ctx.selected = ids[0];
    CHECK(ctx.Selection().size() == 1);
    ctx.ToggleSelect(ids[1]);
    ctx.ToggleSelect(ids[2]);
    CHECK(ctx.Selection().size() == 3 && ctx.selected == ids[2]);          // the last pick is the primary
    ctx.ToggleSelect(ids[2]);
    CHECK(ctx.Selection().size() == 2 && ctx.IsSelected(ids[0]) && !ctx.IsSelected(ids[2]) && ctx.selected == ids[1]);
    ctx.selected = ids[2];                                                  // a plain assignment makes it the only selection
    CHECK(ctx.Selection().size() == 1 && ctx.IsSelected(ids[2]));
    ctx.SetSelection({ ids[0], ids[1] });

    // Moving the group is one undo step.
    const ComponentInfo* info = ComponentRegistry::Get().Find("Transform");
    for (int step = 1; step <= 3; ++step) {
        std::vector<MultiSetComponentCommand::Item> items;
        for (const Guid& g : ctx.Selection()) {
            flecs::entity e = scene.FindByGuid(g);
            nlohmann::json before, after;
            info->toJson(e, before);
            after = before;
            after["position"][1] = float(step);
            items.push_back({ g, before, after });
        }
        ctx.SetComponentOnMany("Transform", std::move(items), "Move");
    }
    CHECK(Near(scene.FindByGuid(ids[0]).try_get<Transform>()->position.y, 3.0f));
    CHECK(Near(scene.FindByGuid(ids[1]).try_get<Transform>()->position.y, 3.0f));
    CHECK(Near(scene.FindByGuid(ids[2]).try_get<Transform>()->position.y, 0.0f));   // not selected, untouched
    stack.Undo();                                                           // all three frames merged into one step
    CHECK(Near(scene.FindByGuid(ids[0]).try_get<Transform>()->position.y, 0.0f));
    CHECK(Near(scene.FindByGuid(ids[1]).try_get<Transform>()->position.y, 0.0f));
    EndEditorGesture();
}
