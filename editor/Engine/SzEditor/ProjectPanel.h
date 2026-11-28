#pragma once
#include "SzEditor/EditorContext.h"
#include <unordered_map>

namespace sz::editor {
struct MaterialPreviewConfig {
    float color[3]{0.32f, 0.38f, 0.48f};
    float roughness = 0.42f, metallic = 0.15f, opacity = 1.0f;
    float emission[3]{};
    float clearCoat = 0.0f, coatRoughness = 0.18f;
    float normalStrength = 1.0f, roughnessContrast = 1.0f, roughnessFloor = 0.06f;
    int roughnessChannel = 0, occlusionChannel = 0;
    bool useAlbedo = true;
    std::string surfacePack;
    int packSlot = 0, packSize = 4096;
    std::string albedoTexture, normalTexture, roughnessTexture, metallicTexture, occlusionTexture;
};
void DrawInspectorMaterialPreview(const AssetEntry& asset, const fs::path& file, const MaterialPreviewConfig& material);
void DrawTextureThumbnail(const fs::path& file, float size, std::streamoff offset = -1, int side = 64);

class ProjectPanel : public Panel {
public:
    ProjectPanel() : Panel("Project") {}
    void OnGui(EditorContext& c) override;
    void FocusNextFrame() { m_focusNextFrame = true; }
    bool ConsumeFocusRequest() { const bool requested=m_focusNextFrame; m_focusNextFrame=false; return requested; }
    // Used by the Assets menu (they act on the current Project panel selection).
    size_t SelectedCount() const { return m_selected.size(); }
    void RenameSelected(EditorContext& c);
    void DuplicateSelected(EditorContext& c);
    void DeleteSelected();
    void ShowSelectedInExplorer(EditorContext& c);
private:
    void DrawFolderTree(EditorContext& c, const std::string& rel, bool defaultOpen);
    void DrawContent(EditorContext& c);
    void EnsureObjectLibrary(EditorContext& c);
    void CreatePrefabFromSelection(EditorContext& c);
    void SyncAssetInspector(EditorContext& c);
    void DrawBottomBar(EditorContext& c);
    void DrawItemContextMenu(EditorContext& c, const AssetEntry* e);
    void DrawCreateMenu(EditorContext& c, const std::string& folder);
    void HandleDrop(EditorContext& c, const std::string& destFolder);
    void SelectItem(EditorContext& c, const AssetEntry& e, const std::vector<const AssetEntry*>& order, int index);
    void BeginRename(const std::string& path, const std::string& currentName);
    bool IsSelected(const std::string& p) const { return std::find(m_selected.begin(), m_selected.end(), p) != m_selected.end(); }
    void Report(const Result<std::string>& r, const char* what);

    bool m_listView = false, m_focusRename = false, m_focusNextFrame = false;
    float m_iconSize = 72.0f;
    int m_typeFilter = 0, m_anchorIndex = -1;
    char m_search[128] = {}, m_renameBuf[256] = {};
    std::vector<std::string> m_selected, m_favorites;
    std::string m_renaming, m_deleteTarget;
    fs::path m_objectLibraryProject;

};
} // namespace sz::editor
