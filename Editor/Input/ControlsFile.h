#pragma once

// The game's input actions: Scripts/GameScripts/controls.input.
//
//   [Gameplay]                                   an action map (a group, for organizing)
//   # Jump.                                      the action's description (hover text in code)
//   Jump = Space, W, Pad:South                   one line per action, any number of inputs
//   Move (Axis) = -A, +D, Pad:LeftStickX         -1..1
//   Look (2D) = Up:I, Down:K, Left:J, Right:L    Vector2
//   Fly (3D) = Forward:W, Backward:S, Up:E       Vector3
//   Save = Ctrl+S                                keys held together
//
// This module is the one place that turns an input's text ("Shift+W") into engine bindings. The editor window,
// the C# Bind() function and the generated Actions class all go through it.

#include "InputManager.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Sage::Controls {

// The numbers are shared with C# (Api.Declare).
enum class ActionType { Button = 0, Axis = 1, Vector2 = 2, Vector3 = 3 };

// One input of an action.
struct Binding {
    std::string part;             // vector actions: Up, Down, Left, Right, Forward, Backward. Empty for a whole stick.
    bool        negative = false; // axis actions: the input pushes towards -1
    std::string input;            // "A", "Shift+W", "LeftClick", "Pad:South". Empty = not chosen yet.
};

struct Action {
    std::string              name;
    ActionType               type = ActionType::Button;
    std::vector<std::string> notes;      // description lines
    std::vector<Binding>     bindings;
};

struct ActionMap {
    std::string         name;
    std::vector<Action> actions;
};

struct File {
    std::vector<std::string> header;     // comment block at the top of the file, kept as written
    std::vector<ActionMap>   maps;
};

// ---- text ------------------------------------------------------------------------------------------------------
// Returns false when any line could not be understood; `errors` then says which ones.
bool        Parse(const std::string& text, File& out, std::vector<std::string>& errors);
std::string Write(const File& file);

bool LoadFile(const std::filesystem::path& path, File& out, std::vector<std::string>& errors);
bool SaveFile(const std::filesystem::path& path, const File& file);

const char* TypeName(ActionType type);   // "Button", "Axis", "2D", "3D"
bool        IsValidName(const std::string& name);

// Splits "Up:-Shift+W" into its pieces / puts them together again.
Binding     ParseBinding(const std::string& token);
std::string FormatBinding(const Binding& binding, ActionType type);

// ---- inputs ----------------------------------------------------------------------------------------------------
std::string KeyToken(SDL_Scancode key);   // the name used in the file, empty if the key has none
bool        IsInputValid(const std::string& input);          // "Shift+W" yes, "Spcae" no
const std::vector<std::string>& GamepadInputs();             // "Pad:South", ...
std::string GamepadButtonToken(SDL_GamepadButton button);   // empty if the file has no name for it

// ---- engine ----------------------------------------------------------------------------------------------------
// Adds one input to the action `name`. Vector actions also get the actions "name/x", "name/y" and "name/z".
// `touched` (optional) receives the ids that were bound.
bool Bind(InputManager& input, const std::string& name, ActionType type, const std::string& token,
          std::vector<InputManager::ActionId>* touched = nullptr);
void Clear(InputManager& input, const std::string& name);   // registers the action and removes all its inputs
void Apply(InputManager& input, const File& file);          // Clear + Bind for every action in the file

} // namespace Sage::Controls
