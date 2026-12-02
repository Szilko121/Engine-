#pragma once
#include "SzEditor/ScriptSession.h"
#include "SzEditor/ImGuiInclude.h"

namespace sz::editor {
// Interactive viewport: fly/orbit/pan/zoom camera, picking, Move/Rotate/Scale gizmo, grid and gizmo overlays.
// It renders through the engine's own SceneRenderer (no separate preview renderer).
class SceneViewPanel : public Panel {
public:
    SceneViewPanel() : Panel("Scene") {}
    void OnGui(EditorContext& c) override;
    void UsePBRLaboratoryCamera();
    void UseBMWCamera();
    void UseGITestCamera();
    void UseGIWindowRoomCamera();
    void UseReflectionRoomCamera();
    void UseBMWPaintCloseupCamera();
    void UseBMWSunsetReferenceCamera();
    void UsePalmShowcaseCamera();
    void UseGTACamera();
    void UseGraphicsCamera();
    void UseStressCamera(float span);
    void StartPlay(EditorContext& c);
    void StopPlay(EditorContext& c);
    void TogglePause(EditorContext& c);
    Mat4 CameraWorld() const;      // used by GameObject > Align With View
private:
    struct Cam { Vec3 pivot{0, 1, 0}; float yaw = 0, pitch = 20, dist = 10, flySpeed = 6, fov = 60; bool ortho = false; };
    struct DragTarget { u64 id; Mat4 startWorld; Vec3 pos, euler, scale; };
    struct Drag {
        bool active = false; int axis = -1; GizmoTool mode = GizmoTool::Move;
        Vec3 origin, axisDir, startVec; float startT = 0, startMouseY = 0, gizmoLen = 1;
        std::vector<DragTarget> targets;
    };
    Vec3 CamPos() const;
    Vec3 CamForward() const;
    void Navigate(EditorContext& c, bool hovered, bool active, Vec2 vpSize);
    void FocusSelection(EditorContext& c);
    GameObject* Pick(EditorContext& c, Vec2 mouse, Vec2 vp, const Mat4& viewProj, const Ray& ray);
    void BuildOverlayLines(EditorContext& c, std::vector<LineVertex>& lines);
    RenderView::Grid BuildGrid(Vec2 viewportSize) const;
    void Gizmo(EditorContext& c, ImVec2 imgMin, Vec2 vp, const Mat4& viewProj, const Mat4& invVP, bool hovered, bool navigating);
    void BeginDrag(EditorContext& c, int axis, const Ray& ray, Vec2 mouse);
    void UpdateDrag(EditorContext& c, const Ray& ray, Vec2 mouse);
    void EndDrag(EditorContext& c);

    float m_lookSensitivity=0.16f;
    bool m_playerActive = false;
    ScriptSession m_scripts;
    int m_soilBrush=0, m_soilState=2;
    float m_brushRadius=1.f, m_brushAngle=0.f, m_brushWater=.6f;
    Cam m_cam;
    Drag m_drag;
    int m_hoverAxis = -1;
    bool m_wireframe = false, m_grid = true, m_gizmos = true, m_gameTab = false;
    bool m_clickPending = false; Vec2 m_clickStart;
    float m_gizmoPixelLen = 90.0f;
};
} // namespace sz::editor
