#include "SzEditor/Icons.h"
#include <cmath>
#include <algorithm>

namespace sz::editor {
namespace {
ImVec2 Pol(ImVec2 c, float r, float deg) { float a = deg * 3.14159265f / 180.0f; return {c.x + std::cos(a) * r, c.y + std::sin(a) * r}; }
void Arrow(ImDrawList* dl, ImVec2 from, ImVec2 to, float head, ImU32 col, float th) {
    ImVec2 d = to - from; float l = std::sqrt(d.x * d.x + d.y * d.y); if (l < 1e-3f) return; d = d / l;
    ImVec2 n{-d.y, d.x};
    dl->AddLine(from, to, col, th);
    dl->AddTriangleFilled(to, to - d * head + n * head * 0.5f, to - d * head - n * head * 0.5f, col);
}
}

void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float s, ImU32 col) {
    float r = s * 0.5f, th = std::max(1.0f, s * 0.09f);
    switch (icon) {
    case Icon::Material:
        dl->AddCircle(c, r, col, 24, th);
        dl->PathArcTo(c, r * 0.67f, 3.45f, 4.65f, 8);
        dl->PathStroke(col, 0, th);
        dl->AddLine(Pol(c,r,150), Pol(c,r,28), col, th);
        break;
    case Icon::Cube: {
        ImVec2 p[6]; for (int i = 0; i < 6; ++i) p[i] = Pol(c, r, -90.0f + 60.0f * i);
        dl->AddPolyline(p, 6, col, ImDrawFlags_Closed, th);
        dl->AddLine(c, p[1], col, th); dl->AddLine(c, p[3], col, th); dl->AddLine(c, p[5], col, th);
        break; }
    case Icon::Camera:
        dl->AddRect(c + ImVec2(-r, -r * 0.5f), c + ImVec2(r * 0.3f, r * 0.5f), col, 1.0f, 0, th);
        dl->AddTriangleFilled(c + ImVec2(r * 0.35f, 0), c + ImVec2(r, -r * 0.5f), c + ImVec2(r, r * 0.5f), col);
        break;
    case Icon::Light:
        dl->AddCircleFilled(c, r * 0.38f, col, 16);
        for (int i = 0; i < 8; ++i) dl->AddLine(Pol(c, r * 0.6f, 45.0f * i), Pol(c, r, 45.0f * i), col, th);
        break;
    case Icon::Empty:
        dl->AddRect(c - ImVec2(r * 0.6f, r * 0.6f), c + ImVec2(r * 0.6f, r * 0.6f), col, 1.0f, 0, th);
        break;
    case Icon::Folder:
        dl->AddRectFilled(c + ImVec2(-r, -r * 0.65f), c + ImVec2(-r * 0.1f, -r * 0.35f), col, 2.0f);
        dl->AddRectFilled(c + ImVec2(-r, -r * 0.45f), c + ImVec2(r, r * 0.7f), col, 2.0f);
        break;
    case Icon::File: {
        ImVec2 a = c + ImVec2(-r * 0.7f, -r), b = c + ImVec2(r * 0.7f, r);
        dl->AddRectFilled(a, b, col, 2.0f);
        break; }
    case Icon::Eye: case Icon::EyeOff: {
        ImVec2 p[12];
        for (int i = 0; i < 6; ++i) { float t = (float)i / 5.0f * 2.0f - 1.0f; p[i] = c + ImVec2(t * r, -(1 - t * t) * r * 0.55f); p[11 - i] = c + ImVec2(t * r, (1 - t * t) * r * 0.55f); }
        dl->AddPolyline(p, 12, col, ImDrawFlags_Closed, th);
        dl->AddCircleFilled(c, r * 0.25f, col, 12);
        if (icon == Icon::EyeOff) dl->AddLine(c + ImVec2(-r, r * 0.8f), c + ImVec2(r, -r * 0.8f), col, th * 1.3f);
        break; }
    case Icon::Lock: case Icon::Unlock: {
        dl->AddRectFilled(c + ImVec2(-r * 0.6f, -r * 0.1f), c + ImVec2(r * 0.6f, r * 0.8f), col, 2.0f);
        ImVec2 p[9]; float off = icon == Icon::Unlock ? 0.55f : 0.0f;
        for (int i = 0; i < 9; ++i) { float a = 3.14159265f * (float)i / 8.0f; p[i] = c + ImVec2(-std::cos(a) * r * 0.38f + off * r * 0.5f, -r * 0.1f - std::sin(a) * r * 0.55f); }
        dl->AddPolyline(p, 9, col, 0, th);
        break; }
    case Icon::Hand:
        dl->AddRectFilled(c + ImVec2(-r * 0.55f, -r * 0.05f), c + ImVec2(r * 0.55f, r * 0.85f), col, 3.0f);
        for (int i = 0; i < 4; ++i) { float x = -r * 0.45f + i * r * 0.3f; dl->AddLine(c + ImVec2(x, -r * 0.05f), c + ImVec2(x, -r * (0.7f + (i == 1 || i == 2 ? 0.2f : 0.0f))), col, th * 1.6f); }
        break;
    case Icon::Move:
        Arrow(dl, c, c + ImVec2(r, 0), r * 0.5f, col, th); Arrow(dl, c, c + ImVec2(-r, 0), r * 0.5f, col, th);
        Arrow(dl, c, c + ImVec2(0, r), r * 0.5f, col, th); Arrow(dl, c, c + ImVec2(0, -r), r * 0.5f, col, th);
        break;
    case Icon::Rotate: {
        ImVec2 p[16]; for (int i = 0; i < 16; ++i) p[i] = Pol(c, r * 0.85f, -60.0f + 280.0f * i / 15.0f);
        dl->AddPolyline(p, 16, col, 0, th);
        ImVec2 d = p[15] - p[14]; float l = std::sqrt(d.x * d.x + d.y * d.y); d = d / (l > 1e-3f ? l : 1.0f);
        ImVec2 n{-d.y, d.x}; ImVec2 tip = p[15] + d * r * 0.35f;
        dl->AddTriangleFilled(tip, p[15] + n * r * 0.3f, p[15] - n * r * 0.3f, col);
        break; }
    case Icon::Scale:
        dl->AddRect(c + ImVec2(-r, -r * 0.2f), c + ImVec2(r * 0.2f, r), col, 0.0f, 0, th);
        Arrow(dl, c + ImVec2(-r * 0.1f, r * 0.1f), c + ImVec2(r, -r), r * 0.5f, col, th);
        break;
    case Icon::Play: dl->AddTriangleFilled(c + ImVec2(-r * 0.6f, -r * 0.8f), c + ImVec2(-r * 0.6f, r * 0.8f), c + ImVec2(r * 0.8f, 0), col); break;
    case Icon::ScriptCSharp: case Icon::ScriptCpp: case Icon::ScriptController: {
        const ImVec2 page[] = {
            c + ImVec2(-r*.72f,-r), c + ImVec2(r*.19f,-r),
            c + ImVec2(r*.72f,-r*.47f), c + ImVec2(r*.72f,r),
            c + ImVec2(-r*.72f,r)
        };
        dl->AddConvexPolyFilled(page,5,col);
        dl->AddTriangleFilled(page[1],page[2],c+ImVec2(r*.19f,-r*.47f),IM_COL32(79,98,120,255));
        const char* label = icon == Icon::ScriptCSharp ? "C#" : icon == Icon::ScriptCpp ? "++" : "FPS";
        const float fontSize = s * (icon == Icon::ScriptController ? .42f : .53f);
        ImFont* font = ImGui::GetFont();
        const float labelWidth = font->CalcTextSizeA(fontSize,FLT_MAX,0,label).x;
        dl->AddText(font,fontSize,c+ImVec2(-labelWidth*.5f,-r*.23f),IM_COL32(22,38,54,255),label);
        break;
    }
    case Icon::Stop: dl->AddRectFilled(c + ImVec2(-r * 0.62f, -r * 0.62f), c + ImVec2(r * 0.62f, r * 0.62f), col, 1.5f); break;
    case Icon::Pause:
        dl->AddRectFilled(c + ImVec2(-r * 0.6f, -r * 0.7f), c + ImVec2(-r * 0.15f, r * 0.7f), col);
        dl->AddRectFilled(c + ImVec2(r * 0.15f, -r * 0.7f), c + ImVec2(r * 0.6f, r * 0.7f), col);
        break;
    case Icon::Step:
        dl->AddTriangleFilled(c + ImVec2(-r * 0.7f, -r * 0.7f), c + ImVec2(-r * 0.7f, r * 0.7f), c + ImVec2(r * 0.3f, 0), col);
        dl->AddRectFilled(c + ImVec2(r * 0.4f, -r * 0.7f), c + ImVec2(r * 0.75f, r * 0.7f), col);
        break;
    }
}

bool IconButton(const char* id, Icon icon, float size, bool active, const char* tooltip, bool enabled) {
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (!enabled) ImGui::BeginDisabled();
    bool clicked = ImGui::InvisibleButton("##ib", ImVec2(size, size));
    bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (!enabled) ImGui::EndDisabled();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active || hovered || held) dl->AddRectFilled(p, p + ImVec2(size, size), ImGui::GetColorU32(active ? ImGuiCol_ButtonActive : (held ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered)), 3.0f);
    DrawIcon(dl, icon, p + ImVec2(size, size) * 0.5f, size * 0.55f, ImGui::GetColorU32(enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    if (tooltip && (hovered || (!enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)))) ImGui::SetTooltip("%s", tooltip);
    ImGui::PopID();
    return clicked && enabled;
}
} // namespace sz::editor
