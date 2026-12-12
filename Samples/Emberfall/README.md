# Emberfall

A small platformer in three stages, written entirely in C#. File > Open Project..., pick this folder, press Play.
Stages are text maps in `Assets/Maps/` (edit, save, press R in the game). Tuning lives in data assets under `Assets/Config`,
`Assets/Stages` and `Assets/Enemies`.

Keys: A/D move, Space jump (twice), Shift dash (aim with W/A/S/D), Q/E zoom, Esc pause, R restart, M mute.
Debug: F1 colliders, F2 crates, F3 overlay (click drops a crate), F6 engine hard reset.

## Where each part of the API is used

| Area | Files |
|---|---|
| Callbacks (Awake, OnEnable, Start, Update, LateUpdate, FixedUpdate, Draw, OnDisable, OnDestroy) | Game, GameTour, Turret |
| Hit, OnCollision Stay/Exit, OnTrigger Enter/Stay/Exit | Player, Bolt, Crate, BouncePad, Goal, Beacon, Fan |
| Routines, all wait types, Invoke family | Game (death, win, banner, music fades), GameTour, Turret, Fan |
| Clock, Maths, Vector and Color helpers, random helpers | Game, Player, Bat, GameTour |
| Physics: bodies, colliders, trigger boxes, forces, impulses, mass, angular velocity, gravity, contacts | Player, Fan, Saw, Lift, Turret, DevTools |
| Probe: Raycast, OverlapCircle/Box, CheckCircle/Box | Slime, Bat, Turret, Player, GameTour |
| Objects: Spawn, Find, FindAll, FindScript(s), GetScript, TryGetScript, HasScript, SendMessage, Instantiate (prefab and copy), AddScript, SetActive, SetEnabled | LevelBuilder, Game, Player, DevTools, Door, Pulser |
| Camera: height, position, follow, jump, half size | Game |
| Screen and DrawText | Signpost, Effects, DevTools |
| Input: generated Actions (button, axis, 2D), Held/Pressed/Released, Bind, Rumble | Player, Game, Prefs |
| Data assets, script fields and attributes, SaveData | GameConfig, Game, Prefs, Menus |
| Audio: Play, PlayVaried, PlayAt, PlayMusic, Voice, Mixer, AudioSource component | Game, Fan, Turret, Prefs, Main.scene |
| UI: .ui files, code-built canvases, every widget, custom widget, theme, toast/confirm/message/dialog | Menus, Hud, MiniMap, Assets/UI |
| Animation: PlayAnimation, StopAnimation, SetAnimationGrid | Goal |
| Level: RestartLevel, ToggleDebugDraw, LevelSize, SpawnCount, TryGetSpawn | DevTools, GameTour |
| Diagnostics: Print/Log families, Diag | GameTour, Game |

Not used, on purpose: `entity.Play(clip)` (needs `clips` authored on a SpriteAnimator, which the built-in atlas has no use for),
`Diag.DrawLine` (not implemented yet), `Vector3Action` (2D game).
The native tile level (`LevelSize`, `SpawnCount`, `TryGetSpawn`) is empty here because Emberfall builds its stages from script;
GameTour just shows what they return.

## Checks

`Tests/run_all.sh` needs only python3 and takes about a minute. It does not replace compiling the scripts, which the editor does
the first time you open the project. It verifies:

* every `AddScript("X")`, prefab and scene script names a real class; every sound, map, UI file and data asset exists, and asset
  fields match the C# classes (check_project.py)
* every Api call, widget property, Entity extension and Actions name used in the scripts exists in SageScriptCore (check_api.py)
* every stage in the chain ends on a "Level beat!" screen with Continue To Next Level (when there is one), Replay, Go to Leaderboard and Back Home, and that screen is not left invisible (check_win_flow.py)
* each stage can be finished, by searching for a route with a copy of the player's movement rules: run, jump, double jump,
  dash, bounce pads, wind fans, lifts, and the key before the door (check_reachability.py). Enemies and saws are ignored.

`Tools/` regenerates the maps and the audio (`python3 Tools/make_maps.py`).
