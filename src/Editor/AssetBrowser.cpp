/**
 * @file AssetBrowser.cpp
 * @brief Modern grid-based Content Browser (Materials focus).
 *
 * Layout:
 *   [Toolbar]
 *   [Folder Tree | Asset Grid]
 *
 * Drag & Drop:
 *   Begin drag from a material tile → payload "MATERIAL_ID" (int).
 *   Details panel accepts this payload to assign the material.
 */

#include "Editor/AssetBrowser.hpp"
#include "Editor/MaterialRegistry.hpp"
#include "Editor/MaterialInspector.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cctype>
#include <cstring>

namespace MyEngine
{

// ─────────────────────────────────────────────────────────────────────────────
AssetBrowser::AssetBrowser()
{
    Refresh();
}

void AssetBrowser::Refresh()
{
    MaterialRegistry::Get().Refresh("assets");
    RebuildVisibleIds();
}

// ─────────────────────────────────────────────────────────────────────────────
// Visible ID list
// ─────────────────────────────────────────────────────────────────────────────
void AssetBrowser::RebuildVisibleIds()
{
    m_VisibleIds.clear();
    for (auto& e : MaterialRegistry::Get().Entries())
    {
        // Filter by folder
        auto rel = std::filesystem::relative(e.Asset.File.parent_path(),
                                             std::filesystem::path("assets") / "Materials");
        bool inFolder = (m_CurrentFolder == std::filesystem::path("assets") / "Materials")
                      || e.Asset.File.parent_path() == m_CurrentFolder;

        if (!inFolder) continue;
        if (!MatchesSearch(e.Asset.Name)) continue;

        m_VisibleIds.push_back(e.Id);
    }
}

bool AssetBrowser::MatchesSearch(const std::string& name) const
{
    if (m_SearchQuery.empty()) return true;
    std::string hay = name, needle = m_SearchQuery;
    std::transform(hay.begin(), hay.end(), hay.begin(), ::tolower);
    std::transform(needle.begin(), needle.end(), needle.begin(), ::tolower);
    return hay.find(needle) != std::string::npos;
}

// ─────────────────────────────────────────────────────────────────────────────
// Main render
// ─────────────────────────────────────────────────────────────────────────────
void AssetBrowser::OnImGuiRender(MaterialInspector& inspector)
{
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.11f,0.11f,0.13f,1.0f));
    ImGui::Begin("Asset Browser");

    DrawToolbar();
    ImGui::Separator();

    // Two-column layout: folder tree | asset grid
    float treeWidth = 160.0f;
    ImGui::Columns(2, "AssetBrowserCols", true);
    ImGui::SetColumnWidth(0, treeWidth);

    // ---- Left: Folder Tree ----
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.09f,0.09f,0.11f,1.0f));
    ImGui::BeginChild("##FolderTree", ImVec2(0,0), false);
    DrawFolderTree(std::filesystem::path("assets") / "Materials");
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::NextColumn();

    // ---- Right: Grid ----
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f,0.11f,0.13f,1.0f));
    ImGui::BeginChild("##AssetGrid", ImVec2(0,0), false);
    DrawMaterialGrid(inspector);
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Columns(1);

    // ---- Popups ----
    DrawNewMaterialPopup();

    ImGui::End();
    ImGui::PopStyleColor();
}

