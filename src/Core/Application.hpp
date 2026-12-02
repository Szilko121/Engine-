#pragma once

#include "Core/Window.hpp"
#include "Renderer/DX12/DX12TraceScene.hpp"
#include "Renderer/DX12/DX12DDGI.hpp"
#include "Renderer/Visibility/SpatialIndex.hpp"
#include "Renderer/Temporal/ViewHistory.hpp"
#include "Renderer/DX12/DX12Context.hpp"
#include "Renderer/DX12/DX12Mesh.hpp"
#include "Renderer/DX12/DX12Pipeline.hpp"
#include "Renderer/DX12/DX12Shadows.hpp"
#include "Editor/ImGuiLayerDX12.hpp"
#include "Camera/Camera.hpp"
#include "Scene/Scene.hpp"
#include "Scene/FirstPersonCharacter.hpp"
#include "Scene/MaterialAsset.hpp"
// === GTA VI-szintű grafikai motor kiterjesztések ===
#include "Renderer/DX12/OceanRenderer.hpp"
#include "Renderer/DX12/TerrainRenderer.hpp"
#include "Renderer/DX12/PostProcessRenderer.hpp"
#include "Renderer/DX12/VegetationRenderer.hpp"
#include "Renderer/DX12/ParticleRenderer.hpp"
#include "Renderer/DX12/CityRenderer.hpp"
#include "Renderer/DX12/SSAORenderer.hpp"
#include "Renderer/DX12/TAARenderer.hpp"
#include "Renderer/DX12/HillaireAtmosphere.hpp"

#include <memory>
#include <functional>
#include <map>
#include <unordered_map>
#include <string>
#include <chrono>
#include <tuple>
#include <wrl.h>

