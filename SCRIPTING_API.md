# SAGE scripting API

Reference for the C# layer that gameplay scripts use. Every file is under `Scripts/SageScriptCore/Api/`, one folder per area, and the Scripting panel shows the same folders under "Engine API". Everything listed here works in any script without a `using`.

## Model
- One script class per object. A script is a single `.cs` file that the editor can also show as nodes.
- Objects are `Entity` handles. Helpers are extension methods: `other.GetScript<Enemy>()`, `other.DistanceTo(Self)`.
- Scripts run in `Update` at the editor's frame rate. `FixedUpdate` runs at a fixed 60 Hz, together with physics.
- Scripts are built on a snapshot of the frame, with errors isolated per script: one script that throws or removes itself does not stop the others.

## Folders in Engine API
| Folder | Contents |
|---|---|
| Input | Input actions (`Actions.Jump.Pressed`), raw keys and pads |
| Objects | `Entity`, components, spawn / find / destroy, script lookup, `Instantiate` |
| Movement | Position, rotation, move |
| Physics | Bodies, colliders, triggers, forces; `Probe` ray casts and overlap queries |
| Maths | `Maths` helpers, vector members, easing |
| Time | `Clock` (delta, elapsed, scale) and the time blocks |
| Routines | `StartRoutine`, `WaitSeconds`, `WaitRealtime`, `WaitStep`, `WaitFrameEnd`, `WaitUntil`, `WaitWhile` |
| Rendering | Camera, sprites, HUD text, `Color` |
| Level | Level map helpers |
| Diagnostics | `Diag.Info / Warn / Error / Assert`, Console categories |
| Data | `SaveData`, data assets, script fields, attributes |
| Audio | `Sound`, `Voice`, `Mixer` |
| UI | `Canvas`, widgets, `Ui` (namespace `Sage.UI`) |

## Audio

Put `.wav`, `.mp3` or `.flac` files anywhere under Assets and refer to them by file name, with or without the extension. (`.ogg` is not supported.)

```csharp
Sound.Play("coin");                          // fire and forget
Sound.PlayVaried("jump", 0.6f);              // slightly different pitch each time
Voice music = Sound.PlayMusic("theme", 0.5f);  // streams and loops, on the Music bus
music.Volume = 0.2f; music.Pause(); music.Stop();
Sound.PlayAt("explosion", Position());       // quieter and panned with distance from the camera
Mixer.Master = 0.8f; Mixer.Effects = 0.5f;   // 0 to 1; the starting values come from Player Settings
Sound.StopAll();
```

`Voice` also has `IsPlaying`, `Pitch`, `Pan`, `Loop`, `Time`, `Length`, `Position` and `MakeSpatial`.
An object can also carry an **AudioSource** component (Inspector > Add Component): pick a clip, volume, pitch, loop, and turn on *spatial* to make it quieter with distance from the camera. It starts with the game and stops with its object, so a torch can crackle or a waterfall can roar with no script. Scripts can switch it with `SetEnabled("AudioSource", false)`.

Without a sound device the mixer still runs, so scripts behave the same; nothing is heard.

## UI

**A UI screen only shows up in the game when it is in the Hierarchy.** Make a `.ui` file in the UI Editor, then put it in your scene: drag the `.ui` file from the Project panel onto the Hierarchy, or right-click the Hierarchy > Create > UI > Canvas and pick the screen in the Inspector. That object (a `UICanvas`) draws the screen while it is active and removes it when it is destroyed. Reach its widgets from a script with `Self.GetScript<UICanvas>().Screen`.

You can also make or load a screen from code (below), which is handy for menus that appear on demand. Every canvas is an object in the Hierarchy while the game runs, including the ones code makes: `Canvas.Create("Hud")` adds an object named Hud, and `Destroy()` (or deleting the object) removes it.


A `Canvas` holds widgets. Make one in code, load one from `Assets/UI/Name.ui`, or both: load it, then find widgets by name and hook up behavior.
Add `using Sage.UI;` (new projects already include it).

```csharp
var hud = Canvas.Create("Hud");
var score = hud.Add(new Label("Score 0") { Anchor = Anchor.TopLeft, Offset = new(16, 16), FontSize = 24 });
score.Text = "Score 10";                                   // widgets are plain objects: change them any time

var menu = Canvas.Load("PauseMenu");                      // Assets/UI/PauseMenu.ui
menu!.FindWidget<Button>("resume")!.OnClick = () => menu.Destroy();
menu.Save();                                               // writes the canvas (and any changes) back as a .ui file
```

* **Placing** — `Anchor` (TopLeft … BottomRight, Stretch), `Offset`, `Size` (0 on an axis = fit content), `MinSize`, `MaxSize`, `Padding`.
  Containers arrange children with `Layout` (None, Vertical, Horizontal, Grid) plus `Spacing`, `GridColumns` and `ChildAlign`.
* **Canvas** — `SortOrder`, `Visible`, `Opacity`, `FadeTo`, `ScaleMode` (`ConstantPoints` or `ReferenceHeight` with `ReferenceHeight`), `Scale`.
  `Canvas.Find`, `Canvas.GetOrCreate`, `Canvas.All`, `Destroy`.