// ─────────────────────────────────────────────────────────────────────────────
// Toolbar
// ─────────────────────────────────────────────────────────────────────────────
void AssetBrowser::DrawToolbar()
{
    // Search
    ImGui::SetNextItemWidth(200.0f);
    char searchBuf[128];
    std::strncpy(searchBuf, m_SearchQuery.c_str(), sizeof(searchBuf)-1);
    searchBuf[sizeof(searchBuf)-1] = '\0';
    if (ImGui::InputTextWithHint("##Search", "Search...", searchBuf, sizeof(searchBuf)))
    {
        m_SearchQuery = searchBuf;
        RebuildVisibleIds();
    }

    ImGui::SameLine();

    // Thumbnail size
    ImGui::SetNextItemWidth(90.0f);
    ImGui::SliderFloat("##TileSize", &m_ThumbnailSize, 48.0f, 128.0f, "Size %.0f");

    ImGui::SameLine();

    // Refresh
    if (ImGui::Button("⟳ Refresh"))
        Refresh();

    ImGui::SameLine();

    // New material button (opens popup)
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.18f,0.44f,0.80f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26f,0.59f,0.98f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.14f,0.35f,0.68f,1.0f));
    if (ImGui::Button("+ New Material"))
    {
        m_ShowNewMatPopup = true;
        m_NewMatName      = "New Material";
        m_SelectedPreset  = "Default";
        ImGui::OpenPopup("##NewMaterialPopup");
    }
    ImGui::PopStyleColor(3);
}

// ─────────────────────────────────────────────────────────────────────────────
// Folder Tree (left panel)
// ─────────────────────────────────────────────────────────────────────────────
void AssetBrowser::DrawFolderTree(const std::filesystem::path& root)
{
    if (!std::filesystem::exists(root)) return;

    // Root entry
    bool rootOpen = ImGui::TreeNodeEx("Materials", ImGuiTreeNodeFlags_DefaultOpen |
                                                     ImGuiTreeNodeFlags_SpanAvailWidth);
    if (ImGui::IsItemClicked())
    {
        m_CurrentFolder = root;
        RebuildVisibleIds();
    }

    if (rootOpen)
    {
        // Enumerate sub-folders
        for (auto& p : std::filesystem::directory_iterator(root))
        {
            if (!p.is_directory()) continue;
            std::string folderName = p.path().filename().string();

            bool selected = (m_CurrentFolder == p.path());
            if (selected)
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f,0.75f,1.0f,1.0f));

            bool open = ImGui::TreeNodeEx(folderName.c_str(),
                ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_SpanAvailWidth);
            if (ImGui::IsItemClicked())
            {
                m_CurrentFolder = p.path();
                RebuildVisibleIds();
            }
            if (open) ImGui::TreePop();

            if (selected) ImGui::PopStyleColor();
        }
        ImGui::TreePop();
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Colour preview helper
// ─────────────────────────────────────────────────────────────────────────────
ImVec4 AssetBrowser::MaterialPreviewColour(const MaterialEntry& e) const
{
    return ImVec4(e.Asset.Color.x, e.Asset.Color.y, e.Asset.Color.z, 1.0f);
}

