#pragma once

// Put this file in Editor/UI/CommandStack.h
//
// Every editor action that changes the scene or a project file must be a Command, so undo and redo work everywhere.
// Never change scene data directly from a panel: create a Command and pass it to CommandStack::Execute.

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace Sage {

class Command {
public:
    virtual ~Command() = default;

    virtual const char* Name() const = 0;   // shown in the Edit menu: "Undo <Name>"
    virtual void Do() = 0;                  // apply the change (also used again by Redo)
    virtual void Undo() = 0;                // restore the previous state exactly

    // Called on the LAST executed command with a newer one of the same kind that has already been applied
    // (for example every step of a slider drag). Return true if this command absorbed it, so the whole drag is one undo step.
    virtual bool TryMerge(const Command& newer) { (void)newer; return false; }
};

class CommandStack {
public:
    // Runs cmd->Do(), then remembers it. A new action clears the redo history.
    void Execute(std::unique_ptr<Command> cmd) {
        if (!cmd) return;
        cmd->Do();
        m_undone.clear();
        if (!m_done.empty() && m_done.back()->TryMerge(*cmd)) return;
        m_done.push_back(std::move(cmd));
        if (m_done.size() > kMaxSteps) m_done.erase(m_done.begin());
    }

    bool CanUndo() const { return !m_done.empty(); }
    bool CanRedo() const { return !m_undone.empty(); }
    const char* UndoName() const { return m_done.empty() ? "" : m_done.back()->Name(); }
    const char* RedoName() const { return m_undone.empty() ? "" : m_undone.back()->Name(); }

    void Undo() {
        if (m_done.empty()) return;
        std::unique_ptr<Command> cmd = std::move(m_done.back());
        m_done.pop_back();
        cmd->Undo();
        m_undone.push_back(std::move(cmd));
    }

    void Redo() {
        if (m_undone.empty()) return;
        std::unique_ptr<Command> cmd = std::move(m_undone.back());
        m_undone.pop_back();
        cmd->Do();
        m_done.push_back(std::move(cmd));
    }

    // Call when the scene is replaced (load, play mode stop): old commands would point at entities that no longer exist.
    void Clear() { m_done.clear(); m_undone.clear(); }

private:
    static constexpr std::size_t kMaxSteps = 200;
    std::vector<std::unique_ptr<Command>> m_done;
    std::vector<std::unique_ptr<Command>> m_undone;
};

} // namespace Sage
