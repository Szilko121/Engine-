/**
 * @file MaterialInspector.cpp
 * @brief Modern Unreal/Unity-style PBR Material Inspector (ImGui).
 *
 * Features:
 *  - Grouped collapsible sections with coloured headers
 *  - Colour picker + HDR emission with intensity multiplier
 *  - Sliders with live preview values
 *  - Quick-Save and "Mark dirty" on every change
 *  - Drag-and-drop payload "MATERIAL_ID" (int)
 */

#include "Editor/MaterialInspector.hpp"
#include "Editor/MaterialRegistry.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <cstring>
#include <cmath>

namespace MyEngine
{

// ─── colour constants ──────────────────────────────────────────────────────
static constexpr ImVec4 kAccent      {0.26f, 0.59f, 0.98f, 1.00f};
static constexpr ImVec4 kAccentDark  {0.18f, 0.42f, 0.72f, 1.00f};
static constexpr ImVec4 kGreen       {0.30f, 0.75f, 0.35f, 1.00f};
static constexpr ImVec4 kOrange      {0.90f, 0.55f, 0.15f, 1.00f};
static constexpr ImVec4 kRed         {0.85f, 0.25f, 0.25f, 1.00f};
static constexpr ImVec4 kYellow      {0.95f, 0.85f, 0.15f, 1.00f};
static constexpr ImVec4 kPurple      {0.65f, 0.35f, 0.90f, 1.00f};
static constexpr ImVec4 kTeal        {0.25f, 0.75f, 0.75f, 1.00f};
static constexpr ImVec4 kBg          {0.12f, 0.12f, 0.14f, 1.00f};
static constexpr ImVec4 kBgHeader    {0.17f, 0.17f, 0.20f, 1.00f};

// (helper functions removed – sliders are called directly with dirty flag inline)

// ─────────────────────────────────────────────────────────────────────────────
// SectionHeader
// ─────────────────────────────────────────────────────────────────────────────
bool MaterialInspector::SectionHeader(const char* icon,
                                       const char* label,
                                       bool defaultOpen)
{
    ImGui::PushStyleColor(ImGuiCol_Header,        ImVec4(0.20f,0.20f,0.24f,1.00f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.26f,0.26f,0.30f,1.00f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,  ImVec4(0.30f,0.30f,0.36f,1.00f));

    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_Framed        |
        ImGuiTreeNodeFlags_SpanAvailWidth|
        ImGuiTreeNodeFlags_AllowOverlap;
    if (defaultOpen) flags |= ImGuiTreeNodeFlags_DefaultOpen;

    std::string header = std::string(icon) + "  " + label;
    bool open = ImGui::TreeNodeEx(header.c_str(), flags);

    ImGui::PopStyleColor(3);

    if (open)
    {
        // accent line
        ImVec2 p = ImGui::GetItemRectMin();
        ImVec2 q{p.x + 3.0f,
                 p.y + ImGui::GetItemRectSize().y};
        ImGui::GetWindowDrawList()->AddRectFilled(p, q,
            IM_COL32(66,150,250,220));
    }
    return open;
}

// ─────────────────────────────────────────────────────────────────────────────
// Open / SetId
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::Open(int id)
{
    m_OpenId = id;
}

// ─────────────────────────────────────────────────────────────────────────────
// Main render
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::OnImGuiRender()
{
    // The panel lives inside the docked "Material Inspector" window.
    // Editor.cpp is responsible for calling ImGui::Begin/End.

    if (m_OpenId < 0)
    {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f,0.5f,0.5f,1.0f));
        ImGui::TextWrapped("Select a material in the Content Browser to inspect it.");
        ImGui::PopStyleColor();
        return;
    }

    auto* entry = MaterialRegistry::Get().EntryAt(m_OpenId);
    if (!entry)
    {
        m_OpenId = -1;
        return;
    }

    DrawHeader(*entry);
    ImGui::Spacing();
    DrawSurface(*entry);
    DrawEmission(*entry);
    DrawTransparency(*entry);
    DrawCoating(*entry);
    DrawSpecial(*entry);
    DrawUVMapping(*entry);
    ImGui::Spacing();
    DrawFooter(*entry);
}

