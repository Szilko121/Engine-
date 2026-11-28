#pragma once
#include "SzEditor/EditorContext.h"

namespace sz::editor {
// "Create" entries shared by the GameObject menu and the Hierarchy context menu.
void DrawCreateObjectMenu(EditorContext& c, GameObject* parentForEmptyChild);

class HierarchyPanel : public Panel {
public:
    HierarchyPanel() : Panel("Hierarchy") {}
    void OnGui(EditorContext& c) override;
    void ExpandBMWPartsOnce() { m_expandBMWParts = true; }
private:
    void DrawNode(EditorContext& c, GameObject* o);
    void DrawSearchResults(EditorContext& c);
    void ContextMenu(EditorContext& c, GameObject* target);
    void SelectWithModifiers(EditorContext& c, GameObject* o);
    void BeginRename(GameObject* o);
    void CommitRename(EditorContext& c, GameObject* o);
    char m_search[128] = {};
    char m_renameBuf[256] = {};
    u64 m_renaming = 0, m_pendingSingle = 0, m_anchor = 0;
    bool m_focusRename = false;
    bool m_expandBMWParts = false;
    std::vector<u64> m_visible;           // flattened visible order (shift-click range select)
};
} // namespace sz::editor
