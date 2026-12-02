#pragma once
#include "SzRHI/Device.h"
#include "SzShader/ShaderCompiler.h"
#include "SzScene/Scene.h"
#include <unordered_map>
#include <array>
#include <memory>
#include <chrono>
#include <string>

namespace MyEngine { class FirstPersonCharacter; class Application; class DX12Mesh; struct DX12MeshData; struct MaterialAsset; }
namespace sz {
struct LineVertex { float x, y, z; u32 color; };   // color: R8G8B8A8, r in the low byte
inline u32 PackColor(float r, float g, float b, float a = 1.0f) {
    auto c = [](float v) { return (u32)(Clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return c(r) | (c(g) << 8) | (c(b) << 16) | (c(a) << 24);
}

struct ViewTarget {
    u32 id = 0;
    std::unique_ptr<rhi::Texture> color;   // R8G8B8A8_UNORM, left in PIXEL_SHADER_RESOURCE after Render()
    std::unique_ptr<rhi::Texture> depth;   // D32_FLOAT
    bool rendered = false;
};

// Editor-only override; the scene camera remains authoritative when disabled.
struct DDGIPreviewSettings {
    bool overrideCamera=false, enabled=true, relocation=true, classification=true;
    float spacing=2.0f, intensity=1.0f, hysteresis=.95f;
    int rays=128, debug=0;
};
struct RenderView {
    DDGIPreviewSettings ddgi;
    Mat4 view = Mat4::Identity(), proj = Mat4::Identity();
    Vec3 cameraPos{};
    bool wireframe = false;
    bool physicalAtmosphere = true;
    float atmosphereRayleigh=1.0f, atmosphereMie=1.0f, atmosphereOzone=1.0f, atmosphereGround=0.18f;
    float sunElevationOverride = -999.0f;
    float renderTime = 0.0f;
    int toneMapping = 1;                                // 0=Legacy, 1=AgX Neutral, 2=Punchy, 3=Golden
    int msaa = 4;                                       // native viewport MSAA (1/2/4/8)
    bool shadows = true;
    bool sunContactShadows=false;
    bool taaEnabled=true;
    bool legacySunProjection=false, comparisonFreeze=false;
    bool motionDebug=false;
    int gBufferDebug=0;
    bool instancing = true;                                // native shadow cascade pass
    const std::vector<u64>* selected = nullptr;          // object ids drawn with a highlight overlay
    const std::vector<LineVertex>* lines = nullptr;      // editor gizmos; the native pipeline depth-tests the grid
    struct Grid { float centerX = 0, centerZ = 0, spacing = 1; bool enabled = false; } grid;
};
struct RenderStats { u64 drawCalls=0, triangles=0, objects=0, visible=0, candidates=0, shadowDraws=0, rayInstances=0, cullingNodes=0, cullingTests=0, constantBytes=0, activeLights=0, lightReferences=0, lightGridFullScan=0; };

// F0/F1 renderer: forward Lambert + debug lines into an offscreen target. Replaced by the render graph in F3.
class SceneRenderer {
public:
    static constexpr float kClear[4] = {0.19f, 0.20f, 0.22f, 1.0f};
    SceneRenderer(rhi::Device& device, ShaderCompiler& compiler, const fs::path& shaderDir);   // throws RhiError if shaders fail
    ~SceneRenderer();
    // Targets are keyed by view id; recreated (old one released through the deferred queue) when the size changes.
    ViewTarget& AcquireTarget(u32 viewId, UINT width, UINT height);
    void Render(const Scene& scene, const RenderView& view, ViewTarget& target);   // records into Device::Cmd()
    void SetProjectRoot(const fs::path& root) { m_projectRoot = root; m_bmwSlots.clear(); m_projectMaterials.clear(); m_projectMeshes.clear(); }
    struct BMWSlot { unsigned parts; std::string name, path; int material; bool bodyPaint = false; };
    const std::vector<BMWSlot>& BMWSlots();
    // Resolve exactly the same slot paths for the renderer and the Inspector.
    std::vector<BMWSlot> BMWSlotsFor(const std::string& sceneName, const std::string& paintOverride = {});
    static std::vector<BMWSlot> ApplyBMWPaintOverride(std::vector<BMWSlot> slots, const std::string& sceneName, const std::string& paintOverride);
    void ReloadBMWMaterial(const std::string& path);
    const std::vector<Vec3>& BMWPreview(int part) const { return m_bmwPreview.at(part); }
    const std::vector<Vec3>& MeshPreview(const MeshFilter& mesh) const;
    bool PickExternalMesh(const MeshFilter& mesh, const Ray& localRay, float& distance) const;
    void SetMaterialPreview(const std::string& assetPath, const MyEngine::MaterialAsset& material);
    ViewTarget& RenderMaterialSphere(const MyEngine::MaterialAsset& material,float yaw,float pitch);
    void ClearMaterialPreview() { m_previewMaterialPath.clear(); m_previewMaterial.reset(); m_hasMaterialPreview = false; }
    void ConfigurePlayer(const CharacterController* controller);
    void SpawnPlayer(const Scene& scene, Vec3 feet,const CharacterController* controller);
    std::optional<float> m_plowHeading;
    void WorkPlow(const Scene& scene, const AgriculturalPlowComponent& plow, Vec3 previous);
    Vec3 MovePlayer(Vec3 direction, bool sprint, bool jump, float dt);
    void PopulateBMW(Scene& scene);
    void PopulateBMWPalmShowcase(Scene& scene);
    void PopulateGTADemo(Scene& scene);
    void ResetTemporalHistory();
    MyEngine::Application* NativeApp() { return m_native.get(); }
    std::string DDGIStatus() const;
    void ResetDDGI();
    const RenderStats& Stats() const { return m_stats; }
private:
    struct GpuMesh {
        std::unique_ptr<rhi::Buffer> vb, ib;
        D3D12_VERTEX_BUFFER_VIEW vbv{}; D3D12_INDEX_BUFFER_VIEW ibv{};
        UINT indexCount = 0;
    };
    GpuMesh& GetMesh(BuiltinMesh type);
    rhi::Device& m_dev;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSig;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_psoSolid, m_psoWire, m_psoOutline, m_psoLines;
    GpuMesh m_meshes[(int)BuiltinMesh::Count];
    std::unordered_map<u32, ViewTarget> m_targets;
    RenderStats m_stats;
    std::unique_ptr<MyEngine::Application> m_materialSphereNative;
    std::unique_ptr<MyEngine::Application> m_native;
    std::shared_ptr<MyEngine::FirstPersonCharacter> m_player;
    fs::path m_projectRoot;
    struct CachedMaterial {
        int index = -1;
        fs::file_time_type stamp{};
        std::chrono::steady_clock::time_point nextCheck{};
    };
    std::unordered_map<std::string,CachedMaterial> m_projectMaterials;
    std::string m_previewMaterialPath;
    std::shared_ptr<MyEngine::MaterialAsset> m_previewMaterial;
    bool m_hasMaterialPreview = false;
    std::unordered_map<std::wstring,std::unique_ptr<MyEngine::DX12Mesh>> m_externalMeshes;
    std::unordered_map<std::string,const MyEngine::DX12Mesh*> m_projectMeshes;
    std::unordered_map<const MyEngine::DX12Mesh*,std::shared_ptr<MyEngine::DX12MeshData>> m_batchSources;
    struct BatchPart { const MyEngine::DX12Mesh* mesh; Mat4 local; int material; };
    struct VehicleMaterialMeshes {
        int material;
        std::shared_ptr<MyEngine::DX12Mesh> full, medium, distant;
    };
    struct VehicleBatch {
        std::vector<BatchPart> parts;
        std::vector<VehicleMaterialMeshes> meshes;
    };
    VehicleBatch m_vehicleBatch;
    std::unordered_map<u32,std::unordered_map<u64,int>> m_vehicleLodLevels;
    std::unordered_map<std::wstring,std::vector<Vec3>> m_externalPreviews;
    struct PickMesh { AABB bounds; std::vector<Vec3> triangles; };
    std::unordered_map<std::wstring,PickMesh> m_pickMeshes;
    int m_nativeMsaa = 4;
    std::vector<int> m_paintSlots;
    std::vector<BMWSlot> m_bmwSlots;
    std::array<std::vector<Vec3>,8> m_bmwPreview;
    std::array<std::unique_ptr<MyEngine::DX12Mesh>,static_cast<size_t>(BuiltinMesh::Count)> m_nativePrimitives;
    const MyEngine::DX12Mesh* NativePrimitive(BuiltinMesh mesh);
    void RenderNative(const Scene& scene, const RenderView& view, ViewTarget& target);
    void PrepareNativeBMW();
};
} // namespace sz