namespace MyEngine
{

class Application
{
public:
    explicit Application(bool benchmark = false);
    ~Application();
    explicit Application(ID3D12Device* editorDevice);
    void SetGraphicsDemo(bool enabled) {
        m_GraphicsDemo=enabled;
        m_PalmShowcaseMode=false;
        if (enabled) {
            // Use the high dynamic range sky environment for the GTA golden hour.
            m_SkyMode=3;
            m_CloudCoverage=0.44f;
            m_ExposureEV=0.10f;
        }
        m_OceanEnabled=enabled; m_CityEnabled=enabled; m_ParticlesEnabled=enabled;
        m_OceanRenderer.Settings.ShorelineEnabled=false;
        m_OceanRenderer.Settings.WaveAmplitudeScale=1.0f;
        m_OceanRenderer.Settings.SeaLevel=-3.0f;
        m_VegetationEnabled=false; m_TerrainEnabled=false;
    }
    void SetPalmShowcaseMode(bool enabled) {
        if (!enabled) { m_PalmShowcaseMode=false; return; }
        m_GraphicsDemo=false;
        m_PalmShowcaseMode=true;
        m_CloudCoverage=0.46f;
        m_ExposureEV=0.05f;
        m_Headlights=true;
        m_Bloom=true;
        m_MotionBlur=false; // editor preview: avoid smearing unstable surface history
        m_EnableTracing=true;
        // Use the Gerstner-wave coastal ocean behind the seawall and atmospheric particles.
        m_OceanEnabled=true;
        auto& ocean=m_OceanRenderer.Settings;
        ocean.SeaLevel = -1.15f;
        ocean.ShorelineEnabled=true;
        ocean.ShorelineZ=14.1f;
        ocean.WaveAmplitudeScale=.25f;
        m_OceanRenderer.Settings.DeepWaterColor = { 0.012f, 0.045f, 0.085f };
        m_OceanRenderer.Settings.ScatterColor = { 0.03f, 0.14f, 0.17f };
        m_OceanRenderer.Settings.WindSpeed = 3.8f;
        m_OceanRenderer.Settings.FoamCoverage = 0.16f;
        m_OceanRenderer.Settings.ScatterIntensity = 1.3f;
        m_CityEnabled=false;
        m_ParticlesEnabled=true;
        m_ParticleRenderer.Settings.RainEnabled=false;
        m_ParticleRenderer.Settings.SmokeEnabled=false;
        m_ParticleRenderer.Settings.SparkEnabled=false;
        m_VegetationEnabled=false;
        m_TerrainEnabled=false;
        // ContactOcclusion in DisplayScene handles MSAA-aware screen-space AO.
        m_SSAOEnabled=false;
    }
    void SetEditorEnvironment(bool showroom,bool sunsetReference=false) {
        m_SunsetReferenceLighting=sunsetReference;
        // ContactOcclusion consumes the resolved native geometry buffer.
        m_SSAOEnabled=false;
        m_SkyMode = showroom ? 3 : 0;
        m_ExposureEV = sunsetReference ? 0.0f : showroom ? -0.4f : 0.0f;
        m_CloudCoverage = sunsetReference ? 0.53f : showroom ? 0.53f : 0.65f;
    }
    // Dedicated preview context: same PBR pipeline, neutral illumination,
    // no scene-specific atmosphere, temporal effects or expensive scene DXR.
    void SetMaterialPreviewLighting() {
        SetGraphicsDemo(false);
        SetEditorEnvironment(true);
        m_MaterialPreviewLighting=true;
        m_PhysicalCamera=false;
        m_WhiteBalanceKelvin=6500.0f;
        m_ExposureEV=0.0f;
        m_IBLIntensity=1.0f;
        m_IBLRotation=0.0f;
        m_Headlights=false;
        m_Bloom=false;
        m_MotionBlur=false;
        m_viewHistory.clear();
        m_EnableTracing=false;
        m_ShadowsEnabled=false;
    }
    void SetEditorIBL(float intensity,float rotation) { m_IBLIntensity=glm::max(intensity,0.0f); m_IBLRotation=glm::radians(rotation); }
    void SetEditorDDGI(bool enabled,float spacing,float intensity,float hysteresis,bool relocation,bool classification,int rays=128,int debug=0) {
        rays=DX12DDGI::NormalizeRays(rays);
        // Per-view history is validated by DX12DDGI::Update, not by the last camera's settings.
        m_DDGI.settings={enabled,spacing,hysteresis,intensity,relocation,classification,rays,debug};
    }
    const std::string& DDGIStatus() const { return m_DDGI.Status(); }
    void ResetDDGI() { m_DDGI.Reset(); }
    void SetPhysicalCamera(bool enabled,float iso,float aperture,float seconds,float compensation,float kelvin);
    int ResolveEditorMaterial(const std::filesystem::path& path, const MaterialAsset* preview = nullptr);
    struct BMWSlotInfo {
        unsigned parts = 0;
        std::string name;
        std::filesystem::path relativeFile;
    };
    std::vector<BMWSlotInfo> EditorBMWSlots(const std::vector<int>& overrides) const;
    const std::vector<glm::vec3>& BMWPreviewEdges(int part) const { return m_bmwPreviewEdges.at(part); }
    int TemporaryEditorMaterial(const MaterialAsset& material);
    bool CanBatchEditorMaterial(int index) const {
        return index >= 0 && index != m_editorPreviewIndex && m_Materials[index].Opacity >= 1.0f;
    }
    struct RenderCounters {
        std::size_t candidates=0,visible=0,surfaceDraws=0,surfaceTriangles=0,shadowDraws=0,rayInstances=0,cullingNodes=0,cullingTests=0,constantBytes=0,activeLights=0,lightReferences=0,lightGridFullScan=0;
    };
    const RenderCounters& LastRenderCounters()const{return m_renderCounters;}
    void SetExternalGpuProfiler(std::function<UINT(const std::string&)> begin,std::function<void(UINT)> end){
        m_gpuPassBegin=std::move(begin);m_gpuPassEnd=std::move(end);
    }
    Scene& EditorScene() { return m_Scene; }
    const Camera& EditorCamera() const { return m_Camera; }
    void RenderEditorView(ID3D12GraphicsCommandList* command, UINT frame, UINT width, UINT height,
        D3D12_CPU_DESCRIPTOR_HANDLE output, const glm::mat4& viewProjection, glm::vec3 position,
        glm::vec3 forward, float fov, bool orthographic, glm::vec4 editorGrid = glm::vec4(0.0f), UINT viewId = 0);
    void ResizeEditorView(UINT width, UINT height);
    void Run(const std::filesystem::path& capturePath = {});
    // Frame index the capture path grabs. Non-zero values accumulate temporal
    // history first, which is how temporal stability is validated.
    void SetCaptureFrame(UINT frame) { m_CaptureFrame = frame; }
    void StartPlay();
    void OpenNativeTimeOfDay();
    void OpenBMWSunset();
    void OpenBMWDaylight();
    void OpenGTADemo();
    void SaveBMWScene() const;
    void OpenSavedBMWScene(bool daylight = false, const std::filesystem::path& file = {});
    void ApplyTimePreset(int preset);
    void ApplyReferenceLighting();
    void SetGraphicsProfile(int profile) { m_GraphicsProfile = profile; }
    void SetPhysicalAtmosphere(bool enabled) { m_PhysicalAtmosphere=enabled; }
    void SetAtmosphereMedium(float rayleigh,float mie,float ozone,float ground) {
        m_AtmosphereMedium={glm::clamp(rayleigh,0.0f,4.0f),glm::clamp(mie,0.0f,8.0f),glm::clamp(ozone,0.0f,4.0f),glm::clamp(ground,0.0f,0.9f)};
    }
    void SetSunElevationOverride(float degrees) { m_SunElevationOverride=degrees; }
    void SetEditorRenderTime(float seconds) { m_EditorRenderTime = seconds >= 0.0f ? seconds : 0.0f; m_HasEditorRenderTime = true; }
    void SetToneMapping(int mode) { m_ToneMapping = mode >= 0 && mode <= 3 ? mode : 1; }
    // Editor viewport controls (offscreen path only).
    void SetEditorSampleCount(UINT count);
    void SetShadowPassEnabled(bool enabled) { m_ShadowsEnabled = enabled; }
    void SetSunContactShadows(bool enabled) { m_SunContactShadows=enabled; }
    void SetComparisonMode(bool legacyProjection,bool freezeTime){m_LegacySunProjection=legacyProjection;m_ComparisonFreeze=freezeTime;}
    void SetInstancingEnabled(bool enabled){m_EnableInstancing=enabled;}
    void ResetTemporalHistory(){m_viewHistory.clear();m_DDGI.Reset();}
    void SetMotionDebug(bool enabled){m_MotionDebug=enabled;}
    void SetGBufferDebug(int mode){m_GBufferDebug=glm::clamp(mode,0,8);}