// ─────────────────────────────────────────────────────────────────────────────
// Header – name + colour swatch
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::DrawHeader(MaterialEntry& e)
{
    // Material name edit
    char buf[128];
    std::strncpy(buf, e.Asset.Name.c_str(), sizeof(buf)-1);
    buf[sizeof(buf)-1] = '\0';

    ImGui::SetNextItemWidth(-1);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.18f,0.18f,0.22f,1.0f));
    if (ImGui::InputText("##MatName", buf, sizeof(buf)))
    {
        e.Asset.Name = buf;
        e.Dirty      = true;
    }
    ImGui::PopStyleColor();

    // File path (read-only small text)
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f,0.4f,0.5f,1.0f));
    std::string pathStr = e.Asset.File.string();
    ImGui::TextUnformatted(pathStr.c_str());
    ImGui::PopStyleColor();

    // Dirty badge
    if (e.Dirty)
    {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, kOrange);
        ImGui::TextUnformatted(" *");
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
}

// ─────────────────────────────────────────────────────────────────────────────
// Surface (Albedo / Roughness / Metallic / Normal strength)
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::DrawSurface(MaterialEntry& e)
{
    if (!SectionHeader("[Surface]", "Surface")) return;

    auto& a = e.Asset;

    // ---- Base Colour ----
    ImGui::Spacing();
    ImGui::TextColored(kAccent, "Base Colour");
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4,4));

    float col[3] = {a.Color.x, a.Color.y, a.Color.z};
    if (ImGui::ColorEdit3("##BaseColor", col,
            ImGuiColorEditFlags_Float |
            ImGuiColorEditFlags_HDR   |
            ImGuiColorEditFlags_PickerHueBar |
            ImGuiColorEditFlags_NoLabel))
    {
        a.Color = {col[0], col[1], col[2]};
        e.Dirty = true;
    }
    ImGui::PopStyleVar();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    // ---- PBR sliders ----
    ImGui::PushItemWidth(-140.0f);

    // Roughness
    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Roughness");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##Roughness", &a.Roughness, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    // Metallic
    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Metallic");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##Metallic", &a.Metallic, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    // Normal Strength
    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Normal Str.");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##NormStr", &a.normalStrength, 0.0f, 3.0f, "%.3f"))
        e.Dirty = true;

    // Roughness Contrast
    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Rough. Contrast");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##RoughContr", &a.roughnessContrast, 0.0f, 4.0f, "%.3f"))
        e.Dirty = true;

    // Roughness Floor
    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Rough. Floor");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##RoughFloor", &a.roughnessFloor, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    ImGui::PopItemWidth();

    // Two-Sided / UseAlbedo row
    ImGui::Spacing();
    bool ts = a.TwoSided;
    if (ImGui::Checkbox("Two-Sided", &ts)) { a.TwoSided = ts; e.Dirty = true; }
    ImGui::SameLine(140.0f);
    bool ua = a.UseAlbedo;
    if (ImGui::Checkbox("Use Albedo Texture", &ua)) { a.UseAlbedo = ua; e.Dirty = true; }

    ImGui::TreePop();
    ImGui::Spacing();
}

// ─────────────────────────────────────────────────────────────────────────────
// Emission
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::DrawEmission(MaterialEntry& e)
{
    if (!SectionHeader("[Emission]", "Emission", false)) return;

    auto& a = e.Asset;

    float emCol[3] = {a.Emission.x, a.Emission.y, a.Emission.z};
    ImGui::TextColored(kYellow, "Emission Colour / Intensity");
    if (ImGui::ColorEdit3("##EmisColor", emCol,
            ImGuiColorEditFlags_Float |
            ImGuiColorEditFlags_HDR   |
            ImGuiColorEditFlags_PickerHueBar))
    {
        a.Emission = {emCol[0], emCol[1], emCol[2]};
        e.Dirty    = true;
    }

    // Derived intensity readout
    float lum = 0.2126f*a.Emission.x + 0.7152f*a.Emission.y + 0.0722f*a.Emission.z;
    ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
    ImGui::Text("  Luminance: %.2f", lum);
    ImGui::PopStyleColor();

    ImGui::TreePop();
    ImGui::Spacing();
}

// ─────────────────────────────────────────────────────────────────────────────
// Transparency
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::DrawTransparency(MaterialEntry& e)
{
    if (!SectionHeader("[Opacity]", "Transparency / Opacity", false)) return;

    auto& a = e.Asset;

    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Opacity");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##Opacity", &a.Opacity, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Alpha Cutoff");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##AlphaCutoff", &a.AlphaCutoff, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    ImGui::Spacing();

    bool l = a.Lens;
    if (ImGui::Checkbox("Lens (Refractive)", &l)) { a.Lens = l; e.Dirty = true; }

    ImGui::TreePop();
    ImGui::Spacing();
}

