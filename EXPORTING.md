# Exporting a game

`File > Build Game...` packs the open project into something that runs without the editor.

| Platform | Result |
|---|---|
| macOS | `<Name>.app` (double-click it) |
| Windows | folder `<Name>/` holding `<Name>.exe` and one `SAGE_Data/` folder (shaders, .NET runtime, assets, game data) |
| Linux | folder `<Name>/` holding the `<Name>` executable and one `SAGE_Data/` folder |

The package holds the engine's player and the game, nothing else: no editor code, no Dear ImGui, no C# sources, no SDK.

```
<Name>.app/Contents/MacOS/<Name>              the player
<Name>.app/Contents/Resources/Shaders, dotnet (runtime only), SageScriptCore.*, Assets/Fonts
<Name>.app/Contents/Resources/Game/           project.sage, Assets/, GameScripts.dll, controls.input, scene_scripts.json
<Name>.app/Contents/Frameworks/SDL3.framework
```
Windows and Linux are the same, flat: the executable, the runtime files beside it, and `Game/`.

## Release and development builds

* **Release** (default): the engine and the game only. Give this one to players.
* **Development build** (checkbox): same game, plus a small debug overlay and a Debug script build.
  `F9` overlay (frame time, physics stats, log), `F10` collider outlines, `F11` pause, `F12` single step.
  Script errors open the log by itself.

`icon.png` in the project folder (next to `project.sage`) is used as the game's window icon.
Name, version, company and bundle id come from `Window > Player Settings`.

## Which platforms can I export to?

A platform is selectable once its player kit exists on disk under `PlayerKit/<platform>/` next to the editor.
The downloads from the `Build` workflow (`SAGE-Windows.zip`, `SAGE-macOS.zip`, `SAGE-Linux.zip`) already carry the kits for
macOS (Apple silicon), Windows (64-bit) and Linux (x86-64), so File > Build Game offers all three from whichever system
you run the editor on, with nothing to add. The `kits` job of `build.yml` builds each player on its own system.

Only when you build the editor yourself: `cmake --build build` makes the kit for the machine you are on (`SagePlayerKit`
target). For the other systems run the `Players` GitHub Action, download and unzip `PlayerKit-windows-x64` (or the Linux
one) and press **Add player kit...** in `File > Build Game...`; the editor keeps a copy in its per-user folder.
Copying the folder to `build/PlayerKit/windows-x64/` by hand also works.

## Icon, splash screen and window title

All three are in `Window > Player Settings > General` and saved in `project.sage` under `player`.

* **Game icon** (`iconPath`): a square PNG, 1024 px is best. Pick it with Browse... or type a path relative to the project
  folder. Without one the exporter uses `icon.png` in the project folder, and without that the SAGE icon, so an exported
  app never shows the blank system icon. On macOS the exporter builds `AppIcon.icns` (16 to 1024 px) and names it in
  `Info.plist`; the same PNG becomes the window icon on every platform. The Windows `.exe` file icon needs a resource
  edit that only a Windows build can do, so on Windows the icon appears on the window and the taskbar but not on the
  file in Explorer. Finder, Dock and Launchpad cache icons: if an old one shows, run `killall Finder Dock`.
* **Splash screen** (`showSplash`, `splashSeconds`, `splashShowIcon`, `splashTitle`, `splashSubtitle`): the game's icon
  and two lines of text fade in and out before the game starts. The title defaults to the product name; the subtitle
  defaults to "Made with the SAGE engine" and can be changed or emptied. The icon is the game's own (Player Settings
  icon, else `icon.png` in the project); a game with no icon of its own shows text only. Text is plain ASCII. Nothing of
  the game runs during it; a key or click after the first second moves on.
* **Window title** (`titleFormat`): `0` the product name, `1` `Name | SAGE | Platform | Graphics API`, `2`
  `Name | SAGE | Platform - Graphics API`. Example: `Emberfall | SAGE | macOS | Metal`.

## Notes

* macOS: the exporter signs the app ad-hoc when it runs on a Mac. That is enough to run it on that Mac. Giving it to other
  people needs an Apple Developer ID signature and notarization, which is outside the exporter.
  An app from another Mac or the web is quarantined: right-click > Open the first time.
* Linux: the player needs a Vulkan driver (Mesa or the vendor's) and ALSA or PulseAudio/PipeWire at runtime.
* The output folder is only ever replaced when the exporter made it (it leaves a `.sage-export` marker).
* Only the macOS build has been tested on a real machine by you; Windows and the Linux distributions are listed as
  supported only after their jobs in `.github/workflows/players.yml` are green.

## Tested so far

* Linux x86-64 (Ubuntu 24.04, software Vulkan): export from the editor, the packaged game runs from another folder
  with its own .NET runtime and shaders; the release player contains no ImGui symbols.
* Unit tests cover the package layout for Linux, macOS bundle, release vs development and the safe-replace rule.

## Icons

Player Settings has two icons, and both are copied into the game when it is built (so the game looks the same after it is moved):

* **Game icon**: the window, the taskbar, Explorer/Finder, shortcuts. Windows also gets it inside the `.exe` itself (macOS in the app's `AppIcon.icns`).
* **Splash icon**: only the splash screen (`Game/splash_icon.png`). Empty: the splash uses the game icon.

An icon picked from outside the project is copied into the project's `Assets/Icons/`.

The Windows `.exe` icon needs a player kit built with this version or newer (the kit's exe carries bitmap icon images that the exporter overwrites).
Older kits still export fine, but their `.exe` keeps the SAGE icon (the export log says so). Release players have no command prompt; the
development build keeps one for its log.
