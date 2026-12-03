#pragma once
#include "SzPlatform/Window.h"
#include "SzRHI/SwapChain.h"
#include "SzShader/ShaderCompiler.h"
#include "SzRenderer/SceneRenderer.h"
#include "SzEditor/ImGuiLayer.h"
#include "SzEditor/EditorContext.h"

namespace sz::editor {
class SceneViewPanel; class ProjectPanel; class HierarchyPanel;

struct EditorOptions {
    DDGIPreviewSettings ddgi;
    bool openBMW = false, openGTADemo = false, openPalmShowcase = false, startPlaying = false;
    fs::path capturePath;
    fs::path startupScene;
    fs::path exportWindowsDirectory;
    bool captureViewport=false;
    int captureSequence=0;
    bool asyncCapture=false;
    std::string previewMaterial;
    int renderWidth=0,renderHeight=0;
    fs::path projectPath;           // --project <dir|file.szproj>
    bool debugLayer = false, gpuValidation = false, vsync = true, vsyncExplicit = false;
    int maxFrames = -1;             // --frames N: exit after N frames (smoke test)
    int warmupFrames=0,stressObjects=0,stressLights=0;
    fs::path frameStatsFile;
    bool frameStats = false;        // --frame-stats: per-frame timing CSV + summary in the log
    int atmosphereMode = -1;     // --atmosphere physical|legacy
    float sunElevationOverride = -999.0f;
    float sunSweepStart = -999.0f, sunSweepEnd = -999.0f; // capture-only deterministic lighting test
    bool sunTransformSweep = false;
    bool animateSun = false;
    float sunCycleMinutes = 12.0f;
    float renderTimeOffset = 0.0f;
    bool paintCloseup=false; // diagnostic camera only
    bool redSunTest=false; // capture-only; never saved to scene
    int toneMapping = -1;          // --tonemap legacy|agx|punchy|golden; -1 uses preference
    int msaa = 4;                   // --msaa N: native viewport sample count (1/2/4/8)
    bool msaaExplicit = false;
    bool shadows = true;            // --no-shadows: skip the native shadow cascades
    bool shadowsExplicit = false;
    bool sunContactShadows=false;
    bool taaEnabled=true;
    bool legacySunProjection=false, comparisonFreeze=false;
    bool motionDebug=false;
    int gBufferDebug=0;
    bool instancing = true;
    std::string shaderModel;        // --sm 6_0 ...
};

class EditorApp {
public:
    int Run(const EditorOptions& options);
private:
    void Initialize(const EditorOptions& o);
    void Shutdown();
    void Frame(const fs::path& capture = {});
    fs::path m_runtimeCache;
    bool m_playerBuild = false;
    void ExportWindows(bool launch);
    bool ExportWindowsTo(const fs::path& parent, bool launch);
    bool m_captureFailed = false;
    bool m_captureViewport = false;
    bool m_asyncCapture=false;
    struct PendingCapture {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        fs::path path;
    };
    PendingCapture m_pendingCaptures[rhi::kFramesInFlight];
    void WriteCapture(const PendingCapture& capture);
    void FlushCaptures();
    bool m_automationRun = false;
    bool m_forceSunAnimation = false;
    double m_sunAnimationSeconds = 0.0;
    std::chrono::steady_clock::time_point m_lastSunAnimationTick{};
    double m_environmentAnimationSeconds = 0.0;
    double m_environmentTimeOffset = 0.0;
    std::chrono::steady_clock::time_point m_lastEnvironmentAnimationTick{};
    void BuildUi();
    void AddUiTiming(const char* name, double ms);
    void RecordFrameStats(double frameMs, double uiMs, double recordMs, double presentMs, double gpuMs);
    void ReportFrameStats();
    // UI pieces
    void MainMenu();
    void Toolbar();
    void StatusBar();
    void Modals();
    void Shortcuts();
    void BuildDefaultLayout(ImGuiID dockspace);
    // actions
    void Defer(std::function<void()> fn) { m_deferred.push_back(std::move(fn)); }
    void Guard(std::function<void()> action);              // runs `action` after the "unsaved changes" question
    void NewScene();
    bool OpenSceneFile(const fs::path& absPath);
    bool SaveScene();
    bool SaveSceneAs();
    bool OpenProject(const fs::path& dirOrFile);
    bool CreateNewProject(const fs::path& parent, const std::string& name);
    void ImportViaDialog();
    void CreateAsset(bool scene);
    void DoUndo();
    void DoRedo();
    // layouts / prefs
    fs::path LayoutsDir() const;
    std::vector<std::string> ListLayouts() const;
    void SaveLayoutAs(const std::string& name);
    void LoadPrefs();
    void SavePrefs() const;
    void TryRecoverySave();
    void UpdateWindowTitle();

    // Order matters: the device is destroyed last.
    Window m_window;
    std::unique_ptr<rhi::Device> m_device;
    std::unique_ptr<rhi::SwapChain> m_swap;
    ShaderCompiler m_compiler;
    std::unique_ptr<SceneRenderer> m_renderer;
    ImGuiLayer m_imgui;
    EditorContext m_ctx;
    std::vector<std::unique_ptr<Panel>> m_panels;
    SceneViewPanel* m_sceneView = nullptr;
    ProjectPanel* m_projectPanel = nullptr;
    HierarchyPanel* m_hierarchyPanel = nullptr;

    std::vector<std::function<void()>> m_deferred;
    std::function<void()> m_pendingAction;
    bool m_collectFrameStats = false;
    int m_warmupFrames=0;
    u64 m_benchmarkFrames=0;
    fs::path m_frameStatsFile;
    struct PassSample {size_t frame;std::string name;double ms;};
    std::vector<PassSample> m_passSamples;
    std::vector<RenderStats> m_renderSamples;
    std::vector<float> m_statFrameMs, m_statUiMs, m_statRecordMs, m_statPresentMs, m_statGpuMs;
    std::vector<std::pair<std::string, double>> m_panelMs;   // accumulated OnGui time per panel (frame stats)
    std::chrono::steady_clock::time_point m_lastFrameStart{};
    bool m_vsync = true, m_resetLayout = false, m_hasSavedLayout = false, m_initialized = false;
    bool m_openUnsaved = false, m_openAbout = false, m_openDebugInfo = false, m_openNewProject = false, m_openSaveLayout = false;
    std::string m_pendingLayoutLoad, m_lastProjectPath;
    char m_newProjectName[128] = "My Project", m_newProjectDir[512] = {}, m_layoutName[64] = "My Layout";
    std::string m_lastTitle, m_lastStatus; u64 m_statusRevision = 0;
    std::string m_shaderModelInUse; std::string m_logFile;
};
} // namespace sz::editor
