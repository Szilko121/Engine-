#include "SzEditor/HierarchyPanel.h"
#include "SzEditor/EditorActions.h"
#include "SzEditor/Icons.h"
#include <cstring>

namespace sz::editor {
namespace {
Icon IconFor(const GameObject* o) {
    if (o->Get<Camera>()) return Icon::Camera;
    if (o->Get<Light>()) return Icon::Light;
    if (o->Get<MeshFilter>()) return Icon::Cube;
    return Icon::Empty;
}
ImU32 IconColor(const GameObject* o, bool dim) {
    ImU32 c = o->Get<Camera>() ? IM_COL32(190, 190, 195, 255) : o->Get<Light>() ? IM_COL32(240, 205, 90, 255) : o->Get<MeshFilter>() ? IM_COL32(110, 170, 235, 255) : IM_COL32(150, 150, 156, 255);
    return dim ? (c & 0x00FFFFFF) | 0x80000000 : c;
}
bool Matches(const GameObject* o, const std::string& q) {
    if (q.rfind("t:", 0) == 0) {
        std::string t = ToLowerAscii(q.substr(2));
        for (auto& comp : o->components) if (ToLowerAscii(comp->typeInfo->name).find(t) != std::string::npos) return true;
        return false;
    }
    return ToLowerAscii(o->name).find(ToLowerAscii(q)) != std::string::npos;
}
}

void DrawCreateObjectMenu(EditorContext& c, GameObject* parent) {
    if (ImGui::MenuItem("Create Empty")) CreateEmptyObject(c, nullptr);
    if (ImGui::MenuItem("Create Empty Child", nullptr, false, parent != nullptr)) CreateEmptyObject(c, parent);
    if (ImGui::BeginMenu("3D Object")) {
        for (int i = 0; i < (int)BuiltinMesh::Count; ++i) if (ImGui::MenuItem(BuiltinMeshName((BuiltinMesh)i))) CreatePrimitiveObject(c, (BuiltinMesh)i);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Light")) {
        if (ImGui::MenuItem("Directional Light")) CreateLightObject(c, LightType::Directional);
        if (ImGui::MenuItem("Point Light")) CreateLightObject(c, LightType::Point);
        if (ImGui::MenuItem("Spot Light")) CreateLightObject(c, LightType::Spot);
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Camera")) CreateCameraObject(c);
}

void HierarchyPanel::BeginRename(GameObject* o) {
    m_renaming = o->id; m_focusRename = true;
    std::strncpy(m_renameBuf, o->name.c_str(), sizeof(m_renameBuf) - 1); m_renameBuf[sizeof(m_renameBuf) - 1] = 0;
}
void HierarchyPanel::CommitRename(EditorContext& c, GameObject* o) {
    std::string n = m_renameBuf;
    if (!n.empty() && n != o->name) {
        std::string before = o->name; o->name = n;
        c.undo.Push(MakeSetObjectFieldCommand(*c.scene, o->id, ObjectField::Name, before, n));
    }
    m_renaming = 0;
}

void HierarchyPanel::SelectWithModifiers(EditorContext& c, GameObject* o) {
    c.selectedAssetPath.clear();
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyShift && m_anchor) {
        auto a = std::find(m_visible.begin(), m_visible.end(), m_anchor), b = std::find(m_visible.begin(), m_visible.end(), o->id);
        if (a != m_visible.end() && b != m_visible.end()) {
            if (a > b) std::swap(a, b);
            if (!io.KeyCtrl) c.selection.ids.clear();
            for (auto it = a; it <= b; ++it) c.selection.Add(*it);
            c.selection.active = o->id;
            return;
        }
    }
    if (io.KeyCtrl) c.selection.Toggle(o->id); else c.selection.Set(o->id);
    m_anchor = o->id;
}

void HierarchyPanel::ContextMenu(EditorContext& c, GameObject* target) {
    if (target) {
        if (ImGui::MenuItem("Rename", "F2")) BeginRename(target);
        if (ImGui::MenuItem("Duplicate", "Ctrl+D")) DuplicateSelection(c);
        if (ImGui::MenuItem("Delete", "Del")) DeleteSelection(c);
        ImGui::Separator();
        if (ImGui::MenuItem("Copy", "Ctrl+C")) CopySelection(c);
    }
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, c.hasObjectClipboard)) PasteObjects(c, nullptr);
    if (ImGui::MenuItem("Paste As Child", nullptr, false, c.hasObjectClipboard && target)) PasteObjects(c, target);
    ImGui::Separator();
    DrawCreateObjectMenu(c, target);
    ImGui::Separator();
    ImGui::MenuItem("Create Prefab (phase F2)", nullptr, false, false);
}