// ─────────────────────────────────────────────────────────────────────────────
// Asset Grid
// ─────────────────────────────────────────────────────────────────────────────
void AssetBrowser::DrawMaterialGrid(MaterialInspector& inspector)
{
    float avail   = ImGui::GetContentRegionAvail().x;
    float tileW   = m_ThumbnailSize + 8.0f;
    int   cols    = std::max(1, static_cast<int>(avail / tileW));

    if (m_VisibleIds.empty())
    {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f,0.4f,0.4f,1.0f));
        ImGui::TextWrapped("No materials found. Click '+ New Material' to create one.");
        ImGui::PopStyleColor();
        return;
    }

    int col = 0;
    for (int id : m_VisibleIds)
    {
        auto* entry = MaterialRegistry::Get().EntryAt(id);
        if (!entry) continue;

        ImGui::PushID(id);
        DrawMaterialTile(*entry, m_ThumbnailSize, inspector);
        ImGui::PopID();

        ++col;
        if (col % cols != 0) ImGui::SameLine();
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Single Material Tile
// ─────────────────────────────────────────────────────────────────────────────
void AssetBrowser::DrawMaterialTile(MaterialEntry& entry, float size,
                                     MaterialInspector& inspector)
{
    bool isOpen    = (inspector.GetOpenId() == entry.Id);
    ImVec4 baseCol = MaterialPreviewColour(entry);

    // Highlight selected
    ImVec4 bgCol = isOpen
        ? ImVec4(0.20f,0.35f,0.55f,1.0f)
        : ImVec4(0.16f,0.16f,0.19f,1.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, bgCol);
    ImGui::BeginChild("##Tile", ImVec2(size+8, size+32), true,
                      ImGuiWindowFlags_NoScrollbar);

    // ---- Colour thumbnail ----
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Background square
    ImVec4 darkened{baseCol.x*0.5f, baseCol.y*0.5f, baseCol.z*0.5f, 1.0f};
    dl->AddRectFilled(p, ImVec2(p.x+size, p.y+size),
        ImGui::ColorConvertFloat4ToU32(darkened), 6.0f);

    // Metallic shine overlay
    if (entry.Asset.Metallic > 0.1f)
    {
        ImVec4 shine{1.0f,1.0f,1.0f, entry.Asset.Metallic*0.3f};
        dl->AddRectFilled(p, ImVec2(p.x+size, p.y+size*0.4f),
            ImGui::ColorConvertFloat4ToU32(shine), 6.0f,
            ImDrawFlags_RoundCornersTop);
    }

    // Centre colour swatch
    float sw = size*0.55f;
    float sx = p.x + (size-sw)*0.5f;
    float sy = p.y + (size-sw)*0.5f;
    dl->AddRectFilled(ImVec2(sx,sy), ImVec2(sx+sw,sy+sw),
        ImGui::ColorConvertFloat4ToU32(baseCol), 4.0f);

    // Roughness bar at bottom
    float barH = 4.0f;
    float roughW = size * entry.Asset.Roughness;
    ImVec4 roughCol{0.3f,0.3f+entry.Asset.Roughness*0.4f,0.3f,1.0f};
    dl->AddRectFilled(ImVec2(p.x, p.y+size-barH),
                      ImVec2(p.x+roughW, p.y+size),
        ImGui::ColorConvertFloat4ToU32(roughCol));

    // Metallic badge
    if (entry.Asset.Metallic > 0.5f)
    {
        dl->AddCircleFilled(ImVec2(p.x+size-10, p.y+10), 5.0f,
            IM_COL32(220,220,80,230));
    }
    // Emissive badge
    if (entry.Asset.Emission.x+entry.Asset.Emission.y+entry.Asset.Emission.z > 0.1f)
    {
        dl->AddCircleFilled(ImVec2(p.x+size-22, p.y+10), 5.0f,
            IM_COL32(255,220,30,230));
    }

    // ---- Invisible clickable button over thumbnail ----
    ImGui::Dummy(ImVec2(size, size));

    // Click → open inspector
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
        inspector.Open(entry.Id);
    if (ImGui::IsItemClicked())
        inspector.Open(entry.Id);

    // ---- Drag & Drop source ----
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
    {
        ImGui::SetDragDropPayload("MATERIAL_ID", &entry.Id, sizeof(int));
        // Mini preview
        ImVec2 dp = ImGui::GetCursorScreenPos();
        ImGui::GetForegroundDrawList()->AddRectFilled(
            dp, ImVec2(dp.x+40, dp.y+40),
            ImGui::ColorConvertFloat4ToU32(baseCol), 4.0f);
        ImGui::Dummy(ImVec2(44,44));
        ImGui::SameLine();
        ImGui::TextUnformatted(entry.Asset.Name.c_str());
        ImGui::EndDragDropSource();
    }

    // ---- Right-click context menu ----
    if (ImGui::BeginPopupContextItem("##MatCtx"))
    {
        if (ImGui::MenuItem("Open in Inspector"))
            inspector.Open(entry.Id);
        ImGui::Separator();
        if (ImGui::MenuItem("Save"))
            MaterialRegistry::Get().Save(entry.Id);
        if (ImGui::MenuItem("Duplicate"))
        {
            int newId = MaterialRegistry::Get().CreateNew(
                entry.Asset.Name + " Copy", "");
            if (auto* ne = MaterialRegistry::Get().EntryAt(newId))
            {
                std::filesystem::path savedFile = ne->Asset.File;
                ne->Asset      = entry.Asset;
                ne->Asset.File = savedFile;
                ne->Asset.Name = savedFile.stem().string();
                MaterialRegistry::Get().Save(newId);
            }
            RebuildVisibleIds();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Delete"))
        {
            if (std::filesystem::exists(entry.Asset.File))
                std::filesystem::remove(entry.Asset.File);
            if (inspector.GetOpenId() == entry.Id)
                inspector.Open(-1);
            MaterialRegistry::Get().Refresh("assets");
            RebuildVisibleIds();
        }
        ImGui::EndPopup();
    }

    // ---- Label below thumbnail ----
    ImGui::SetNextItemWidth(size);
    ImGui::PushStyleColor(ImGuiCol_Text,
        isOpen ? ImVec4(0.6f,0.9f,1.0f,1.0f) : ImVec4(0.85f,0.85f,0.85f,1.0f));

    // Truncate name
    std::string display = entry.Asset.Name;
    if (display.size() > 12)
        display = display.substr(0, 11) + "…";
    ImGui::TextUnformatted(display.c_str());
    ImGui::PopStyleColor();

    // Tooltip with full name
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\n%s",
            entry.Asset.Name.c_str(),
            entry.Asset.File.string().c_str());

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// ─────────────────────────────────────────────────────────────────────────────
// New Material Popup
// ─────────────────────────────────────────────────────────────────────────────
void AssetBrowser::DrawNewMaterialPopup()
{
    if (!ImGui::IsPopupOpen("##NewMaterialPopup")) return;

    ImGui::SetNextWindowSize(ImVec2(380, 0), ImGuiCond_Always);
    if (ImGui::BeginPopupModal("##NewMaterialPopup", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoTitleBar))
    {
        ImGui::TextColored(ImVec4(0.4f,0.75f,1.0f,1.0f), "Create New Material");
        ImGui::Separator();
        ImGui::Spacing();

        // Name
        ImGui::Text("Name:");
        ImGui::SetNextItemWidth(-1);
        char nameBuf[128];
        std::strncpy(nameBuf, m_NewMatName.c_str(), sizeof(nameBuf)-1);
        nameBuf[sizeof(nameBuf)-1] = '\0';
        if (ImGui::InputText("##NewName", nameBuf, sizeof(nameBuf)))
            m_NewMatName = nameBuf;

        ImGui::Spacing();
        ImGui::Text("Preset:");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##Preset", m_SelectedPreset.c_str()))
        {
            for (auto& pr : MaterialRegistry::GetPresets())
            {
                bool sel = (pr.Name == m_SelectedPreset);
                if (ImGui::Selectable(pr.Name.c_str(), sel))
                    m_SelectedPreset = pr.Name;
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        float btnW = (ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f;

        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.18f,0.44f,0.80f,1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26f,0.59f,0.98f,1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.14f,0.35f,0.68f,1.0f));
        if (ImGui::Button("Create", ImVec2(btnW, 0)))
        {
            // Figure out relative folder
            std::filesystem::path relFolder = "";
            if (m_CurrentFolder != std::filesystem::path("assets") / "Materials")
                relFolder = std::filesystem::relative(m_CurrentFolder,
                                std::filesystem::path("assets") / "Materials");

            int newId = MaterialRegistry::Get().CreateFromPreset(m_SelectedPreset, relFolder);
            if (auto* e = MaterialRegistry::Get().EntryAt(newId))
            {
                e->Asset.Name = m_NewMatName;
                std::filesystem::path dir = e->Asset.File.parent_path();
                std::filesystem::path newFile = dir / (m_NewMatName + ".mat");
                // Rename file
                if (!std::filesystem::exists(newFile))
                {
                    std::filesystem::rename(e->Asset.File, newFile);
                    e->Asset.File = newFile;
                    e->Asset.Name = m_NewMatName;
                }
                MaterialRegistry::Get().Save(newId);
            }
            RebuildVisibleIds();
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor(3);

        ImGui::SameLine(0.0f, 8.0f);

        if (ImGui::Button("Cancel", ImVec2(btnW, 0)))
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }
}

} // namespace MyEngine
