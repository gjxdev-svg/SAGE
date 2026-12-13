#pragma once

// The "Input Actions" window: action maps on the left, actions and their inputs in the middle, properties on the right.
// It edits Scripts/GameScripts/controls.input. Every change is a Command (undo / redo), saving writes the file and binds
// the new inputs to the running game right away. New action NAMES reach C# code after the scripts are built again.

#include "Input/ControlsFile.h"

#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

struct ImFont;
struct ImVec4;

namespace Sage {

    class EditorShell;

    class InputActionsPanel {
    public:
        InputActionsPanel(InputManager& input, EditorShell& shell, std::filesystem::path file, const std::filesystem::path& font);
        ~InputActionsPanel();

        InputActionsPanel(const InputActionsPanel&) = delete;
        InputActionsPanel& operator=(const InputActionsPanel&) = delete;

        void Draw();     // the window's contents (register with EditorShell)
        void Update();   // call every frame before EditorShell::Draw, open or not

        // Binds the inputs saved in the file to the game. Call after the scripts (re)load. Does nothing without a file.
        void ApplySaved();

        // Selects the action with this name (does nothing if there is none).
        void Show(const std::string& action);

    private:
        // Shared with the undo commands, which may outlive a single frame.
        struct Document { Controls::File file; };

        // What is selected: a map, an action in it, or one input of that action (-1 = not that deep).
        struct Selection { int map = 0, action = -1, binding = -1; };

        // loading and saving
        void Load();
        bool Save();
        bool Dirty() const;
        void Commit(const Controls::File& before, const char* label, const std::string& mergeKey = {});

        // drawing
        void DrawToolbar();
        void DrawMaps();
        void DrawActions();
        void DrawProperties();
        void DrawMapProperties(Controls::ActionMap& map);
        void DrawActionProperties(Controls::Action& action);
        void DrawBindingProperties(Controls::Action& action, Controls::Binding& binding);
        bool InputCombo(const char* label, std::string& input, bool vector);

        // edits
        void AddMap();
        void AddAction(Controls::ActionType type);
        void AddBinding(Controls::Action& action, const std::string& part, bool listen);
        void DeleteSelected();
        void SetType(Controls::Action& action, Controls::ActionType type);
        std::string UniqueName(const std::string& base) const;
        bool NameTaken(const std::string& name, const Controls::Action* except) const;

        // "press a key" binding
        void StartListening();
        void StopListening();
        void PollListening();
        void Assign(Controls::Binding& binding, Controls::ActionType type, const std::string& input);

        Controls::Action* SelectedAction();
        Controls::ActionMap* SelectedMap();
        void ClampSelection();

        InputManager& m_input;
        EditorShell& m_shell;
        std::filesystem::path m_path;
        ImFont* m_font = nullptr;

        std::shared_ptr<Document>       m_doc = std::make_shared<Document>();
        std::string                     m_savedText;          // what the file holds
        std::filesystem::file_time_type m_fileTime{};
        std::vector<std::string>        m_errors;             // the file can't be edited while it has any
        std::set<std::string>           m_applied;            // actions bound by ApplySaved, to clear deleted ones
        bool                            m_changedOnDisk = false;
        std::string                     m_status;
        double                          m_nextFileCheck = 0.0;

        Selection m_sel;
        bool      m_autoSave = false;
        char      m_search[64] = {};
        char      m_keyFilter[64] = {};
        char      m_nameBuffer[64] = {};
        char      m_noteBuffer[512] = {};
        std::string m_bufferOwner;   // which item the text buffers belong to
        std::string m_nameError;

        // listening state
        bool                      m_listening = false;
        int                       m_listenFrames = 0;
        std::vector<SDL_Scancode> m_chord;               // keys pressed since listening started, in order
        std::vector<float>        m_axisStart;           // stick positions when it started
        bool                      m_overCancel = false;  // clicking "Cancel" must not bind the mouse button
        bool                      m_drawn = false;       // was the window visible last frame
    };

} // namespace Sage