void HierarchyPanel::DrawNode(EditorContext& c, GameObject* o) {
    ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(o->id)));
    m_visible.push_back(o->id);
    const bool selected = c.selection.Contains(o->id), inactive = !o->ActiveInHierarchy(), renaming = (m_renaming == o->id);
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanFullWidth;
    if (o->children.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
    if (selected) flags |= ImGuiTreeNodeFlags_Selected;
    if (auto* active=c.Active()) for (auto* parent=active->parent;parent;parent=parent->parent)
        if (parent==o) { ImGui::SetNextItemOpen(true,ImGuiCond_Always); break; }
    if (m_expandBMWParts && o->name=="Kerekek") ImGui::SetNextItemOpen(true,ImGuiCond_Always);
    if (inactive) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::SetNextItemAllowOverlap();
    std::string label = renaming ? std::string() : "     " + o->name;
    const bool opened = ImGui::TreeNodeEx(label.c_str(), flags);
    if (inactive) ImGui::PopStyleColor();

    const ImVec2 rmin = ImGui::GetItemRectMin(), rmax = ImGui::GetItemRectMax();
    const float h = rmax.y - rmin.y;
    ImGui::GetWindowDrawList()->PushClipRect(rmin, rmax, true);
    DrawIcon(ImGui::GetWindowDrawList(), IconFor(o), ImVec2(rmin.x + ImGui::GetTreeNodeToLabelSpacing() + h * 0.4f, rmin.y + h * 0.5f), h * 0.62f, IconColor(o, inactive));
    ImGui::GetWindowDrawList()->PopClipRect();

    if (renaming) {
        ImGui::SameLine(0, 4);
        if (m_focusRename) { ImGui::SetKeyboardFocusHere(); m_focusRename = false; }
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool enter = ImGui::InputText("##rename", m_renameBuf, sizeof(m_renameBuf), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) m_renaming = 0;
        else if (enter || ImGui::IsItemDeactivated()) CommitRename(c, o);
    } else {
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
            const ImGuiIO& io = ImGui::GetIO();
            if (!selected || io.KeyCtrl || io.KeyShift) SelectWithModifiers(c, o); else m_pendingSingle = o->id;
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_pendingSingle == o->id) { c.selectedAssetPath.clear(); c.selection.Set(o->id); m_anchor = o->id; }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) c.focusSelectionRequested = true;
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !selected) { c.selectedAssetPath.clear(); c.selection.Set(o->id); }
        if (ImGui::BeginPopupContextItem("##nodectx")) { ContextMenu(c, o); ImGui::EndPopup(); }

        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            if (!c.selection.Contains(o->id)) { c.selectedAssetPath.clear(); c.selection.Set(o->id); }
            std::vector<u64> ids; for (auto* s : FilterTopLevel(SelectedObjects(c))) ids.push_back(s->id);
            ImGui::SetDragDropPayload("SZ_OBJECTS", ids.data(), ids.size() * sizeof(u64));
            ImGui::TextUnformatted(ids.size() > 1 ? (std::to_string(ids.size()) + " objects").c_str() : o->name.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {                       // top quarter: before, bottom quarter: after, middle: make child
            float my = ImGui::GetMousePos().y;
            int zone = my < rmin.y + h * 0.25f ? 0 : (my > rmax.y - h * 0.25f ? 2 : 1);
            if (const auto* asset = ImGui::AcceptDragDropPayload("SZ_ATTACH_ASSET"))
                AttachScriptAsset(c, o, static_cast<const char*>(asset->Data), asset->DataSize);
            if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("SZ_OBJECTS", ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                ImDrawList* dl = ImGui::GetForegroundDrawList(); const ImU32 col = IM_COL32(240, 190, 60, 255);
                if (zone == 0) dl->AddLine(ImVec2(rmin.x, rmin.y), ImVec2(rmax.x, rmin.y), col, 2.0f);
                else if (zone == 2) dl->AddLine(ImVec2(rmin.x, rmax.y), ImVec2(rmax.x, rmax.y), col, 2.0f);
                else dl->AddRect(rmin, rmax, col, 0, 0, 2.0f);
                if (p->IsDelivery()) {
                    std::vector<GameObject*> objs; const u64* ids = static_cast<const u64*>(p->Data);
                    for (size_t i = 0; i < p->DataSize / sizeof(u64); ++i) if (auto* d = c.scene->Find(ids[i])) objs.push_back(d);
                    GameObject* np = zone == 1 ? o : o->parent; int idx = zone == 1 ? -1 : o->SiblingIndex() + (zone == 2 ? 1 : 0);
                    if (auto cmd = ReparentObjects(*c.scene, objs, np, idx, true)) c.undo.Push(std::move(cmd));
                }
            }
            ImGui::EndDragDropTarget();
        }
        // Scene visibility / pickability toggles (shown on hover or when set)
        if (ImGui::IsMouseHoveringRect(rmin, rmax, false) || o->editorHidden || o->editorLocked) {
            ImVec2 keep = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(rmax.x - 2 * (h + 2) - 4, rmin.y));
            if (IconButton("vis", o->editorHidden ? Icon::EyeOff : Icon::Eye, h, false, "Show/Hide in Scene view")) {
                c.undo.Push(MakeSetObjectFieldCommand(*c.scene, o->id, ObjectField::Hidden, o->editorHidden, !o->editorHidden)); o->editorHidden = !o->editorHidden;
            }
            ImGui::SameLine(0, 2);
            if (IconButton("lock", o->editorLocked ? Icon::Lock : Icon::Unlock, h, false, "Allow/Prevent picking in Scene view")) {
                c.undo.Push(MakeSetObjectFieldCommand(*c.scene, o->id, ObjectField::Locked, o->editorLocked, !o->editorLocked)); o->editorLocked = !o->editorLocked;
            }
            ImGui::SetCursorScreenPos(keep);
        }
    }
    if (opened) {
        auto kids = o->children;
        for (auto* k : kids) DrawNode(c, k);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void HierarchyPanel::DrawSearchResults(EditorContext& c) {
    std::string q = m_search;
    std::vector<GameObject*> hits;
    c.scene->ForEach([&](GameObject& o) { if (Matches(&o, q)) hits.push_back(&o); });
    ImGui::TextDisabled("%zu result(s)", hits.size());
    for (auto* o : hits) {
        ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(o->id)));
        m_visible.push_back(o->id);
        ImVec2 p = ImGui::GetCursorScreenPos(); float h = ImGui::GetFrameHeight();
        if (ImGui::Selectable(("     " + o->name).c_str(), c.selection.Contains(o->id), ImGuiSelectableFlags_SpanAllColumns)) SelectWithModifiers(c, o);
        DrawIcon(ImGui::GetWindowDrawList(), IconFor(o), ImVec2(p.x + h * 0.4f + 2, p.y + h * 0.5f), h * 0.62f, IconColor(o, false));
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) c.focusSelectionRequested = true;
        if (ImGui::BeginPopupContextItem("##hitctx")) { if (!c.selection.Contains(o->id)) { c.selectedAssetPath.clear(); c.selection.Set(o->id); } ContextMenu(c, o); ImGui::EndPopup(); }
        ImGui::PopID();
    }
}

