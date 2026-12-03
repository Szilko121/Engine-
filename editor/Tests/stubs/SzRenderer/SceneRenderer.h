#pragma once
// Linux stand-in for the real renderer header (declares only what EditorContext needs).
#include "SzScene/Scene.h"
#include "SzRenderer/DDGIPreviewSettings.h"
namespace sz {
namespace rhi { class Device; }
struct LineVertex { float x, y, z; u32 color; };
struct ViewTarget {};
struct RenderView {
    Mat4 view = Mat4::Identity(), proj = Mat4::Identity();
    Vec3 cameraPos{};
    bool wireframe = false;
    const std::vector<u64>* selected = nullptr;
    const std::vector<LineVertex>* lines = nullptr;
};
class SceneRenderer;
}