// ─────────────────────────────────────────────────────────────────────────────
// Clear Coat
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::DrawCoating(MaterialEntry& e)
{
    if (!SectionHeader("[Coat]", "Clear Coat", false)) return;

    auto& a = e.Asset;

    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Clear Coat");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##ClearCoat", &a.ClearCoat, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Coat Roughness");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##CoatRough", &a.CoatRoughness, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    ImGui::TreePop();
    ImGui::Spacing();
}

// ─────────────────────────────────────────────────────────────────────────────
// Special (Leaf / Asphalt / Wetness / Vertex Coverage)
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::DrawSpecial(MaterialEntry& e)
{
    if (!SectionHeader("[Special]", "Special Properties", false)) return;

    auto& a = e.Asset;

    // Leaf
    ImGui::TextColored(kGreen, "Foliage");
    ImGui::Indent(12.0f);

    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Leaf Transmission");
    ImGui::SameLine(160.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##LeafTrans", &a.LeafTransmission, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    bool vc = a.VertexCoverage;
    if (ImGui::Checkbox("Vertex Coverage", &vc)) { a.VertexCoverage = vc; e.Dirty = true; }

    ImGui::Unindent(12.0f);
    ImGui::Spacing();

    // Asphalt / Wetness
    ImGui::TextColored(kTeal, "Road / Wet Surface");
    ImGui::Indent(12.0f);

    bool asp = a.Asphalt;
    if (ImGui::Checkbox("Asphalt Mode", &asp)) { a.Asphalt = asp; e.Dirty = true; }

    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Wetness");
    ImGui::SameLine(160.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##Wetness", &a.Wetness, 0.0f, 1.0f, "%.3f"))
        e.Dirty = true;

    ImGui::Unindent(12.0f);
    ImGui::TreePop();
    ImGui::Spacing();
}

// ─────────────────────────────────────────────────────────────────────────────
// UV Mapping
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::DrawUVMapping(MaterialEntry& e)
{
    if (!SectionHeader("[UV]", "UV Mapping", false)) return;

    auto& a = e.Asset;

    ImGui::TextColored(ImVec4(0.7f,0.7f,0.7f,1.f), "Texture Scale");
    ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::DragFloat("##TexScale", &a.TextureScale, 0.01f, 0.01f, 100.0f, "%.3f"))
        e.Dirty = true;

    float uvTile[2] = {a.UVTransform.x, a.UVTransform.y};
    if (ImGui::DragFloat2("UV Tiling", uvTile, 0.01f))
    {
        a.UVTransform.x = uvTile[0];
        a.UVTransform.y = uvTile[1];
        e.Dirty = true;
    }

    float uvOffset[2] = {a.UVTransform.z, a.UVTransform.w};
    if (ImGui::DragFloat2("UV Offset", uvOffset, 0.01f))
    {
        a.UVTransform.z = uvOffset[0];
        a.UVTransform.w = uvOffset[1];
        e.Dirty = true;
    }

    ImGui::TreePop();
    ImGui::Spacing();
}

// ─────────────────────────────────────────────────────────────────────────────
// Footer – Save / Revert
// ─────────────────────────────────────────────────────────────────────────────
void MaterialInspector::DrawFooter(MaterialEntry& e)
{
    float w = ImGui::GetContentRegionAvail().x;
    float btnW = (w - 8.0f) * 0.5f;

    // Save
    if (!e.Dirty) ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.18f,0.44f,0.80f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26f,0.59f,0.98f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.14f,0.35f,0.68f,1.0f));
    if (ImGui::Button("Save Material", ImVec2(btnW, 0)))
        MaterialRegistry::Get().Save(m_OpenId);
    ImGui::PopStyleColor(3);
    if (!e.Dirty) ImGui::EndDisabled();

    ImGui::SameLine(0.0f, 8.0f);

    // Revert
    if (!e.Dirty) ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.35f,0.14f,0.14f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.55f,0.20f,0.20f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.70f,0.10f,0.10f,1.0f));
    if (ImGui::Button("Revert", ImVec2(btnW, 0)))
    {
        ReadMaterialAsset(e.Asset);
        e.Dirty = false;
    }
    ImGui::PopStyleColor(3);
    if (!e.Dirty) ImGui::EndDisabled();
}

} // namespace MyEngine
