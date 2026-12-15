#include <chrono>
#include <thread>
#include "Tests/TestFramework.h"

#include "Audio/AudioEngine.h"
#include "Scene/ComponentSystems.h"
#include "Scene/Components2D.h"
#include "Scene/Scene.h"
#include "UI/UiCanvasModel.h"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace Sage;
namespace ui = Sage::UiEdit;
using json = nlohmann::json;

namespace {

// A short 440 Hz tone, 16 bit mono.
std::filesystem::path WriteTestWav(const std::filesystem::path& dir, const char* name, float seconds) {
    std::filesystem::create_directories(dir);
    const uint32_t rate = 22050, samples = static_cast<uint32_t>(rate * seconds), dataBytes = samples * 2;
    std::vector<char> b;
    auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<char>((v >> (8 * i)) & 0xFF)); };
    auto put16 = [&](uint16_t v) { b.push_back(static_cast<char>(v & 0xFF)); b.push_back(static_cast<char>(v >> 8)); };
    auto tag = [&](const char* t) { b.insert(b.end(), t, t + 4); };
    tag("RIFF"); put32(36 + dataBytes); tag("WAVE"); tag("fmt "); put32(16); put16(1); put16(1); put32(rate); put32(rate * 2); put16(2); put16(16);
    tag("data"); put32(dataBytes);
    for (uint32_t i = 0; i < samples; ++i) put16(static_cast<uint16_t>(static_cast<int16_t>(8000.0 * std::sin(6.2831853 * 440.0 * i / rate))));
    const auto path = dir / name;
    std::ofstream(path, std::ios::binary).write(b.data(), static_cast<std::streamsize>(b.size()));
    return path;
}

ui::V2 FixedText(const std::string& s, float size) { return { static_cast<float>(s.size()) * size * 0.5f, size }; }

} // namespace

TEST(Audio_PlaysAndStopsVoices) {
    AudioEngine& audio = AudioEngine::Get();
    CHECK(audio.Init());   // works without a sound device too (the mixer is stepped by Update)
    const auto dir = std::filesystem::temp_directory_path() / "sage_audio_test";
    WriteTestWav(dir, "blip.wav", 0.5f);
    audio.SetAssetRoot(dir);
    audio.StopAll();
    audio.Update(0.0f);

    CHECK(audio.Play("does_not_exist", 1, 1, 0, false, AudioBus::Effects) == 0);   // unknown clip: no voice, no crash
    CHECK(std::abs(audio.ClipLength("blip") - 0.5f) < 0.05f);

    const uint32_t voice = audio.Play("blip", 0.5f, 1.0f, 0.0f, false, AudioBus::Effects);
    CHECK(voice != 0);
    float playing = 0.0f;
    CHECK(audio.VoiceOp(voice, VoiceOpKind::IsPlaying, 0, 0, &playing));
    CHECK(playing > 0.5f);
    CHECK(audio.ActiveVoices() >= 1);

    audio.VoiceOp(voice, VoiceOpKind::Stop, 0, 0, nullptr);
    audio.Update(0.016f);
    CHECK(!audio.VoiceOp(voice, VoiceOpKind::IsPlaying, 0, 0, &playing));   // the voice is gone

    audio.SetBusVolume(AudioBus::Music, 0.25f);
    CHECK(std::abs(audio.GetBusVolume(AudioBus::Music) - 0.25f) < 1e-4f);
    audio.SetBusVolume(AudioBus::Music, 1.0f);
    audio.StopAll();
    std::filesystem::remove_all(dir);
}

TEST(Audio_NonLoopingVoiceFinishes) {
    AudioEngine& audio = AudioEngine::Get();
    audio.Init();
    const auto dir = std::filesystem::temp_directory_path() / "sage_audio_test2";
    WriteTestWav(dir, "short.wav", 0.1f);
    audio.SetAssetRoot(dir);
    audio.StopAll();
    const uint32_t voice = audio.Play("short", 1.0f, 1.0f, 0.0f, false, AudioBus::Effects);
    CHECK(voice != 0);
    if (!audio.HasDevice()) {   // without a device, time only moves through Update
        for (int i = 0; i < 30; ++i) audio.Update(0.016f);
        float playing = 1.0f;
        CHECK(!audio.VoiceOp(voice, VoiceOpKind::IsPlaying, 0, 0, &playing) || playing < 0.5f);
    }
    audio.StopAll();
    std::filesystem::remove_all(dir);
}

