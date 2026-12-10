# SAGE Hub

The launcher for the SAGE Editor. Pick a project folder from anywhere on disk (or make a new one anywhere) and it opens
straight in the editor. C++20, SDL3 + Dear ImGui + nlohmann/json + stb from `Library/Include`; no new dependencies.

## Build

    cmake -S Hub -B Hub/build
    cmake --build Hub/build
    # macOS app bundle:  cmake --build Hub/build --target SageHubApp

The editor is built separately (`Editor/`). The Hub finds it by itself when it sits next to the Hub, in `Editor/build`, or in
`/Applications/SAGE.app`; otherwise use **Installs > Locate** and pick `MyEngine` (or `SAGE.app`).

## How it opens a project

`MyEngine --project <folder>`, the same command line the editor uses itself. Projects are read and written by the editor's
own code (`Editor/UI/EditorProject`, `ActiveProject.h`), and the project list is the editor's `projects.json`, so
projects opened in the editor show up in the Hub and the other way round. Hub-only data (favourites, installs, settings)
is in `hub.json` next to it.

## Screens

Get set up, Projects (add from disk, new project, favourites, per-project editor, sort, search), Templates (make a template
from a project), Installs (locate / default / remove), New project (Empty Project, the samples in `Samples/`, your
templates), Preferences (gear icon).

## Logo

Put `logo.png` in `Hub/Assets/`. Until then the editor icon is used.

## Developer flags

`--page setup|projects|templates|installs|new|install-dialog|prefs`, `--open <folder>`, `--capture <file.png>` (screenshot, then quit), `--size WxH`.

## Changes made to the editor for the Hub

- `Editor/main.cpp`: `--version` prints the version and exits (the Hub uses it to label installs).
- `Editor/UI/EditorProject.{h,cpp}`: `ProjectRegistry::Remove()`.
