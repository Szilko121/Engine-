#pragma once
#include "SzEditor/EditorContext.h"

namespace sz::editor {
class ConsolePanel : public Panel {
public:
    ConsolePanel() : Panel("Console") {}
    void OnGui(EditorContext& c) override;
private:
    std::vector<LogEntry> m_entries;
    u64 m_revision = 0, m_clearedUpTo = 0;
    int m_selected = -1;
    bool m_showInfo = true, m_showWarn = true, m_showError = true, m_autoScroll = true;
    char m_filter[96] = {};
};
} // namespace sz::editor