void HierarchyPanel::OnGui(EditorContext& c) {
    if (!ImGui::Begin(m_title, &open)) { ImGui::End(); return; }
    m_visible.clear();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##hsearch", "Search: name or t:Component", m_search, sizeof(m_search));
    ImGui::Separator();
    ImGui::TextDisabled("%s%s", c.scene->name.empty() ? "Untitled" : c.scene->name.c_str(), c.undo.IsDirty() ? " *" : "");

    if (m_search[0]) DrawSearchResults(c);
    else {
        auto roots = c.scene->Roots();
        for (auto* r : roots) DrawNode(c, r);
        // Empty area: click clears the selection, drop moves objects to the root, right-click creates.
        ImVec2 avail = ImGui::GetContentRegionAvail();
        ImGui::InvisibleButton("##empty", ImVec2(std::max(avail.x, 1.0f), std::max(avail.y, 24.0f)));
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) { c.selectedAssetPath.clear(); c.selection.Clear(); }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("SZ_OBJECTS")) {
                std::vector<GameObject*> objs; const u64* ids = static_cast<const u64*>(p->Data);
                for (size_t i = 0; i < p->DataSize / sizeof(u64); ++i) if (auto* d = c.scene->Find(ids[i])) objs.push_back(d);
                if (auto cmd = ReparentObjects(*c.scene, objs, nullptr, -1, true)) c.undo.Push(std::move(cmd));
            }
            ImGui::EndDragDropTarget();
        }
        if (ImGui::BeginPopupContextItem("##emptyctx")) { ContextMenu(c, nullptr); ImGui::EndPopup(); }
    }
    m_expandBMWParts=false;
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) m_pendingSingle = 0;

    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && m_renaming == 0) {
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) DeleteSelection(c);
        if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) if (auto* a = c.Active()) BeginRename(a);
    }
    ImGui::End();
}
} // namespace sz::editor
