#pragma once
/**
 * @file AssetBrowser.hpp
 * @brief Modern Content Browser for MyEngine.
 *
 * Shows assets in a grid (Materials, Textures, Meshes…).
 * Supports:
 *   – Folder navigation
 *   – Material icons with colour preview
 *   – Drag & Drop  "MATERIAL_ID" payload (int)
 *   – Right-click context menu (New Material, Rename, Delete)
 *   – Search / filter bar
 *   – One-click open in MaterialInspector
 */

#include "Editor/MaterialRegistry.hpp"
#include "Editor/MaterialInspector.hpp"

#include <imgui.h>
#include <filesystem>
#include <string>
#include <vector>

namespace MyEngine
{

class AssetBrowser
{
public:
    AssetBrowser();

    /** Call once per frame inside OnImGuiRender(). Creates its own ImGui::Begin/End. */
    void OnImGuiRender(MaterialInspector& inspector);

    /** Call when the registry has been refreshed externally. */
    void Refresh();

private:
    // ---- state ----
    std::filesystem::path m_CurrentFolder{"assets"};
    std::string           m_SearchQuery;
    float                 m_ThumbnailSize = 76.0f;

    // Which material preset popup is open
    bool                  m_ShowNewMatPopup = false;
    std::string           m_NewMatName;
    std::string           m_SelectedPreset;

    // ---- drawing ----
    void DrawToolbar();
    void DrawFolderTree(const std::filesystem::path& root);
    void DrawMaterialGrid(MaterialInspector& inspector);
    void DrawMaterialTile(MaterialEntry& entry, float size,
                          MaterialInspector& inspector);
    void DrawNewMaterialPopup();

    // ---- helpers ----
    bool MatchesSearch(const std::string& name) const;
    ImVec4 MaterialPreviewColour(const MaterialEntry& e) const;

    // cached list of entries visible in m_CurrentFolder
    std::vector<int> m_VisibleIds;
    void RebuildVisibleIds();
};

} // namespace MyEngine