    // GTA VI renderer toggles
    void SetOceanEnabled(bool e) { m_OceanEnabled = e; }
    bool IsOceanEnabled() const { return m_OceanEnabled; }
    void SetTerrainEnabled(bool e) { m_TerrainEnabled = e; }
    bool IsTerrainEnabled() const { return m_TerrainEnabled; }
    void SetVegetationEnabled(bool e) { m_VegetationEnabled = e; }
    bool IsVegetationEnabled() const { return m_VegetationEnabled; }
    void SetCityEnabled(bool e) { m_CityEnabled = e; }
    bool IsCityEnabled() const { return m_CityEnabled; }
    void SetParticlesEnabled(bool e) { m_ParticlesEnabled = e; }
    bool IsParticlesEnabled() const { return m_ParticlesEnabled; }
    void SetSSAOEnabled(bool e) { m_SSAOEnabled = e; }
    bool IsSSAOEnabled() const { return m_SSAOEnabled; }
    // Temporal accumulation: sub-pixel projection jitter plus history resolve.
    // Required for stochastic shadows/GI, also removes geometric aliasing.
    void SetTAAEnabled(bool e) {
        if (m_TAAEnabled == e) return;
        m_TAAEnabled = e;
        m_viewHistory.clear();
        // History targets stay allocated: releasing them here could free memory
        // a frame in flight still samples. The next frames overwrite them.
        for (auto& view : m_TAAViews) view.second.RequestReset();
    }
    bool IsTAAEnabled() const { return m_TAAEnabled; }
    void SetHeadlightsEnabled(bool e) { m_Headlights = e; }
    bool IsHeadlightsEnabled() const { return m_Headlights; }

private:
    void Init(ID3D12Device* editorDevice = nullptr);
    bool m_ExternalView = false;
    glm::mat4 m_ExternalViewProjection{1};
    glm::vec4 m_EditorGrid{0.0f};
    void Shutdown();
    void MainLoop();
    void DrawUI(float deltaTime);
    void DrawScene(ID3D12GraphicsCommandList* cmd, UINT viewId = 0);
    void ProcessInput(float dt);
    void StopPlay();
    void SetPlayPaused(bool paused);
    bool m_PlayPaused = false;
    void FrameSelection();
    void NewScene(SceneTemplate type);
    void LoadBMWModel();
    void LoadMaterialAssets();
    struct SurfaceBinding {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        UINT offset = 0, size = 0;
    };
    std::map<std::tuple<std::filesystem::path,int,int,std::string>, SurfaceBinding> m_SurfaceBindings;
    const SurfaceBinding* SurfaceFor(const MaterialAsset& material);
    void DrawMaterialInspector(MaterialAsset& material, std::string& status);
    void DrawMaterialAssignment(const char* label, int& index);