* **Widgets** — `Panel`, `Label`, `Button`, `Image`, `ProgressBar`, `Slider`, `Toggle` (checkbox, radio with `Group`, switch), `InputField`, `Stepper`, `Dropdown`, `ListBox`, `ScrollView`, `TabView`, `Separator`, `Spacer`, `Joystick`.
* **Every widget** — `Name`, `Visible`, `Enabled`, `Opacity`, `Tooltip`, `Tag`, `Order`, `Parent`, `Children`, `Add`, `Remove`, `Clear`, `Destroy`, `Find`, `FadeToOpacity`, `OnHoverEnter`, `OnHoverExit`, `OnPress`, `OnRelease`, `Bounds`, `IsHovered`, `IsPressed`, `IsFocused`.
* **Helpers** — `Ui.Toast("text")`, `Ui.Confirm(...)`, `Ui.Message(...)`, `Ui.Dialog(...)`, `Ui.Theme` (colors and font size for every canvas), `Ui.PointerOverUi` (skip game clicks when true), `Ui.WantsKeyboard` (a text field is being edited).
* **Your own widgets** — derive from `Widget` and override `Render`, `ContentSize`, `PointerDown`... .

**UI Editor** (Window > UI Editor; press **?** in its toolbar for a short guide) edits the `.ui` files visually: the Hierarchy lists the widgets (right-click to add inside one, drag a row onto another to move it in, eye and lock icons hide or protect a widget while you work), the middle view shows the screen laid out with the same rules as the game (drag to move, drag the squares to resize, wheel to zoom, Space + drag to pan, **Snap** for a grid), and the Inspector changes the selected widget (hover a name for a tooltip). Ctrl+Z undoes, Ctrl+S saves. Save writes `Assets/UI/Name.ui`, which scripts load with `Canvas.Load("Name")`.

**Scripts on widgets.** Give a widget a **Name**, then in the Inspector's Script section pick a class or type a new name and press Create (it writes `Scripts/<Name>.cs`). The class derives from `UiScript` and runs on that widget when the canvas loads: `OnStart()` once, `OnUpdate(dt)` every frame, `Widget` is the widget, `Find<Button>("name")` finds others on the canvas.

UI units are points with the origin at the top-left. Canvases are cleared when the game stops or the scripts reload.

## Callbacks
`Awake`, `OnEnable`, `OnDisable`, `Start`, `Update`, `LateUpdate`, `FixedUpdate`, `Draw`, `OnDestroy` (or `End`).
Collisions and triggers: `OnCollisionEnter2D / Stay2D / Exit2D`, `OnTriggerEnter2D / Stay2D / Exit2D` (tick `isTrigger` on the collider). `Hit(Entity other)` is a shorthand for collision enter. See `Samples/Platformer/Scripts/TriggerDemo.cs`.

## Timing
`Clock.DeltaTime`, `Clock.UnscaledDeltaTime`, `Clock.FixedDeltaTime`, `Clock.Elapsed`, `Clock.FrameCount`, and `Clock.Scale` (0 pauses scripts, routines, `Invoke` and physics; 0.5 is slow motion).
`Invoke / InvokeRepeating / CancelInvoke / IsInvoking` schedule calls.

## Fields and attributes
Public fields show in the Inspector and are saved with the object. Attributes: `Expose` (a private field that is still shown and saved), `HideInInspector`, `Range(min, max)` (slider), `Min(value)`, `Tooltip("text")`, `Header("text")`.

## Physics queries
`Probe.Raycast`, `Probe.OverlapCircleAll`, `Probe.OverlapBoxAll`; `AddForce`, `AddImpulse`, mass and angular velocity on any `Entity`.

## Saved values
`SaveData.SetInt / GetInt` (and float, string): stored in `Library/SaveData.json`, written on `Save()` and when scripts unload.

## Animation clips
A `SpriteAnimator` can hold named clips: `clips = "idle=0-3@8, run=4-9@12, jump=10@1!"` (name = frames @ frames per second, a trailing `!` plays once). `entity.Play("run")` switches clips; calling it every frame is safe.

## Not available yet
Nested prefabs and prefab overrides, editing several objects at once in the Inspector, bone or curve animation and a timeline, UI toolkit, audio mixer, particles, 3D, multiple scenes open at once, joints, layer masks, scene-view debug lines (`Diag.DrawLine` logs a warning).

## Editor
- Dark theme with flat panels. The menu bar turns orange while the game plays.
- Scene tools: Q hand, W move, E rotate, R scale, F frame selection. Gizmos support undo; hold Ctrl to snap.
- Selection: Ctrl / Cmd click toggles, Shift click selects a range in the Hierarchy, drag a box in the Scene view, Ctrl+A selects all. Gizmos, Delete, Duplicate, Copy and Paste work on the whole selection, each as a single undo step. The Inspector shows the last object picked.
- Ctrl+C / Ctrl+V copy and paste objects (pasted at the pointer in the Scene view); Ctrl+D duplicates; Del deletes.
- Prefabs: right-click an object, "Save as Prefab"; drag the file from the Project panel into the Scene view or call `Instantiate("Name")`.
- Level preview: a project can set `previewMap` in `project.sage`. The map is built into the Scene view as real objects under "Level Preview"; pressing Play replaces it with the live level. Edit > Rebuild Level Preview refreshes it.
- Files save automatically (every few seconds, when the window loses focus, on Play and on close). Script changes made in the editor or in another program are rebuilt and reloaded once they settle.

## Performance
- The frame rate has no cap and no vsync, and the status bar (bottom right) shows the real value. Edit > Performance has "Limit to 60 FPS" and "Save power when idle (30 FPS)".
- The build defaults to RelWithDebInfo. Use `-DCMAKE_BUILD_TYPE=Debug` only when stepping through code.
- CMake uses MSVC flags (`/W3 /MP /utf-8`) on Windows and GCC / Clang flags on Mac and Linux.