TEST(Audio_FinishedVoicesAreNotRestartedByPauseAll) {
    // The editor calls PauseAll(false) every frame. A sound that has played to its end must be freed, not rewound.
    AudioEngine& audio = AudioEngine::Get();
    audio.Init();
    const auto dir = std::filesystem::temp_directory_path() / "sage_audio_test4";
    WriteTestWav(dir, "short.wav", 0.15f);
    audio.SetAssetRoot(dir);
    audio.StopAll();

    CHECK(audio.Play("short", 0.5f, 1.0f, 0.0f, false, AudioBus::Effects) != 0);
    for (int i = 0; i < 20; ++i) {
        audio.PauseAll(false);
        audio.Update(0.05f);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));   // a real device advances with the clock
    }
    CHECK(audio.ActiveVoices() == 0);

    // A real pause still holds a voice and lets it go on afterwards.
    const uint32_t v = audio.Play("short", 0.5f, 1.0f, 0.0f, true, AudioBus::Effects);
    audio.PauseAll(true);
    float playing = 1.0f;
    audio.VoiceOp(v, VoiceOpKind::IsPlaying, 0, 0, &playing);
    CHECK(playing < 0.5f);
    audio.PauseAll(false);
    audio.VoiceOp(v, VoiceOpKind::IsPlaying, 0, 0, &playing);
    CHECK(playing > 0.5f);

    audio.StopAll();
    std::filesystem::remove_all(dir);
}

TEST(AudioSource_StartsOnceAndStopsWithItsObject) {
    AudioEngine& audio = AudioEngine::Get();
    audio.Init();
    const auto dir = std::filesystem::temp_directory_path() / "sage_audio_test3";
    WriteTestWav(dir, "loop.wav", 0.5f);
    audio.SetAssetRoot(dir);
    audio.StopAll();

    Scene scene;
    ComponentSystems systems(scene);
    flecs::entity speaker = scene.CreateEntity("Speaker");
    AudioSource source;
    source.clip = "loop";
    source.loop = true;
    speaker.set<AudioSource>(source);

    systems.Update(0.016f);
    CHECK(audio.ActiveVoices() == 1);
    systems.Update(0.016f);
    CHECK(audio.ActiveVoices() == 1);   // not started again every frame

    scene.DestroyEntity(speaker);
    systems.Update(0.016f);
    audio.Update(0.016f);
    CHECK(audio.ActiveVoices() == 0);   // the sound went with the object

    audio.StopAll();
    std::filesystem::remove_all(dir);
}

TEST(UiEditor_PropertiesAreSavedOnlyWhenChanged) {
    json w = ui::NewWidget("Button");
    CHECK(w["props"]["Text"] == "Button");
    ui::SetProp(w, "Button", "Anchor", "Center");
    CHECK(w["props"]["Anchor"] == "Center");
    ui::SetProp(w, "Button", "Anchor", "TopLeft");   // back to the default: removed from the file
    CHECK(!w["props"].contains("Anchor"));
    // type defaults follow the widget constructors
    json view = ui::NewWidget("ScrollView");
    CHECK(ui::Vec(view, "ScrollView", "Size").x == 300.0f);
    CHECK(ui::Str(view, "ScrollView", "Layout") == "Vertical");
    json sep = ui::NewWidget("Separator");
    CHECK(ui::Str(sep, "Separator", "Anchor") == "Stretch");
}

