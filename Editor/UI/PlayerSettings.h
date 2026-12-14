#pragma once

// Player settings: how a project's game runs and is presented. They belong to the project and are saved in
// project.sage under "player". Missing keys fall back to the defaults below, so older projects keep working.

#include <algorithm>
#include <string>
#include <type_traits>

#include <nlohmann/json.hpp>

namespace Sage {

struct PlayerSettings {
    // General
    std::string companyName;
    std::string productName;          // empty: the project name
    std::string version = "0.1.0";
    std::string description;
    std::string bundleId;             // empty: derived from company and product
    std::string iconPath;             // game icon (PNG, square), relative to the project folder; empty: icon.png there, else the SAGE icon

    // Startup
    bool  showSplash = true;          // the engine splash before the game starts
    float splashSeconds = 2.5f;       // total time, including the fades
    bool  splashShowIcon = true;      // an icon beside the text
    std::string splashIconPath;       // the splash's own icon (PNG, square), relative to the project folder; empty: the game icon above
    std::string splashTitle;          // big line; empty: the product name
    std::string splashSubtitle = "Made with the SAGE engine";   // small line; empty: none
    int   titleFormat = 1;            // window title: 0 the product name, 1 "Name | SAGE | Platform | API", 2 "Name | SAGE | Platform - API"

    // Window (used by the game window; the editor keeps its own)
    int   windowMode = 0;             // 0 windowed, 1 borderless fullscreen, 2 fullscreen
    int   width = 1280;
    int   height = 720;
    bool  resizable = true;
    bool  startMaximized = false;
    bool  alwaysOnTop = false;
    bool  runInBackground = true;
    bool  showCursor = true;
    bool  confineCursor = false;

    // Graphics
    bool  vsync = false;
    int   targetFPS = 0;              // 0 = as fast as the machine allows
    int   idleFPS = 0;                // editor only: frame rate while the window is not in use, 0 = off
    float background[3] = { 0.18f, 0.36f, 0.62f };   // what the Game view clears to
    int   textureFilter = 0;          // 0 point (crisp pixels), 1 linear (smooth)
    float renderScale = 1.0f;
    int   msaa = 0;                   // 0, 2, 4 or 8 samples
    bool  showStatsInGame = false;

    // Physics
    float gravityY = -25.0f;
    int   fixedHz = 60;
    int   subSteps = 4;
    bool  allowSleeping = true;
    float maxFrameTime = 0.25f;       // longest frame the fixed step catches up on, in seconds

    // Audio
    float masterVolume = 1.0f;
    float musicVolume = 1.0f;
    float effectsVolume = 1.0f;
    bool  muteInBackground = true;

    // Scripting
    bool  autoRebuild = true;
    bool  pauseOnScriptError = false;
    bool  warnOnMissingScript = true;

    // Editor
    bool  tintOnPlay = true;
    bool  autoSave = true;
    int   autoSaveSeconds = 2;
    bool  saveOnPlay = true;

    nlohmann::json ToJson() const {
        using nlohmann::json;
        json j = json::object();
        j["companyName"] = companyName; j["productName"] = productName; j["version"] = version;
        j["description"] = description; j["bundleId"] = bundleId; j["iconPath"] = iconPath;
        j["showSplash"] = showSplash; j["splashSeconds"] = splashSeconds; j["titleFormat"] = titleFormat;
        j["splashShowIcon"] = splashShowIcon; j["splashIconPath"] = splashIconPath; j["splashTitle"] = splashTitle; j["splashSubtitle"] = splashSubtitle;
        j["windowMode"] = windowMode; j["width"] = width; j["height"] = height; j["resizable"] = resizable;
        j["startMaximized"] = startMaximized; j["alwaysOnTop"] = alwaysOnTop; j["runInBackground"] = runInBackground;
        j["showCursor"] = showCursor; j["confineCursor"] = confineCursor;
        j["vsync"] = vsync; j["targetFPS"] = targetFPS; j["idleFPS"] = idleFPS;
        j["background"] = json::array({ background[0], background[1], background[2] });
        j["textureFilter"] = textureFilter; j["renderScale"] = renderScale; j["msaa"] = msaa; j["showStatsInGame"] = showStatsInGame;
        j["gravityY"] = gravityY; j["fixedHz"] = fixedHz; j["subSteps"] = subSteps; j["allowSleeping"] = allowSleeping;
        j["maxFrameTime"] = maxFrameTime;
        j["masterVolume"] = masterVolume; j["musicVolume"] = musicVolume; j["effectsVolume"] = effectsVolume;
        j["muteInBackground"] = muteInBackground;
        j["autoRebuild"] = autoRebuild; j["pauseOnScriptError"] = pauseOnScriptError; j["warnOnMissingScript"] = warnOnMissingScript;
        j["tintOnPlay"] = tintOnPlay; j["autoSave"] = autoSave; j["autoSaveSeconds"] = autoSaveSeconds;
        j["saveOnPlay"] = saveOnPlay;
        return j;
    }