    std::unique_ptr<Window>         m_Window;
    std::unique_ptr<DX12Context>    m_DX12;
    std::unique_ptr<ImGuiLayerDX12> m_ImGui;

    DX12TraceScene m_TraceScene;
    DX12DDGI m_DDGI;
    std::map<UINT,Visibility::SpatialIndex> m_visibilityViews;
    std::map<UINT,std::vector<Visibility::Bounds>> m_visibilityBounds;
    RenderCounters m_renderCounters;
    std::function<UINT(const std::string&)> m_gpuPassBegin;
    std::function<void(UINT)> m_gpuPassEnd;
    bool m_EnableTracing = true, m_Bloom = true, m_MotionBlur = true;
    bool m_EnableInstancing=true;
    bool m_MotionDebug=false;
    int m_GBufferDebug=0;
    bool m_GraphicsDemo = false;
    bool m_PalmShowcaseMode = false;
    struct MotionObject {glm::mat4 model{1};const DX12Mesh* mesh=nullptr;Entity::Mesh geometry=Entity::Mesh::Cube;unsigned hidden=0;};
    struct ViewHistory {
        glm::mat4 previous{1};
        glm::vec3 position{},forward{};
        std::chrono::steady_clock::time_point time{};
        Temporal::ViewStamp stamp{};
        bool valid=false;
        std::uint64_t jitterIndex=0;
        std::unordered_map<std::uint64_t,MotionObject> objects;
        glm::vec4 sunDirection{};
        glm::vec4 sunColor{};
        bool sunShadows=false;
    };
    std::map<UINT,ViewHistory> m_viewHistory;
    DX12Pipeline m_Pipeline;
    DX12Shadows  m_Shadows;
    DX12Mesh     m_CubeMesh;
    DX12Mesh     m_SphereMesh;
    DX12Mesh     m_TimeOfDayFloor;
    DX12Mesh     m_TimeOfDayMaterialPreview;
    struct ModelSection {
        std::array<DX12Mesh, 8> Parts;
        int Material = -1;
        unsigned NormalMap = 0;
        bool Headlight = false;
        bool BodyPaint = false;
    };
    std::vector<ModelSection> m_BMWMaterials;
    std::array<std::vector<glm::vec3>,8> m_bmwPreviewEdges;
    int m_editorPreviewIndex = -1;
    std::vector<MaterialAsset> m_Materials;
    std::vector<std::pair<unsigned, std::string>> m_ImportedBaseMaps;
    int m_SelectedMaterial = -1;
    float m_ExposureEV = 0.0f;
    bool m_MaterialPreviewLighting = false;
    bool m_SunsetReferenceLighting = false;
    bool m_PhysicalCamera = false;
    float m_PhysicalCameraEV = 0;
    float m_WhiteBalanceKelvin = 6500;
    UINT m_FilamentSpecularOffset=0;
    float m_IBLIntensity=1, m_IBLRotation=0;
    bool m_LegacyPBR=false;
    bool m_PhysicalAtmosphere=true;
    glm::vec4 m_AtmosphereMedium{1,1,1,0.18f};
    float m_SunElevationOverride=-999.0f;
    int m_ToneMapping=1; // Legacy=0, AgX Neutral=1, Punchy=2, Golden=3
    float m_CloudCoverage = 0.65f;
    float m_FrameRate = 0;
    float m_RenderTime = 0.0f;
    float m_EditorRenderTime = 0.0f;
    bool m_HasEditorRenderTime = false;
    int m_GraphicsProfile = 1;
    int m_TimePreset = 3;
    bool m_AnimateSun = false;
    float m_SolarPhase = 0;
    float m_SolarAzimuth = 0;
    bool m_ShadowsEnabled = true;
    bool m_LegacySunProjection=false,m_ComparisonFreeze=false;
    bool m_SunContactShadows=false; // experimental opaque DXR contact pass; CSM remains active
    bool m_Headlights = true;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_MaterialTexels;
    bool m_HornbeamHD = false;
    bool m_HornbeamBaked = false;
    UINT m_HornbeamResolution = 0;
    UINT m_HornbeamMapStrideBytes = 0;
    UINT m_HornbeamSurfaceOffset = 0;
    UINT m_PineSurfaceOffset = 0;
    UINT m_ForestGroundOffset = 0;
    UINT m_AlbedoLayerCount = 0;
    UINT m_MaterialDetailOffset = 0;
    UINT m_MaterialNormalOffset = 0;
    UINT m_AsphaltDetailOffset = 0;
    UINT m_SunsetSkyOffset = 0;
    UINT m_DaylightSkyOffset = 0;
    int m_SkyMode = 0;
    D3D12_RECT   m_SceneRect{};
    struct ConstantPage {
        Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
        UINT8* mapped = nullptr;
    };
    std::map<UINT,std::array<std::vector<ConstantPage>,DX12Context::FrameCount>> m_viewConstants;
    std::map<UINT,std::array<ConstantPage,DX12Context::FrameCount>> m_lightUploads;
    // GPU-only LUT storage is ordered by the graphics queue, not CPU frame slots.
    // Sky, IBL, DDGI and water use one authoritative LUT per view.
    std::map<UINT,DX12Pipeline::AtmosphereFrame> m_atmosphereFrames;

