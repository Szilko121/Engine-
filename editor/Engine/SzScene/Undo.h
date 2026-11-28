#pragma once
#include "SzCore/Types.h"

namespace sz {
// Commands are pushed AFTER the change was applied; Undo()/Redo() move between the two states.
class Command {
public:
    virtual ~Command() = default;
    virtual void Undo() = 0;
    virtual void Redo() = 0;
    virtual std::string Name() const = 0;
    // Consecutive edits of the same property (a drag, a color-picker session) collapse into one step.
    virtual bool TryMerge(const Command& /*next*/) { return false; }
};

class UndoStack {
public:
    void Push(std::unique_ptr<Command> cmd);
    bool CanUndo() const { return m_cursor > 0; }
    bool CanRedo() const { return m_cursor < m_stack.size(); }
    void Undo();
    void Redo();
    std::string UndoName() const { return CanUndo() ? m_stack[m_cursor - 1]->Name() : std::string(); }
    std::string RedoName() const { return CanRedo() ? m_stack[m_cursor]->Name() : std::string(); }
    void Clear();
    void MarkSaved();                 // also seals the top command so later edits cannot merge into saved state
    bool IsDirty() const { return CurrentSerial() != m_savedSerial; }
    void SealTop() { m_sealed = true; }   // call when a new edit gesture starts
private:
    u64 CurrentSerial() const { return m_cursor == 0 ? 0 : m_serials[m_cursor - 1]; }
    std::vector<std::unique_ptr<Command>> m_stack;
    std::vector<u64> m_serials;
    size_t m_cursor = 0;
    u64 m_counter = 0, m_savedSerial = 0;
    bool m_sealed = true;
    double m_lastPush = 0;
};
} // namespace sz