TEST(UiEditor_AnchorsAndVerticalLayout) {
    json canvas = ui::NewCanvas("T");
    json panel = ui::NewWidget("Panel");
    panel["props"]["Anchor"] = "Center";
    panel["props"]["Layout"] = "Vertical";
    panel["props"]["Padding"] = 10;
    panel["props"]["Spacing"] = 4;
    panel["props"]["Size"] = json::array({ 200, 0 });
    for (int i = 0; i < 2; ++i) {
        json b = ui::NewWidget("Button");
        b["props"]["Size"] = json::array({ 100, 30 });
        panel["children"].push_back(b);
    }
    canvas["widgets"].push_back(panel);

    ui::Layouter layout(FixedText);
    std::vector<ui::Item> items;
    layout.Run(canvas, { 800, 600 }, items);
    CHECK(items.size() == 3);
    const ui::R p = items[0].bounds;
    CHECK(std::abs(p.w - 200.0f) < 1e-3f);
    CHECK(std::abs(p.h - (30 + 4 + 30 + 20)) < 1e-3f);              // two rows, a gap and the padding
    CHECK(std::abs(p.x - (800 - 200) * 0.5f) < 1e-3f);             // centered
    CHECK(std::abs(p.y - (600 - p.h) * 0.5f) < 1e-3f);
    CHECK(std::abs(items[1].bounds.y - (p.y + 10)) < 1e-3f);
    CHECK(std::abs(items[2].bounds.y - (p.y + 10 + 30 + 4)) < 1e-3f);
    CHECK(items[2].path == std::vector<int>({ 0, 1 }));
}

TEST(UiEditor_StretchAndHiddenWidgets) {
    json canvas = ui::NewCanvas("T");
    json backdrop = ui::NewWidget("Panel");
    backdrop["props"]["Anchor"] = "Stretch";
    backdrop["props"]["Offset"] = json::array({ 8, 8 });
    json hidden = ui::NewWidget("Label");
    hidden["props"]["Visible"] = false;
    canvas["widgets"].push_back(backdrop);
    canvas["widgets"].push_back(hidden);
    ui::Layouter layout(FixedText);
    std::vector<ui::Item> items;
    layout.Run(canvas, { 400, 300 }, items);
    CHECK(items.size() == 1);   // hidden widgets are not laid out
    CHECK(std::abs(items[0].bounds.w - 384.0f) < 1e-3f);
    CHECK(std::abs(items[0].bounds.h - 284.0f) < 1e-3f);
}

// ---- UI editor: resize handles, reparenting, filter, widget scripts ----

TEST(UiEditor_ResizeHandlesKeepTheOppositeEdgesPut) {
    for (const char* anchor : { "TopLeft", "Top", "TopRight", "Left", "Center", "Right", "BottomLeft", "Bottom", "BottomRight" }) {
        json canvas = ui::NewCanvas("T");
        json box = ui::NewWidget("Panel");
        box["props"]["Anchor"] = anchor;
        box["props"]["Offset"] = json::array({ 13, -7 });
        box["props"]["Size"] = json::array({ 120, 80 });
        canvas["widgets"].push_back(box);
        ui::Layouter layout(FixedText);
        std::vector<ui::Item> items;
        layout.Run(canvas, { 800, 600 }, items);
        const ui::R before = items[0].bounds;

        // drag the right and bottom edges out
        CHECK(ui::ResizeWidget(canvas["widgets"][0], "Panel", before, ui::HandleRight | ui::HandleBottom, { 30, 20 }));
        layout.Run(canvas, { 800, 600 }, items);
        ui::R after = items[0].bounds;
        CHECK(std::abs(after.x - before.x) < 1e-3f && std::abs(after.y - before.y) < 1e-3f);      // top-left stays
        CHECK(std::abs(after.w - 150.0f) < 1e-3f && std::abs(after.h - 100.0f) < 1e-3f);

        // drag the left and top edges in
        CHECK(ui::ResizeWidget(canvas["widgets"][0], "Panel", after, ui::HandleLeft | ui::HandleTop, { 10, 5 }));
        layout.Run(canvas, { 800, 600 }, items);
        const ui::R last = items[0].bounds;
        CHECK(std::abs(last.Right() - after.Right()) < 1e-3f && std::abs(last.Bottom() - after.Bottom()) < 1e-3f);   // bottom-right stays
        CHECK(std::abs(last.x - (after.x + 10)) < 1e-3f && std::abs(last.y - (after.y + 5)) < 1e-3f);
    }
}

