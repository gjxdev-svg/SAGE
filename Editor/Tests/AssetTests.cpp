#include "Tests/TestFramework.h"

#include "Assets/AssetManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>

using namespace Sage;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path = fs::temp_directory_path() / ("sage_assets_" + Guid::Generate().ToString());
    TempDir() { fs::create_directories(path); }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

void WriteFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}

// Make sure a rewrite is seen as a change even on file systems with coarse timestamps.
void BumpTime(const fs::path& p) {
    fs::last_write_time(p, fs::file_time_type::clock::now() + std::chrono::seconds(10));
}

} // namespace

TEST(Assets_MetaFilesAndStableGuids) {
    TempDir dir;
    WriteFile(dir.path / "a.txt", "one");
    WriteFile(dir.path / "sub" / "b.txt", "two");

    AssetManager first(dir.path);
    first.Poll();
    CHECK(first.AssetCount() == 2);
    CHECK(fs::exists(dir.path / "a.txt.meta"));
    CHECK(fs::exists(dir.path / "sub" / "b.txt.meta"));

    const Guid a = first.GetGuid("a.txt");
    const Guid b = first.GetGuid("sub/b.txt");
    CHECK(a.IsValid() && b.IsValid() && a != b);
    CHECK(first.GetPath(a) == fs::path("a.txt"));

    // a new manager (new run of the editor) sees the same GUIDs
    AssetManager second(dir.path);
    second.Poll();
    CHECK(second.GetGuid("a.txt") == a);
    CHECK(second.GetGuid("sub/b.txt") == b);
}

TEST(Assets_MovingWithMetaKeepsGuid) {
    TempDir dir;
    WriteFile(dir.path / "old.txt", "data");

    AssetManager am(dir.path);
    std::vector<AssetEvent> events;
    am.AddListener([&](const AssetEvent& e) { events.push_back(e); });
    am.Poll();
    const Guid guid = am.GetGuid("old.txt");

    fs::create_directories(dir.path / "moved");
    fs::rename(dir.path / "old.txt", dir.path / "moved" / "new.txt");
    fs::rename(dir.path / "old.txt.meta", dir.path / "moved" / "new.txt.meta");

    events.clear();
    am.Poll();
    CHECK(am.GetGuid("moved/new.txt") == guid);
    CHECK(am.AssetCount() == 1);
    bool moved = false;
    for (const AssetEvent& e : events) moved |= (e.type == AssetEventType::Moved && e.guid == guid);
    CHECK(moved);
}

TEST(Assets_DuplicateGuidFromCopyGetsNewGuid) {
    TempDir dir;
    WriteFile(dir.path / "a.txt", "x");

    AssetManager am(dir.path);
    am.Poll();
    const Guid original = am.GetGuid("a.txt");

    fs::copy_file(dir.path / "a.txt", dir.path / "copy.txt");
    fs::copy_file(dir.path / "a.txt.meta", dir.path / "copy.txt.meta");   // copied together with its meta
    am.Poll();

    CHECK(am.AssetCount() == 2);
    CHECK(am.GetGuid("a.txt") == original);          // the original keeps its identity
    CHECK(am.GetGuid("copy.txt").IsValid());
    CHECK(am.GetGuid("copy.txt") != original);
}

TEST(Assets_LoadAndHotReloadInPlace) {
    TempDir dir;
    WriteFile(dir.path / "note.txt", "first");

    AssetManager am(dir.path);
    am.RegisterLoader<TextAsset>(".txt");
    std::vector<AssetEvent> events;
    am.AddListener([&](const AssetEvent& e) { events.push_back(e); });
    am.Poll();
    CHECK(events.size() == 1 && events[0].type == AssetEventType::Added);

    const Guid guid = am.GetGuid("note.txt");
    auto text = am.Load<TextAsset>(guid);
    CHECK(text && text->text == "first");
    CHECK(am.Load<TextAsset>(guid) == text);   // cached: same object
    CHECK(text->GetVersion() == 0);

    WriteFile(dir.path / "note.txt", "second version");
    BumpTime(dir.path / "note.txt");

    events.clear();
    am.Poll();
    CHECK(events.empty());                      // first sighting: wait until the file is stable
    CHECK(text->text == "first");

    am.Poll();
    CHECK(events.size() == 1 && events[0].type == AssetEventType::Changed);
    CHECK(text->text == "second version");      // same object, new data
    CHECK(text->GetVersion() == 1);

    events.clear();
    am.Poll();
    CHECK(events.empty());                      // no further events while nothing changes
}

TEST(Assets_RemovedFilesAreReported) {
    TempDir dir;
    WriteFile(dir.path / "gone.txt", "bye");

    AssetManager am(dir.path);
    std::vector<AssetEvent> events;
    am.AddListener([&](const AssetEvent& e) { events.push_back(e); });
    am.Poll();

    fs::remove(dir.path / "gone.txt");
    events.clear();
    am.Poll();
    CHECK(events.size() == 1 && events[0].type == AssetEventType::Removed);
    CHECK(am.AssetCount() == 0);
}

TEST(Assets_HiddenFilesAndMetaAreNotAssets) {
    TempDir dir;
    WriteFile(dir.path / ".hidden.txt", "x");
    WriteFile(dir.path / "visible.txt", "y");

    AssetManager am(dir.path);
    am.Poll();
    CHECK(am.AssetCount() == 1);
    CHECK(!fs::exists(dir.path / ".hidden.txt.meta"));
}