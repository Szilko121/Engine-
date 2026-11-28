#include "SzScene/Undo.h"
#include <chrono>

namespace sz {
static double Now() { using namespace std::chrono; return duration<double>(steady_clock::now().time_since_epoch()).count(); }

void UndoStack::Push(std::unique_ptr<Command> cmd) {
    double now = Now();
    if (m_cursor > 0 && m_cursor == m_stack.size() && !m_sealed && now - m_lastPush < 1.0 && m_stack.back()->TryMerge(*cmd)) { m_lastPush = now; return; }
    m_stack.resize(m_cursor); m_serials.resize(m_cursor);           // drop the redo branch
    m_stack.push_back(std::move(cmd)); m_serials.push_back(++m_counter);
    m_cursor = m_stack.size(); m_sealed = false; m_lastPush = now;
}
void UndoStack::Undo() { if (CanUndo()) { m_stack[--m_cursor]->Undo(); m_sealed = true; } }
void UndoStack::Redo() { if (CanRedo()) { m_stack[m_cursor++]->Redo(); m_sealed = true; } }
void UndoStack::Clear() { m_stack.clear(); m_serials.clear(); m_cursor = 0; m_savedSerial = 0; m_sealed = true; }
void UndoStack::MarkSaved() { m_savedSerial = CurrentSerial(); m_sealed = true; }
} // namespace sz