    static PlayerSettings FromJson(const nlohmann::json& j) {
        PlayerSettings s;
        if (!j.is_object()) return s;
        auto str = [&](const char* k, std::string& v) { if (j.contains(k) && j[k].is_string()) v = j[k].get<std::string>(); };
        auto num = [&](const char* k, auto& v) {
            if (j.contains(k) && j[k].is_number()) v = static_cast<std::remove_reference_t<decltype(v)>>(j[k].get<double>());
        };
        auto flag = [&](const char* k, bool& v) { if (j.contains(k) && j[k].is_boolean()) v = j[k].get<bool>(); };
        str("companyName", s.companyName); str("productName", s.productName); str("version", s.version);
        str("description", s.description); str("bundleId", s.bundleId); str("iconPath", s.iconPath);
        flag("showSplash", s.showSplash); num("splashSeconds", s.splashSeconds); num("titleFormat", s.titleFormat);
        flag("splashShowIcon", s.splashShowIcon); str("splashIconPath", s.splashIconPath); str("splashTitle", s.splashTitle); str("splashSubtitle", s.splashSubtitle);
        num("windowMode", s.windowMode); num("width", s.width); num("height", s.height); flag("resizable", s.resizable);
        flag("startMaximized", s.startMaximized); flag("alwaysOnTop", s.alwaysOnTop); flag("runInBackground", s.runInBackground);
        flag("showCursor", s.showCursor); flag("confineCursor", s.confineCursor);
        flag("vsync", s.vsync); num("targetFPS", s.targetFPS); num("idleFPS", s.idleFPS);
        if (j.contains("background") && j["background"].is_array() && j["background"].size() >= 3)
            for (int i = 0; i < 3; ++i) if (j["background"][i].is_number()) s.background[i] = j["background"][i].get<float>();
        num("textureFilter", s.textureFilter); num("renderScale", s.renderScale); num("msaa", s.msaa); flag("showStatsInGame", s.showStatsInGame);
        num("gravityY", s.gravityY); num("fixedHz", s.fixedHz); num("subSteps", s.subSteps); flag("allowSleeping", s.allowSleeping);
        num("maxFrameTime", s.maxFrameTime);
        num("masterVolume", s.masterVolume); num("musicVolume", s.musicVolume); num("effectsVolume", s.effectsVolume);
        flag("muteInBackground", s.muteInBackground);
        flag("autoRebuild", s.autoRebuild); flag("pauseOnScriptError", s.pauseOnScriptError); flag("warnOnMissingScript", s.warnOnMissingScript);
        flag("tintOnPlay", s.tintOnPlay); flag("autoSave", s.autoSave); num("autoSaveSeconds", s.autoSaveSeconds);
        flag("saveOnPlay", s.saveOnPlay);
        s.Clamp();
        return s;
    }

    static const char* PlatformName() {
#if defined(__APPLE__)
        return "macOS";
#elif defined(_WIN32)
        return "Windows";
#else
        return "Linux";
#endif
    }

    // What the game window is called. `fallbackName` is the project name when no product name is set.
    std::string WindowTitle(const std::string& fallbackName, const char* platform, const char* graphicsApi) const {
        const std::string name = productName.empty() ? fallbackName : productName;
        if (titleFormat == 1) return name + " | SAGE | " + platform + " | " + graphicsApi;
        if (titleFormat == 2) return name + " | SAGE | " + platform + " - " + graphicsApi;
        return name;
    }

    // Keeps every value inside what the engine can use.
    void Clamp() {
        width = std::clamp(width, 160, 16384);   height = std::clamp(height, 120, 16384);
        windowMode = std::clamp(windowMode, 0, 2);   textureFilter = std::clamp(textureFilter, 0, 1);
        targetFPS = std::clamp(targetFPS, 0, 1000);  idleFPS = std::clamp(idleFPS, 0, 240);
        renderScale = std::clamp(renderScale, 0.25f, 4.0f);
        fixedHz = std::clamp(fixedHz, 10, 480);      subSteps = std::clamp(subSteps, 1, 16);
        maxFrameTime = std::clamp(maxFrameTime, 0.05f, 1.0f);
        masterVolume = std::clamp(masterVolume, 0.0f, 1.0f); musicVolume = std::clamp(musicVolume, 0.0f, 1.0f);
        effectsVolume = std::clamp(effectsVolume, 0.0f, 1.0f);
        autoSaveSeconds = std::clamp(autoSaveSeconds, 1, 600);
        splashSeconds = std::clamp(splashSeconds, 1.0f, 10.0f);   titleFormat = std::clamp(titleFormat, 0, 2);
        if (msaa != 0 && msaa != 2 && msaa != 4 && msaa != 8) msaa = 0;
        for (float& c : background) c = std::clamp(c, 0.0f, 1.0f);
    }
};

} // namespace Sage