    Camera m_Camera;
    Camera m_EditorCamera;
    FirstPersonCharacter m_Player;
    bool m_PlayHadFocus = false;
    bool m_JumpHeld = false;
    Scene  m_Scene;

    enum class CameraGesture { None, Fly, Pan, OrthoPan, Orbit, Zoom };
    CameraGesture m_CameraGesture = CameraGesture::None;
    double m_LastMouseX = 0.0;
    double m_LastMouseY = 0.0;
    bool m_SceneHovered = false;
    int m_SelectedCarPart = -1;
    int  m_SelectedEntity = -1;
    bool m_Running = true;
    UINT m_CaptureFrame = 0;
    // Camera yaw per frame for capture-based ghosting tests (degrees, 0 = off).
    float m_CaptureOrbitStep = 0.0f;
    float m_CaptureOrbitYaw = 0.0f;
    float m_CapturePitchStep = 0.0f;
    float m_CapturePitch = 0.0f;
    bool m_ShowDemoWindow = false;
    bool m_PlayMode = false;
    bool m_Benchmark = false;

    // === GTA VI-szintű kiterjesztett renderelők ===
    OceanRenderer       m_OceanRenderer;
    TerrainRenderer     m_TerrainRenderer;
    PostProcessRenderer m_PostProcessRenderer;
    VegetationRenderer  m_VegetationRenderer;
    ParticleRenderer    m_ParticleRenderer;
    CityRenderer        m_CityRenderer;
    SSAORenderer        m_SSAORenderer;
    // One accumulated history per view: the main camera and every editor
    // preview must never share descriptors or resolved colour.
    std::map<UINT, TAARenderer> m_TAAViews;

    // Hillaire atmospheric scattering (F0)
    std::unique_ptr<HillaireAtmosphere> m_Hillaire;

    // Bekapcsolt funkciók
    bool m_TAAEnabled       = true;
    bool m_OceanEnabled     = true;
    bool m_TerrainEnabled   = true;
    bool m_VegetationEnabled= true;
    bool m_PostProcessEnabled= true;
    bool m_ParticlesEnabled = true;
    bool m_CityEnabled      = true;
    bool m_SSAOEnabled      = false;
    float m_TotalTime       = 0.0f;
    std::chrono::steady_clock::time_point m_LastEditorTick{};

    // GTA VI renderelőknek nap adatok (DrawScene-ből töltjük ki)
    glm::vec3 m_SceneSunDir   = { 0.0f, -1.0f, 0.0f };
    glm::vec3 m_SceneSunColor = { 1.0f,  0.9f, 0.8f };
};

} // namespace MyEngine
