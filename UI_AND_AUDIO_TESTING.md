# Testing notes: audio and in-game UI

Things to try
- Run the Platformer sample. Jump, collect coins, die and win to hear the sounds.
- F6 opens the widget tour, F7 the pause menu (loaded from Assets/UI/PauseMenu.ui).
- Window > UI Editor edits any .ui file in Assets/UI: add widgets, change properties, Save.
- Add an AudioSource component to an object to play a clip on start.
- Player Settings has the master, music and effects volume.

Known limits
- Audio formats: wav, mp3, flac. No .ogg yet.
- The UI Editor has no image picker (type the texture name). Undo keeps up to 100 steps per open canvas.
- Canvases are created from code or from .ui files; there is no canvas object in the scene yet.
- Audio has only been heard on the Mac build; the Linux test box has no sound device.
- No 3D until 2028.

When reporting a problem, include what you did, what you expected, and the editor log.

## UI Canvas object

1. Make a screen in the UI Editor and save it.
2. Drag the `.ui` file from Project onto the Hierarchy (or Create > UI > Canvas, then pick it in the Inspector).
3. Press Play: the screen is drawn. Untick Visible on the object to hide it; delete the object to remove it.
4. Select the `.ui` file in Project: the Inspector shows "Used by" with the objects that show it.
5. Project panel: select a file and press Delete, or right-click > Delete... (asks first).
