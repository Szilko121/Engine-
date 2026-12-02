#pragma once
#include "SzScene/SceneCommands.h"
#include "SzAssets/AssetDatabase.h"
#include "SzAssets/Project.h"
#include "SzRenderer/SceneRenderer.h"
#include "SzPlatform/WinInclude.h"
#include <algorithm>
#include <chrono>

namespace sz::editor {
struct Selection {
    std::vector<u64> ids;
    u64 active = 0;                                   // last selected (shown in the Inspector, gizmo pivot)
    bool Contains(u64 id) const { return std::find(ids.begin(), ids.end(), id) != ids.end(); }
    void Clear() { ids.clear(); active = 0; }
    void Set(u64 id) { ids.assign(1, id); active = id; }
    void Add(u64 id) { if (!Contains(id)) ids.push_back(id); active = id; }
    void Toggle(u64 id) {
        auto it = std::find(ids.begin(), ids.end(), id);
        if (it != ids.end()) { ids.erase(it); active = ids.empty() ? 0 : ids.back(); } else Add(id);
    }
    void Prune(const Scene& s) {                       // after undo/redo/delete objects may be gone
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](u64 i) { return !s.Find(i); }), ids.end());
        if (!active || !s.Find(active)) active = ids.empty() ? 0 : ids.back();
    }
};

enum class GizmoTool { View, Move, Rotate, Scale };
struct Rect2 { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool Contains(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; } };

struct ViewRequest {                                   // a panel asks for a scene render this frame
    ViewTarget* target = nullptr;
    const Scene* scene = nullptr;                       // null means the active scene
    RenderView view;
    std::vector<LineVertex> lines;
    bool useSelection = true;
    bool gameView = false;                              // counts only completed game-camera renders for its FPS meter
};

enum class PlayState { Stopped, Playing, Paused };

// Shared editor state. Panels read/modify it; scene edits must go through the undo stack.
struct EditorContext {
    rhi::Device* device = nullptr;
    SceneRenderer* renderer = nullptr;
    HWND hwnd = nullptr;

    ComponentRegistry registry;
    std::unique_ptr<Scene> scene;
    UndoStack undo;
    Selection selection;

    bool hasProject = false;
    ProjectInfo project;
    AssetDatabase assets;
    int renderWidth=0,renderHeight=0;
    bool physicalAtmosphere = true;
    float atmosphereRayleigh=1.0f, atmosphereMie=1.0f, atmosphereOzone=1.0f, atmosphereGround=0.18f;
    float sunElevationOverride = -999.0f;
    bool animateSun = false;
    bool animateClouds = false;
    float sunCycleMinutes = 12.0f;
    int toneMapping = 1;
    DDGIPreviewSettings ddgi;
    int nativeMsaa = 4;                                // native viewport MSAA (1, 2, 4 or 8)
    bool nativeShadows = true;
    bool sunContactShadows=false;
    bool taaEnabled=true;
    bool legacySunProjection=false, comparisonFreeze=false;
    bool nativeMotionDebug=false;
    int nativeGBufferDebug=0;
    bool nativeInstancing = true;                         // native shadow cascade pass
    fs::path scenePath;                                // empty: untitled
    std::string currentFolder = "Assets";              // Project panel folder
    std::string selectedAssetPath;                     // Project selection shown in the Inspector
    ViewTarget* scenePreviewTarget = nullptr;           // last rendered Scene view, used by the active scene asset thumbnail

    Scene* runtimeScene = nullptr;
    bool standaloneGame = false;
    u64 playingCamera = 0;
    u64 playingCharacter = 0;
    PlayState playState = PlayState::Stopped;
    Vec3 gameCameraPosition{};
    float gameCameraYaw = 0.0f, gameCameraPitch = 0.0f;
    float gameCameraFov = 60.0f, gameCameraNear = 0.05f, gameCameraFar = 3000.0f;
    float gameCameraOrthoSize = 5.0f;
    bool gameCameraOrthographic = false;
    double gameFps = 0.0;
    u32 gameFpsWindowFrames = 0;
    std::chrono::steady_clock::time_point gameFpsWindowStart{};

    void ResetGameFps() {
        gameFps = 0.0;
        gameFpsWindowFrames = 0;
        gameFpsWindowStart = {};
    }
    void RecordGameFrame() {
        const auto now = std::chrono::steady_clock::now();
        if (gameFpsWindowFrames == 0) gameFpsWindowStart = now;
        ++gameFpsWindowFrames;
        const double elapsed = std::chrono::duration<double>(now - gameFpsWindowStart).count();
        if (elapsed >= 0.5) {
            gameFps = static_cast<double>(gameFpsWindowFrames) / elapsed;
            gameFpsWindowFrames = 0;
            gameFpsWindowStart = now;
        }
    }

    Json objectClipboard; bool hasObjectClipboard = false;
    Json componentClipboard; bool hasComponentClipboard = false;

    GizmoTool tool = GizmoTool::Move;
    bool localSpace = false, snapEnabled = false;
    bool focusSelectionRequested = false;              // Hierarchy double-click / F key -> Scene view frames the selection
    std::vector<ViewRequest> viewRequests;
    Rect2 projectPanelRect;                            // for Explorer drag&drop targeting
    std::function<void(const std::string& assetPath)> requestOpenScene;   // set by the app (handles unsaved changes)

    GameObject* Active() const { return selection.active ? scene->Find(selection.active) : nullptr; }
};

class Panel {
public:
    explicit Panel(const char* title) : m_title(title) {}
    virtual ~Panel() = default;
    virtual void OnGui(EditorContext& ctx) = 0;
    const char* Title() const { return m_title; }
    bool open = true;
protected:
    const char* m_title;
};
} // namespace sz::editor