TEST(UiEditor_ResizeSnapsAndNeverCollapses) {
    json canvas = ui::NewCanvas("T");
    json box = ui::NewWidget("Panel");
    box["props"]["Size"] = json::array({ 100, 100 });
    canvas["widgets"].push_back(box);
    ui::Layouter layout(FixedText);
    std::vector<ui::Item> items;
    layout.Run(canvas, { 800, 600 }, items);
    CHECK(ui::ResizeWidget(canvas["widgets"][0], "Panel", items[0].bounds, ui::HandleRight, { 13, 0 }, 8.0f));
    layout.Run(canvas, { 800, 600 }, items);
    CHECK(std::abs(items[0].bounds.Right() - 112.0f) < 1e-3f);                                   // 113 snapped to the 8 grid
    CHECK(ui::ResizeWidget(canvas["widgets"][0], "Panel", items[0].bounds, ui::HandleRight, { -500, 0 }));
    layout.Run(canvas, { 800, 600 }, items);
    CHECK(items[0].bounds.w >= 4.0f);
    json stretched = ui::NewWidget("Panel");
    stretched["props"]["Anchor"] = "Stretch";
    CHECK(!ui::ResizeWidget(stretched, "Panel", { 0, 0, 10, 10 }, ui::HandleRight, { 5, 0 }));
}

TEST(UiEditor_ReparentWidgets) {
    json canvas = ui::NewCanvas("T");
    for (const char* n : { "a", "b", "c" }) { json w = ui::NewWidget("Panel"); w["props"]["Name"] = n; canvas["widgets"].push_back(w); }
    json kid = ui::NewWidget("Button"); kid["props"]["Name"] = "kid";
    canvas["widgets"][2]["children"].push_back(kid);
    // a (index 0) into c (index 2): c shifts to index 1
    const std::vector<int> now = ui::ReparentWidget(canvas, { 0 }, { 2 });
    CHECK(now == std::vector<int>({ 1, 1 }));
    CHECK(canvas["widgets"].size() == 2);
    CHECK(canvas["widgets"][1]["children"].size() == 2 && canvas["widgets"][1]["children"][1]["props"]["Name"] == "a");
    // not into itself or its own child
    CHECK(ui::ReparentWidget(canvas, { 1 }, { 1 }).empty());
    CHECK(ui::ReparentWidget(canvas, { 1 }, { 1, 0 }).empty());
    // a child out to the canvas
    const std::vector<int> out = ui::ReparentWidget(canvas, { 1, 0 }, {});
    CHECK(out == std::vector<int>({ 2 }) && canvas["widgets"][2]["props"]["Name"] == "kid");
}

TEST(UiEditor_HierarchySearchAndScripts) {
    json panel = ui::NewWidget("Panel");
    json button = ui::NewWidget("Button"); button["props"]["Name"] = "PlayButton";
    panel["children"].push_back(button);
    CHECK(ui::WidgetMatches(panel, ""));
    CHECK(ui::WidgetMatches(panel, "play"));          // a child's name matches its parent too, so the path stays visible
    CHECK(ui::WidgetMatches(button, "BUTTON"));
    CHECK(!ui::WidgetMatches(button, "slider"));
    const std::string src = "using System;\npublic class Foo : UiScript { }\nclass Bar:UiScript{}\nclass Baz : Widget {}\nclass NotUiScriptX : UiScriptHelper {}\n// subclass Qux : UiScript\n";
    const std::vector<std::string> found = ui::FindUiScripts(src);
    CHECK(found.size() == 2 && found[0] == "Foo" && found[1] == "Bar");
    const std::string made = ui::NewUiScriptSource("Menu_Play");
    CHECK(ui::FindUiScripts(made) == std::vector<std::string>({ "Menu_Play" }));
    json w = ui::NewWidget("Button");
    CHECK(ui::Str(w, "Button", "Script").empty());
    ui::SetProp(w, "Button", "Script", "Menu_Play");
    CHECK(ui::Str(w, "Button", "Script") == "Menu_Play");
}
