#pragma once
/**
 * @file MaterialInspector.hpp
 * @brief Modern PBR Material Inspector panel (ImGui).
 *
 * Displays all properties of one MaterialAsset with section headers,
 * colour pickers, sliders, toggles and a quick-save button.
 * The panel handles drag-and-drop accept so you can drop a material from
 * the Content Browser onto a "Material slot" button in Details.
 */

#include "Editor/MaterialRegistry.hpp"
#include <imgui.h>
#include <string>

namespace MyEngine
{

class MaterialInspector
{
public:
    MaterialInspector() = default;

    /** Call once per frame inside OnImGuiRender(). */
    void OnImGuiRender();

    /** Open the inspector for a specific material id. -1 = none. */
    void Open(int materialId);

    /** Currently inspected id (-1 if none). */
    int  GetOpenId() const { return m_OpenId; }

    bool IsOpen() const { return m_OpenId >= 0; }

private:
    int  m_OpenId = -1;

    // helpers
    void DrawHeader    (MaterialEntry& e);
    void DrawSurface   (MaterialEntry& e);
    void DrawEmission  (MaterialEntry& e);
    void DrawTransparency(MaterialEntry& e);
    void DrawCoating   (MaterialEntry& e);
    void DrawSpecial   (MaterialEntry& e);
    void DrawUVMapping (MaterialEntry& e);
    void DrawFooter    (MaterialEntry& e);

    // section header with accent line
    bool SectionHeader(const char* icon, const char* label, bool defaultOpen = true);
};

} // namespace MyEngine
