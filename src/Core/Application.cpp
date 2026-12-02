#include "Renderer/DX12/PhysicalLighting.hpp"
#include "Renderer/Lighting/TileLights.hpp"
#include "Renderer/Lighting/LightAlias.hpp"
#include "Renderer/Graph/KepkockaGraf.hpp"
#include "Renderer/Geometry/PaintNormals.hpp"
#include "Core/PackagedPath.hpp"
#include "Core/Application.hpp"
#include "Editor/Icons.h"
#include "Scene/TextureImage.hpp"
#include <imgui.h>
#include <imgui_internal.h>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <chrono>
#include <cstring>
#include <cmath>
#include <algorithm>

namespace MyEngine
{

namespace
{
constexpr UINT ConstantPageBytes = 512 * 1024;

// Halton (2,3) sub-pixel offsets. Accumulating them over the history turns the
// fixed sample grid into a progressive supersample; the sequence length keeps
// the pattern short enough that stale samples never stay visible.
constexpr std::uint32_t TemporalJitterSamples = 16;
float RadicalInverse(std::uint32_t index, std::uint32_t base)
{
    float result = 0.0f, fraction = 1.0f;
    while (index) {
        fraction /= static_cast<float>(base);
        result += fraction * static_cast<float>(index % base);
        index /= base;
    }
    return result;
}
glm::vec2 TemporalJitter(std::uint64_t frame)
{
    const auto index = static_cast<std::uint32_t>(frame % TemporalJitterSamples) + 1u;
    return {RadicalInverse(index, 2u) - 0.5f, RadicalInverse(index, 3u) - 0.5f};
}
// Shifts the clip-space position by a constant NDC offset (jitter * 2 / pixels):
// adding the offset to rows 0 and 1, scaled by row 3, offsets x/w and y/w.
glm::mat4 JitterProjection(glm::mat4 projection, const glm::vec2& offsetNdc)
{
    for (int column = 0; column < 4; ++column) {
        projection[column][0] += offsetNdc.x * projection[column][3];
        projection[column][1] += offsetNdc.y * projection[column][3];
    }
    return projection;
}

struct RenderBounds {
    glm::vec3 min{1e30f}, max{-1e30f};
    bool alwaysVisible = false;
};

Visibility::Frustum ExtractFrustum(const glm::mat4& clipFromWorld)
{
    const glm::mat4 r=glm::transpose(clipFromWorld);
    const glm::vec4 p[]={r[3]+r[0],r[3]-r[0],r[3]+r[1],r[3]-r[1],r[2],r[3]-r[2]};
    Visibility::Frustum f{};
    for(unsigned i=0;i<6;++i)f[i]={p[i].x,p[i].y,p[i].z,p[i].w};
    return f;
}

// Rounded trim is appended in model space so each instance casts and receives shadows.
void AddRoundedTrim(std::vector<DX12Vertex>& vertices, std::vector<uint32_t>& indices,
    glm::vec3 center, glm::vec3 radii, float bumperSweep = 0.0f)
{
    const auto first = static_cast<uint32_t>(vertices.size());
    constexpr unsigned rings = 20, segments = 64;
    for (unsigned i = 0; i <= rings; ++i) {
        const float latitude = 3.14159265f * i / rings;
        for (unsigned j = 0; j <= segments; ++j) {
            const float longitude = 6.2831853f * j / segments;
            const glm::vec3 direction{std::sin(latitude)*std::cos(longitude),std::cos(latitude),
                std::sin(latitude)*std::sin(longitude)};
            auto pos = radii * direction;
            auto normal = direction / radii;
            pos.z += bumperSweep * std::pow(direction.x, 4.0f);
            normal.x -= normal.z * 4.0f * bumperSweep * direction.x * direction.x * direction.x / radii.x;
            vertices.push_back({center + pos,glm::normalize(normal),{float(j)/segments,float(i)/rings}});
            if (i == rings || j == segments) continue;
            const unsigned a = first + i*(segments+1) + j, b = a+segments+1;
            indices.insert(indices.end(),{a,a+1,b,b,a+1,b+1});
        }
    }
}

constexpr const char* CarParts[] = {"Body", "Windows", "Lights", "Interior",
    "Front left wheel", "Front right wheel", "Rear left wheel", "Rear right wheel"};

struct ShadowConstants
{
    glm::mat4 LightViewProj;
    glm::mat4 Model;
};
}

Application::Application(bool benchmark) : m_Benchmark(benchmark) { Init(); }
Application::Application(ID3D12Device* editorDevice) : m_ExternalView(true) { Init(editorDevice); }
Application::~Application() { Shutdown(); }

void Application::Init(ID3D12Device* editorDevice)
{
    m_LegacyPBR=GetEnvironmentVariableW(L"SZENGINE_LEGACY_PBR",nullptr,0)>0;
    wchar_t captureAngle[16]{};
    if(GetEnvironmentVariableW(L"SZENGINE_CAPTURE_ORBIT",captureAngle,16)>0)
        m_CaptureOrbitStep=glm::radians(static_cast<float>(std::wcstod(captureAngle,nullptr)));
    if(GetEnvironmentVariableW(L"SZENGINE_CAPTURE_PITCH",captureAngle,16)>0)
        m_CapturePitchStep=glm::radians(static_cast<float>(std::wcstod(captureAngle,nullptr)));
    std::cout << "========================================\n";
    std::cout << "  SzEngine Next - DirectX 12\n";
    std::cout << "========================================\n";

    m_DX12 = std::make_unique<DX12Context>();
    if (editorDevice) {
        if (!m_DX12->InitOffscreen(editorDevice)) throw std::runtime_error("Offscreen DX12 initialization failed.");
    } else {
        WindowProps props;
        props.Title = "SzEngine Next - DirectX 12";
        props.Width = m_Benchmark ? 1920 : 1600;
        props.Height = m_Benchmark ? 1080 : 900;
        m_Window = std::make_unique<Window>(props);
        if (!m_DX12->Init(*m_Window)) throw std::runtime_error("DX12 init failed");
    }
    if (m_Benchmark && !m_DX12->EnableGpuTiming())
        throw std::runtime_error("Could not initialize GPU timing");

    if (!m_Pipeline.Create(m_DX12->GetDevice(), m_DX12->GetSceneSampleCount()))
        throw std::runtime_error("Pipeline failed");
    if (!m_Shadows.Create(m_DX12->GetDevice()))
        throw std::runtime_error("Shadows failed");

    // Validation hooks. SZENGINE_MSAA=<n> forces the scene sample count and
    // SZENGINE_TAA=0 disables temporal accumulation, so captures can be compared
    // against the previous anti-aliasing path without a rebuild.
    const auto readEnv = [](const wchar_t* name) -> UINT {
        wchar_t buffer[16]{};
        if (!GetEnvironmentVariableW(name, buffer, 16)) return UINT_MAX;
        return static_cast<UINT>(std::wcstoul(buffer, nullptr, 10));
    };
    const UINT forcedSamples = readEnv(L"SZENGINE_MSAA");
    if (forcedSamples != UINT_MAX) SetEditorSampleCount(forcedSamples);
    const UINT forcedTAA = readEnv(L"SZENGINE_TAA");
    if (forcedTAA != UINT_MAX) SetTAAEnabled(forcedTAA != 0);

    m_CubeMesh = CreateCubeMeshDX12(m_DX12->GetDevice(), nullptr);
    m_SphereMesh = CreateSphereMeshDX12(m_DX12->GetDevice());

    auto createCB = [&](UINT size, ComPtr<ID3D12Resource>& out, UINT8** mapped)
    {
        D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = size;
        rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(m_DX12->GetDevice()->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&out))))
            throw std::runtime_error("Constant buffer creation failed");
        void* data = nullptr;
        const D3D12_RANGE readRange{0, 0};
        if (FAILED(out->Map(0, &readRange, &data)))
            throw std::runtime_error("Constant buffer mapping failed");
        *mapped = static_cast<UINT8*>(data);
    };


    constexpr UINT AsphaltLayerBytes = 256 * 256 * sizeof(uint32_t);
    constexpr UINT SurfaceMapBytes = 6 * AsphaltLayerBytes;
    constexpr UINT AlbedoLayerBytes = 128 * 128 * sizeof(uint32_t);
    std::vector<uint32_t> texels(SurfaceMapBytes / sizeof(uint32_t), 0xff727272);
    const std::filesystem::path assets = MyEngine::PackagedPath(L"SzData/Renderer/BMWSunset", MYENGINE_BMW_ASSETS);
    const char* surfaceMaps[] = {"WetAsphalt.bgra", "AsphaltAlbedo.bgra", "AsphaltNormal.bgra", "AsphaltRoughness.bgra",
        "Tire-tread-normal.bgra", "Tire-side-normal.bgra"};
    for (size_t layer = 0; layer < std::size(surfaceMaps); ++layer) {
        auto* destination = texels.data() + layer * (AsphaltLayerBytes / sizeof(uint32_t));
        const uint32_t fallback = layer == 2 || layer >= 4 ? 0xff8080ff : layer == 3 ? 0xffbdbdbd : 0xff727272;
        std::fill_n(destination, AsphaltLayerBytes / sizeof(uint32_t), fallback);
        std::ifstream texture(assets / surfaceMaps[layer], std::ios::binary | std::ios::ate);
        if (texture && texture.tellg() == AsphaltLayerBytes) {
            texture.seekg(0);
            texture.read(reinterpret_cast<char*>(destination), AsphaltLayerBytes);
        }
    }
    std::ifstream albedo(assets / "MaterialAlbedo.bgra", std::ios::binary | std::ios::ate);
    const auto albedoBytes = albedo ? static_cast<std::streamoff>(albedo.tellg()) : 0;
    if (albedoBytes > 0 && albedoBytes <= 1024 * AlbedoLayerBytes && albedoBytes % AlbedoLayerBytes == 0) {
        texels.resize((SurfaceMapBytes + static_cast<size_t>(albedoBytes)) / sizeof(uint32_t));
        albedo.seekg(0);
        albedo.read(reinterpret_cast<char*>(texels.data()) + SurfaceMapBytes, albedoBytes);
        if (albedo) m_AlbedoLayerCount = static_cast<UINT>(albedoBytes / AlbedoLayerBytes);
    }
    constexpr size_t DaylightBytes = 11184640 + 27 * sizeof(float);
    std::ifstream daylight(assets / "DaylightSky.rgbe", std::ios::binary | std::ios::ate);
    if (daylight && daylight.tellg() == static_cast<std::streamoff>(DaylightBytes)) {
        const size_t previousWords = texels.size();
        texels.resize(previousWords + DaylightBytes / sizeof(uint32_t));
        daylight.seekg(0);
        daylight.read(reinterpret_cast<char*>(texels.data() + previousWords), DaylightBytes);
        if (daylight) m_DaylightSkyOffset = static_cast<UINT>(previousWords * sizeof(uint32_t));
        else texels.resize(previousWords);
    }
    std::ifstream filamentSpecular(assets / "FilamentSpecular.cube",std::ios::binary|std::ios::ate);
    if (filamentSpecular && filamentSpecular.tellg()==6291360) {
        m_FilamentSpecularOffset=static_cast<UINT>(texels.size()*4);
        texels.resize(texels.size()+6291360/4);
        filamentSpecular.seekg(0);
        filamentSpecular.read(reinterpret_cast<char*>(texels.data())+m_FilamentSpecularOffset,6291360);
        if(!filamentSpecular) throw std::runtime_error("Incomplete Filament IBL data");
    }    constexpr size_t detailWords = (2048u * 2048u * 4u - 1u) / 3u;
    std::ifstream detail(assets / "AsphaltDetail.mips", std::ios::binary | std::ios::ate);
    if (detail && detail.tellg() == static_cast<std::streamoff>(detailWords * 4)) {
        const size_t start = texels.size();
        texels.resize(start + detailWords);
        detail.seekg(0);
        if (detail.read(reinterpret_cast<char*>(texels.data() + start), detailWords * 4))
            m_AsphaltDetailOffset = static_cast<UINT>(start);
        else texels.resize(start);
    }
    std::ifstream atlas(assets / "MaterialDetail.mips", std::ios::binary | std::ios::ate);
    const auto atlasBytes = atlas ? static_cast<std::streamoff>(atlas.tellg()) : 0;
    if (atlasBytes >= 8LL * m_AlbedoLayerCount && atlasBytes > 0 && atlasBytes <= 512LL*1024*1024 && atlasBytes % 4 == 0) {
        const size_t start = texels.size();
        texels.resize(start + static_cast<size_t>(atlasBytes/4));
        atlas.seekg(0);
        if (atlas.read(reinterpret_cast<char*>(texels.data()+start),atlasBytes))
            m_MaterialDetailOffset = static_cast<UINT>(start * 4);
        else texels.resize(start);
    }
    // Per-layer tangent-space normals baked from the same source materials as
    // the albedo atlas.  The table shares MaterialDetail's layout, so the
    // shader can look up (offset, size) per AlbedoLayer and sample real
    // leather/rubber/metal detail instead of a flat geometric normal.
    std::ifstream normalAtlas(assets / "MaterialNormal.mips", std::ios::binary | std::ios::ate);
    const auto normalAtlasBytes = normalAtlas ? static_cast<std::streamoff>(normalAtlas.tellg()) : 0;
    if (normalAtlasBytes >= 8LL * m_AlbedoLayerCount && normalAtlasBytes <= 512LL*1024*1024 &&
        normalAtlasBytes % 4 == 0) {
        const size_t start = (texels.size() + 1u) & ~size_t(1u);
        texels.resize(start + static_cast<size_t>(normalAtlasBytes/4));
        normalAtlas.seekg(0);
        if (normalAtlas.read(reinterpret_cast<char*>(texels.data()+start),normalAtlasBytes))
            m_MaterialNormalOffset = static_cast<UINT>(start * 4);
        else texels.resize(start);
    }
    std::ifstream ground(assets / "ForestGround.bgra",std::ios::binary);
    if (ground) {
        const auto start = texels.size();
        constexpr size_t words = 2u*512u*512u;
        texels.resize(start+words);
        if (ground.read(reinterpret_cast<char*>(texels.data()+start),words*4))
            m_ForestGroundOffset = static_cast<UINT>(start*4);
        else texels.resize(start);
    }
    std::ifstream pine(assets / "PineSurface.bgra",std::ios::binary);
    if (pine) {
        const auto start=texels.size();
        constexpr size_t words=4u*512u*512u;
        texels.resize(start+words);
        if (pine.read(reinterpret_cast<char*>(texels.data()+start),words*4))
            m_PineSurfaceOffset=static_cast<UINT>(start*4);
        else texels.resize(start);
    }
    std::ifstream hornbeam(assets / "HornbeamBaked.bgra",std::ios::binary);
    m_HornbeamBaked = hornbeam.is_open();
    if (!hornbeam) {
        hornbeam.clear();
        hornbeam.open(assets / "HornbeamSurface.bgra",std::ios::binary);
    }
    if (hornbeam) {
        const auto start = texels.size();
        constexpr size_t words = 12u*512u*512u;
        texels.resize(start+words);
        if (hornbeam.read(reinterpret_cast<char*>(texels.data()+start),words*4)) {
            m_HornbeamSurfaceOffset = static_cast<UINT>(start*4);
            m_HornbeamResolution = 512u;
            m_HornbeamMapStrideBytes = 1048576u;
        } else texels.resize(start);
    }
    std::ifstream hornbeam4K(assets / "HornbeamSurface4K.bgra",std::ios::binary|std::ios::ate);
    if (hornbeam4K) {
        constexpr size_t mapStride = 89478496u;
        constexpr size_t words = 12u*mapStride/4u;
        if (hornbeam4K.tellg() == static_cast<std::streamoff>(words*4u)) {
            const size_t start = (texels.size()+15u)&~size_t(15);
            texels.resize(start+words);
            hornbeam4K.seekg(0);
            if (hornbeam4K.read(reinterpret_cast<char*>(texels.data()+start),words*4u)) {
                m_HornbeamSurfaceOffset = static_cast<UINT>(start*4u);
                m_HornbeamResolution = 4096u;
                m_HornbeamMapStrideBytes = static_cast<UINT>(mapStride);
                m_HornbeamHD = true;
            } else texels.resize(start);
        }
    }
    std::ifstream hornbeamHD(assets / "HornbeamSurfaceHD.bgra",std::ios::binary);
    if (!m_HornbeamHD && hornbeamHD && !m_HornbeamBaked) {
        const auto start = (texels.size()+15u)&~size_t(15);
        constexpr size_t words = 12u*5592448u/4u;
        texels.resize(start+words);
        if (hornbeamHD.read(reinterpret_cast<char*>(texels.data()+start),words*4)) {
            m_HornbeamSurfaceOffset = static_cast<UINT>(start*4);
            m_HornbeamResolution = 1024u;
            m_HornbeamMapStrideBytes = 5592448u;
            m_HornbeamHD = true;
        } else texels.resize(start);
    }
    UINT8* materialUpload = nullptr;
    const UINT texelBytes = static_cast<UINT>(texels.size() * sizeof(uint32_t));
    createCB(texelBytes, m_MaterialTexels, &materialUpload);
    memcpy(materialUpload, texels.data(), texelBytes);
    m_MaterialTexels->Unmap(0, nullptr);

    LoadMaterialAssets();
    if (m_Window) m_ImGui = std::make_unique<ImGuiLayerDX12>(*m_Window, *m_DX12);
    NewScene(SceneTemplate::Demo);
    m_Camera.SetAspectRatio(16.f/9.f);

    // ===== GTA VI-szintű kiterjesztett renderelők inicializálása =====
    {
        auto* device = m_DX12->GetDevice();
        const UINT sc = m_DX12->GetSceneSampleCount();
        // Ocean
        if (!m_OceanRenderer.Init(*m_DX12, device, m_Pipeline.GetRootSignature(), sc))
            std::cout << "[GTA] OceanRenderer init failed (nem végzetes)" << std::endl;
        else
            std::cout << "[GTA] OceanRenderer OK" << std::endl;
        // PostProcess
        if (!m_PostProcessRenderer.Init(*m_DX12, device, m_Pipeline.GetRootSignature(),
                m_DX12->GetWidth(), m_DX12->GetHeight(), sc))
            std::cout << "[GTA] PostProcessRenderer init failed (nem végzetes)" << std::endl;
        else {
            // Azonnal alkalmazza a GTA VI presetet
            m_PostProcessRenderer.Settings.DOFEnabled        = true;
            m_PostProcessRenderer.Settings.FocusDistance     = 8.5f;
            m_PostProcessRenderer.Settings.FocusRange        = 12.0f;
            m_PostProcessRenderer.Settings.MaxBlurRadius     = 12.0f;
            m_PostProcessRenderer.Settings.BokehBlades       = 6.0f;
            m_PostProcessRenderer.Settings.BloomEnabled      = true;
            m_PostProcessRenderer.Settings.BloomIntensity    = 0.09f;
            m_PostProcessRenderer.Settings.BloomThreshold    = 0.95f;
            m_PostProcessRenderer.Settings.MotionBlurEnabled = true;
            m_PostProcessRenderer.Settings.MotionBlurStrength= 0.35f;
            m_PostProcessRenderer.Settings.ChromaticAberration = 0.0015f;
            m_PostProcessRenderer.Settings.VignettePower    = 0.85f;
            m_PostProcessRenderer.Settings.GrainAmount      = 0.008f;
            m_PostProcessRenderer.Settings.Saturation       = 1.12f;
            m_PostProcessRenderer.Settings.Contrast         = 1.09f;
            std::cout << "[GTA] PostProcessRenderer OK (GTA VI preset betöltve)" << std::endl;
        }
        // Vegetation
        if (!m_VegetationRenderer.Init(device, m_Pipeline.GetRootSignature(), sc))
            std::cout << "[GTA] VegetationRenderer init failed (nem végzetes)" << std::endl;
        else
            std::cout << "[GTA] VegetationRenderer OK" << std::endl;
        // Terrain (init és heightmap generálás)
        // Initialization also runs on the embedded viewport, which has no swap chain.
        ComPtr<ID3D12CommandQueue> uploadQueue;
        ComPtr<ID3D12CommandAllocator> uploadAllocator;
        ComPtr<ID3D12GraphicsCommandList> uploadList;
        ComPtr<ID3D12Fence> uploadFence;
        D3D12_COMMAND_QUEUE_DESC uploadDesc{};
        bool terrainOK=false;
        if (SUCCEEDED(device->CreateCommandQueue(&uploadDesc,IID_PPV_ARGS(&uploadQueue))) &&
            SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&uploadAllocator))) &&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,uploadAllocator.Get(),nullptr,IID_PPV_ARGS(&uploadList))) &&
            SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&uploadFence)))) {
            terrainOK=m_TerrainRenderer.Init(device,uploadList.Get(),m_Pipeline.GetRootSignature(),sc);
            if (FAILED(uploadList->Close())) throw std::runtime_error("Terrain upload command list failed");
            ID3D12CommandList* lists[]={uploadList.Get()};
            uploadQueue->ExecuteCommandLists(1,lists);
            if (FAILED(uploadQueue->Signal(uploadFence.Get(),1)) || FAILED(uploadFence->SetEventOnCompletion(1,nullptr)))
                throw std::runtime_error("Terrain upload synchronization failed");
        }
        if (!terrainOK)
            std::cout << "[GTA] TerrainRenderer init failed (nem végzetes)" << std::endl;
        else
            std::cout << "[GTA] TerrainRenderer OK (1024×1024 Perlin FBM heightmap)" << std::endl;

        // Particle
        if (!m_ParticleRenderer.Init(device, sc))
            std::cout << "[GTA] ParticleRenderer init failed (nem végzetes)" << std::endl;
        else
            std::cout << "[GTA] ParticleRenderer OK" << std::endl;
        // City
        if (!m_CityRenderer.Init(device, sc))
            std::cout << "[GTA] CityRenderer init failed (nem végzetes)" << std::endl;
        else
        {
            m_CityRenderer.GenerateTestBlock(device, {0, 0, 0}, 80.0f);
            std::cout << "[GTA] CityRenderer OK (Miami teszt blokk generálva)" << std::endl;
        }
        // === GTA VI tropikus novelenyzet (Miami/Leonida stilus) ===
        {
            using TI = MyEngine::TreeInstance;
            using GI = MyEngine::GrassInstance;
            // Palmasor az utca menten
            for (int i = 0; i < 12; ++i)
            {
                TI t{};
                t.Position  = glm::vec3(-30.0f + i * 5.5f, 0.0f, 15.0f);
                t.Scale     = 1.0f + (i % 3) * 0.2f;
                t.Rotation  = (float)i * 0.4f;
                m_VegetationRenderer.AddTree(t);
            }
            // Mas oldal
            for (int i = 0; i < 12; ++i)
            {
                TI t{};
                t.Position  = glm::vec3(-30.0f + i * 5.5f, 0.0f, -15.0f);
                t.Scale     = 0.9f + (i % 2) * 0.3f;
                t.Rotation  = (float)i * 0.6f + 1.0f;
                m_VegetationRenderer.AddTree(t);
            }
            // Fu a jarda szelen
            for (int i = 0; i < 80; ++i)
            {
                GI g{};
                float angle = (float)i * 0.785f;
                g.Position  = glm::vec3(cosf(angle) * (20.0f + (i % 5) * 2.0f),
                                        0.0f,
                                        sinf(angle) * (18.0f + (i % 4) * 1.5f));
                g.Height    = 0.4f + (i % 3) * 0.15f;
                g.Width     = 0.08f + (i % 2) * 0.03f;
                g.Type      = (i % 3);
                m_VegetationRenderer.AddGrass(g);
            }
            std::cout << "[GTA] Trópusi növényzet: 24 pálma + 80 fűcsomó hozzáadva" << std::endl;
        }
    }
        // SSAO init
        {
            auto* dev = m_DX12->GetDevice();
            UINT w = m_DX12->GetWidth()  > 0 ? m_DX12->GetWidth()  : 1280;
            UINT h = m_DX12->GetHeight() > 0 ? m_DX12->GetHeight() : 720;
            if (m_SSAORenderer.Init(dev, w, h))
                std::cout << "[GTA] SSAORenderer OK (HBAO+ " << w << "x" << h << ")" << std::endl;
            else
                std::cout << "[GTA] SSAORenderer init failed (nem végzetes)" << std::endl;
        }
    // =================================================================

    std::cout << "[Application] Ready\n";
}

void Application::Shutdown()
{
    if (m_DX12) m_DX12->WaitForGpu();
    m_viewConstants.clear();
    m_lightUploads.clear();
    m_visibilityViews.clear();
    m_visibilityBounds.clear();
    m_viewHistory.clear();
    m_atmosphereFrames.clear();
    m_ImGui.reset();
    // GTA VI renderelők leállítása
    m_OceanRenderer.Shutdown();
    m_TerrainRenderer.Shutdown();
    m_PostProcessRenderer.Shutdown();
    m_VegetationRenderer.Shutdown();
    m_ParticleRenderer.Shutdown();
    m_CityRenderer.Shutdown();
    m_SSAORenderer.Shutdown();
    for (auto& view : m_TAAViews) view.second.Shutdown();
    m_TAAViews.clear();
    if (m_DX12) { m_DX12->Shutdown(); m_DX12.reset(); }
    m_Window.reset();
}

void Application::NewScene(SceneTemplate type)
{
    if (m_PlayMode) StopPlay();
    m_AnimateSun = false;
    m_viewHistory.clear();
    m_SkyMode = type == SceneTemplate::BMWDaylight ? 3 : type == SceneTemplate::BMWSunset ? 1 : 0;
    m_ExposureEV = 0.0f;
    m_CloudCoverage = 0.65f;
    m_Scene = Scene::CreateFromTemplate(type);
    if (type == SceneTemplate::TimeOfDay)
        m_Camera.SetView({-0.04f, 1.12f, -3.51f}, {0.0f, -0.04f, 1.0f}, 60.0f);
    if (type == SceneTemplate::BMWSunset)
        m_Camera.SetView({2.95f, 0.90f, -3.75f}, {-3.16f, -0.16f, 3.57f}, 36.0f);
    if (type == SceneTemplate::BMWDaylight)
        m_Camera.SetView({-3.54f, 0.94f, -4.12f}, {3.91f, -0.27f, 4.04f}, 30.0f);
    m_SelectedEntity = -1;
    m_SelectedCarPart = -1;
    m_SelectedMaterial = -1;
}

void Application::OpenNativeTimeOfDay()
{
    if (!m_TimeOfDayFloor.GetIndexCount()) {
        const std::filesystem::path assets = MYENGINE_TIME_OF_DAY_ASSETS;
        auto floor = LoadDemoMeshDX12(m_DX12->GetDevice(), assets / "Floor.mesh");
        auto preview = LoadDemoMeshDX12(m_DX12->GetDevice(), assets / "MaterialPreview.mesh");
        m_TimeOfDayFloor = std::move(floor);
        m_TimeOfDayMaterialPreview = std::move(preview);
        std::cout << "[DX12] Time of Day meshes: " << m_TimeOfDayFloor.GetIndexCount() / 3
                  << " floor triangles, " << m_TimeOfDayMaterialPreview.GetIndexCount() / 3
                  << " preview mesh triangles" << std::endl;
    }
    NewScene(SceneTemplate::TimeOfDay);
}

void Application::LoadBMWModel()
{
    if (!m_BMWMaterials.empty()) return;
    const auto path = std::filesystem::path(MyEngine::PackagedPath(L"SzData/Renderer/BMWSunset", MYENGINE_BMW_ASSETS)) / "BMW.meshpack";
    std::ifstream input(path, std::ios::binary);
    char magic[4]{};
    uint32_t sectionCount{};
    input.read(magic, sizeof(magic));
    input.read(reinterpret_cast<char*>(&sectionCount), sizeof(sectionCount));
    input.seekg(6 * sizeof(float), std::ios::cur);
    if (!input || memcmp(magic, "BMW2", sizeof(magic)) != 0 || sectionCount == 0 || sectionCount > 256)
        throw std::runtime_error("Invalid or missing BMW.meshpack");

    std::vector<ModelSection> sections;
    std::vector<MaterialAsset> materials;
    std::vector<std::pair<unsigned, std::string>> baseMaps;
    sections.reserve(sectionCount);
    uint64_t triangleCount = 0;
    for (uint32_t i = 0; i < sectionCount; ++i) {
        uint32_t sizes[4]{};
        float values[12]{};
        input.read(reinterpret_cast<char*>(sizes), sizeof(sizes));
        input.read(reinterpret_cast<char*>(values), sizeof(values));
        const auto [nameSize, vertexCount, indexCount, layer] = sizes;
        if (!input || nameSize == 0 || nameSize > 512 || vertexCount == 0 || vertexCount > 1000000 ||
            indexCount == 0 || indexCount > 3000000 || indexCount % 3 != 0)
            throw std::runtime_error("Invalid BMW mesh section header");

        ModelSection section{};
        MaterialAsset material;
        material.Name.resize(nameSize);
        material.File = std::filesystem::path(MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS)) / "BMW" / ("Slot-" + std::to_string(i + 1) + ".mat");
        material.Color = {values[0], values[1], values[2]};
        material.Roughness = values[3];
        material.Metallic = values[4];
        material.Emission = {values[5], values[6], values[7]};
        material.AlbedoLayer = layer <= m_AlbedoLayerCount ? layer : 0;
        material.UVTransform = {values[8], values[9], values[10], values[11]};
        std::vector<DX12Vertex> vertices(vertexCount);
        std::vector<uint32_t> indices(indexCount);
        input.read(material.Name.data(), nameSize);
        section.BodyPaint=material.Name.starts_with("body_paint_");
        if (material.AlbedoLayer) baseMaps.emplace_back(material.AlbedoLayer, material.Name);
        ReadMaterialAsset(material);
        if (material.AlbedoLayer > m_AlbedoLayerCount) material.AlbedoLayer = 0;
        // The stock slot files predate the automotive material setup, so the
        // model semantics are applied after loading them: painted panels keep
        // their clear coat, glazing stays transmissive, and the lamp lenses
        // stay emissive.  ReadMaterialAsset preserves these when the caller
        // already supplied a non-default value.
        if (section.BodyPaint) {
            material.rustAmount = 0.0f;
            // Classic solid pigment; artist-authored project overrides are
            // resolved later and are not forced to these defaults.
            material.Metallic = std::min(material.Metallic, 0.02f);
            material.Roughness = std::clamp(material.Roughness, 0.28f, 0.42f);
            material.ClearCoat = std::max(material.ClearCoat, 0.96f);
            material.CoatRoughness = std::clamp(material.CoatRoughness,0.045f,0.085f);
        }
        if (material.Name.starts_with("body_glass_global_") || material.Name.starts_with("body_glass_white_") ||
            material.Name.starts_with("int_glass_global_"))
            material.Opacity = 0.47f;
        // The atlas albedo already carries the source tyre colour, so the
        // meshpack tint would darken it a second time (nearly to black).
        if (material.Name.starts_with("Tire_")) {
            material.Color = {1.0f, 1.0f, 1.0f};
            material.Metallic = 0.0f;
            material.Roughness = std::clamp(material.Roughness, 0.72f, 0.9f);
        }
        // Polished chrome is a near mirror.  A small roughness floor keeps the
        // sub-pixel sun reflection from breaking into fireflies along the thin
        // trim and wheel-arch lips at this output resolution.  (The regular
        // white dots along the arch are the trim clips in the mesh, not aliasing.)
        if (material.Name.starts_with("body_chrome_") || material.Name.starts_with("int_chrome_") ||
            material.Name.starts_with("chrome_")) {
            material.Color = {0.92f, 0.93f, 0.94f};
            material.Roughness = std::max(material.Roughness, 0.16f);
        }
        if (material.Name == "body_mirror_global_61") {
            // The reference uses dark reflective metal for the grille inserts,
            // not a magenta mirror finish.
            material.Color = {0.20f, 0.21f, 0.22f};
            material.Metallic = std::min(material.Metallic, 0.85f);
            material.Roughness = std::max(material.Roughness, 0.30f);
        }
        // The lamp faces are emissive so they read at dusk, but at full daylight
        // strength they wash the fluted lens into a flat beige disc.
        if (material.Name.starts_with("body_lights_") || material.Name.starts_with("body_light_glass_old_"))
            material.Emission *= 0.4f;
        // Bare aluminium and cast steel are metallic, but roughness 1 turns
        // them into black mud; give the suspension and rims a satin response.
        if (material.Name.starts_with("aluminium_")) {
            material.Metallic = std::max(material.Metallic, 0.9f);
            material.Roughness = std::clamp(material.Roughness, 0.3f, 0.42f);
        }
        if (material.Name.starts_with("Wheel_hub")) {
            material.Metallic = std::max(material.Metallic, 0.85f);
            material.Roughness = std::clamp(material.Roughness, 0.34f, 0.5f);
        }
        if (material.Name.starts_with("stal_") || material.Name.starts_with("czarna_stal") ||
            material.Name.starts_with("polerowana_stal")) {
            material.Metallic = std::max(material.Metallic, 0.85f);
            material.Roughness = std::clamp(material.Roughness, 0.3f, 0.55f);
        }
        material.Lens = material.Name.starts_with("body_light_glass_old_");
        section.Headlight = material.Lens || material.Name.starts_with("body_lights_");
        section.NormalMap = material.Name.starts_with("Tire_tread_") ? 1u :
            material.Name.starts_with("Tire_side_") ? 2u : 0u;
        // The body panels are duplicated shells.  Drawing their back faces
        // makes the nearly coincident inner surface z-fight with the outer
        // one (the dotted "sparkle" along shut lines), so the closed body
        // stays front-face only.  See the gap work in the shell pass below.
        material.Shell = false;
        ReadLegacyVertices(input, vertices);
        input.read(reinterpret_cast<char*>(indices.data()), indices.size() * sizeof(uint32_t));
        if (!input || *std::max_element(indices.begin(), indices.end()) >= vertexCount)
            throw std::runtime_error("Invalid BMW mesh indices");
        // The Turbo front apron extends below the classic bumper. Remove its
        // lower faces from the body section, including their shadow geometry.
        if (material.Name.starts_with("body_paint_") || material.Name.starts_with("body_plastic_") ||
            material.Name.starts_with("body_mat_") || material.Name.starts_with("underbody") ||
            material.Name == "body_chrome_global_16") {
            std::vector<uint32_t> trimmed;
            trimmed.reserve(indices.size());
            for (size_t face = 0; face < indices.size(); face += 3) {
                const glm::vec3 center = (vertices[indices[face]].Position +
                    vertices[indices[face+1]].Position + vertices[indices[face+2]].Position) / 3.0f;
                if (center.z < -1.69f && center.y < 0.38f) continue;
                trimmed.insert(trimmed.end(),indices.begin()+face,indices.begin()+face+3);
            }
            indices.swap(trimmed);
        }
        if (material.Name == "body_chrome_global_16") {
            AddRoundedTrim(vertices,indices,{0,0.405f,-2.105f},{0.81f,0.052f,0.071f},0.19f);

        } else if (material.Name == "body_plastic_global_67") {
            for (float x : {-0.46f,0.46f})
                AddRoundedTrim(vertices,indices,{x,0.403f,-2.142f},{0.037f,0.096f,0.055f});
        }
        if(section.BodyPaint)Geometry::RepairPaintNormals(vertices,indices);
        const auto& name = material.Name;
        const bool wheel = section.NormalMap != 0 || name.starts_with("aluminium_") ||
            name.starts_with("Wheel_hub") || name.starts_with("VEMRAN") || name.starts_with("chrome_unpaintable");
        const int part = name.starts_with("body_glass_global") ? 1 :
            section.Headlight || name.starts_with("body_glass_") ? 2 :
            name.starts_with("int_") || name.starts_with("leather") ? 3 : 0;
        std::array<std::vector<uint32_t>, std::size(CarParts)> partIndices;
        for (size_t face = 0; face < indices.size(); face += 3) {
            const glm::vec3 center = (vertices[indices[face]].Position + vertices[indices[face+1]].Position +
                vertices[indices[face+2]].Position) / 3.0f;
            const int target = wheel ? 4 + (center.z > 0 ? 2 : 0) + (center.x > 0 ? 1 : 0) : part;
            partIndices[target].insert(partIndices[target].end(), indices.begin()+face, indices.begin()+face+3);
        }
        for (size_t partIndex = 0; partIndex < partIndices.size(); ++partIndex) {
            if (partIndices[partIndex].empty()) continue;
            const auto& faces = partIndices[partIndex];
            const size_t stride = 3 * std::max<size_t>(1, faces.size() / (3 * 64));
            for (size_t face = 0; face < faces.size(); face += stride)
                for (size_t corner = 0; corner < 3; ++corner)
                    m_bmwPreviewEdges[partIndex].push_back(vertices[faces[face + corner]].Position);
            if (!section.Parts[partIndex].Create(m_DX12->GetDevice(), nullptr, vertices, partIndices[partIndex]))
                throw std::runtime_error("Could not load BMW mesh section: " + name);
        }
        section.Material = static_cast<int>(m_Materials.size() + materials.size());
        materials.push_back(std::move(material));
        sections.push_back(std::move(section));
        triangleCount += indices.size() / 3;
    }
    m_Materials.reserve(m_Materials.size() + materials.size());
    for (auto& material : materials) m_Materials.push_back(std::move(material));
    m_BMWMaterials = std::move(sections);
    m_ImportedBaseMaps = std::move(baseMaps);
    std::cout << "[DX12] BMW 2002: " << m_BMWMaterials.size() << " material slots, "
              << triangleCount << " triangles" << std::endl;
}

void Application::LoadMaterialAssets()
{
    const std::filesystem::path folder = MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS);
    MaterialAsset asphalt;
    asphalt.Name = "Wet Asphalt";
    asphalt.File = folder / "Wet Asphalt.mat";
    asphalt.Color = {0.34f, 0.35f, 0.37f};
    asphalt.Roughness = 0.83f;
    asphalt.Asphalt = true;
    ReadMaterialAsset(asphalt);
    m_Materials.push_back(std::move(asphalt));

    if (!std::filesystem::is_directory(folder)) return;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".mat" || entry.path().filename() == "Wet Asphalt.mat")
            continue;
        MaterialAsset material;
        material.File = entry.path();
        if (ReadMaterialAsset(material)) {
            if (material.AlbedoLayer > m_AlbedoLayerCount) material.AlbedoLayer = 0;
            m_Materials.push_back(std::move(material));
        }
    }
}

void Application::OpenBMWSunset()
{
    LoadBMWModel();
    NewScene(SceneTemplate::BMWSunset);
    ApplyTimePreset(3);
    for (auto& entity : m_Scene.GetEntities())
        if (entity.Asphalt) entity.Material = 0;
}

void Application::OpenBMWDaylight()
{
    LoadBMWModel();
    NewScene(SceneTemplate::BMWDaylight);
    ApplyReferenceLighting();
    for (auto& entity : m_Scene.GetEntities())
        if (entity.Asphalt) entity.Wetness = 0.79f;
    m_Headlights = true;
    const auto paintPath = std::filesystem::path(MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS)) / "Daylight Blue Paint.mat";
    const auto paint = std::find_if(m_Materials.begin(), m_Materials.end(), [&](const MaterialAsset& asset) {
        return asset.File == paintPath;
    });
    if (paint != m_Materials.end()) {
        const int index = static_cast<int>(paint - m_Materials.begin());
        for (auto& entity : m_Scene.GetEntities()) {
            if (entity.Geometry != Entity::Mesh::BMW2002) continue;
            entity.MaterialSlots.resize(m_BMWMaterials.size(), -1);
            for (size_t i = 0; i < m_BMWMaterials.size(); ++i)
                if (m_Materials[m_BMWMaterials[i].Material].Name.starts_with("body_paint_"))
                    entity.MaterialSlots[i] = index;
        }
    }
}

void Application::OpenGTADemo()
{
    OpenBMWDaylight();
    m_Scene.SetName("GTA VI - Leonida Demo");
    // Napfény finomhangolása: meleg trópusi Leonida aranyóra
    for (auto& entity : m_Scene.GetEntities()) {
        if (entity.IsLight && entity.Geometry != Entity::Mesh::PointLight) {
            entity.Transform.Rotation = { -9.5f, -38.0f, 0.0f };
            entity.Color              = { 1.0f, 0.84f, 0.65f };
            entity.LightIntensity     = 5.2f;
            entity.SourceAngleDegrees = 1.6f;
            break;
        }
    }
    // This demo is an urban daylight scene, not the wet BMW showcase preset.
    // Keep a slight tropical sheen without puddle-like mirror patches.
    for (auto& entity : m_Scene.GetEntities())
        if (entity.Asphalt) entity.Wetness = 0.14f;
    // Utcai lámpák és Miami neon fények a jelenetbe
    struct DemoLight { const char* name; glm::vec3 pos; glm::vec3 color; float intensity; float range; };
    const DemoLight lights[] = {
        { "Street Lamp Warm 1", { -12.0f, 5.2f,  10.0f }, { 1.00f, 0.74f, 0.38f }, 15.0f, 28.0f },
        { "Street Lamp Warm 2", {  12.0f, 5.2f, -10.0f }, { 1.00f, 0.74f, 0.38f }, 15.0f, 28.0f },
        { "Miami Neon Pink 1",  { -18.0f, 4.0f, -14.0f }, { 1.00f, 0.22f, 0.65f }, 11.0f, 22.0f },
        { "Miami Neon Cyan 1",  {  18.0f, 4.0f,  14.0f }, { 0.14f, 0.88f, 1.00f }, 11.0f, 22.0f },
        { "Miami Neon Pink 2",  {  28.0f, 4.5f, -14.0f }, { 1.00f, 0.28f, 0.72f }, 10.0f, 20.0f },
        { "Miami Neon Cyan 2",  { -28.0f, 4.5f,  14.0f }, { 0.18f, 0.92f, 0.96f }, 10.0f, 20.0f },
    };
    for (const auto& l : lights) {
        auto& pt = m_Scene.CreateEntity(l.name);
        pt.IsLight            = true;
        pt.Geometry           = Entity::Mesh::PointLight;
        pt.Transform.Position = l.pos;
        pt.Color              = l.color;
        pt.LightIntensity     = l.intensity;
        pt.LightRange         = l.range;
    }
    m_Headlights         = true;
    m_Bloom              = true;
    m_OceanEnabled       = true;
    m_TerrainEnabled     = true;
    m_VegetationEnabled  = true;
    m_CityEnabled        = true;
    m_ParticlesEnabled   = true;
    m_SSAOEnabled        = true;
    m_PostProcessEnabled = true;
}

namespace {
std::filesystem::path BMWScenePath(bool daylight)
{
    return std::filesystem::path(MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS)).parent_path() / "Scenes" /
        (daylight ? "BMW 2002 Daylight.scene" : "BMW 2002.scene");
}
}

void Application::SaveBMWScene() const
{
    if (!m_Scene.HasSunsetLook()) throw std::runtime_error("Open a BMW scene before saving.");
    const auto file = BMWScenePath(m_Scene.HasDaylightLook());
    std::filesystem::create_directories(file.parent_path());
    auto pending = file;
    pending += L".tmp";
    std::ofstream out(pending);
    const std::filesystem::path materials = MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS);
    const auto writeMaterial = [&](int material) {
        const std::string relative = material < 0 ? "" : m_Materials[material].File.lexically_relative(materials).generic_string();
        out << ' ' << std::quoted(relative);
    };
    const auto writeVector = [&](glm::vec3 v) { out << v.x << ' ' << v.y << ' ' << v.z << ' '; };
    const Camera& camera = m_PlayMode ? m_EditorCamera : m_Camera;
    out << std::setprecision(9) << "MYENGINE_BMW_SCENE_1\n" << m_ExposureEV << ' ' << m_CloudCoverage << ' '
        << m_GraphicsProfile << ' ' << m_TimePreset << ' ' << m_Headlights << '\n';
    writeVector(camera.GetPosition());
    writeVector(camera.GetForward());
    out << camera.GetFov() << '\n' << m_Scene.GetEntities().size() << '\n';
    for (const auto& entity : m_Scene.GetEntities()) {
        out << std::quoted(entity.Name) << ' ' << static_cast<int>(entity.Geometry) << ' '
            << entity.Visible << ' ' << entity.IsLight << ' ';
        writeVector(entity.Transform.Position);
        writeVector(entity.Transform.Rotation);
        writeVector(entity.Transform.Scale);
        writeVector(entity.Color);
        out << entity.Roughness << ' ' << entity.Metallic << ' ' << entity.Asphalt << ' '
            << entity.Wetness << ' ' << entity.TextureScale << ' ' << entity.LightIntensity << ' ' << entity.SourceAngleDegrees;
        writeMaterial(entity.Material);
        out << ' ' << entity.MaterialSlots.size();
        for (int material : entity.MaterialSlots) writeMaterial(material);
        out << '\n';
    }
    out << "SkyMode " << m_SkyMode << '\n';
    out.close();
    if (!out || !MoveFileExW(pending.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
        throw std::runtime_error("Could not save the BMW scene.");
}

void Application::OpenSavedBMWScene(bool daylight, const std::filesystem::path& file)
{
    LoadBMWModel();
    std::ifstream in(file.empty() ? BMWScenePath(daylight) : file);
    std::string format;
    float exposure{}, clouds{}, fov{};
    int profile{}, preset{};
    bool headlights{};
    glm::vec3 position{}, forward{};
    size_t count{};
    const auto readVector = [&](glm::vec3& v) { in >> v.x >> v.y >> v.z; };
    in >> format >> exposure >> clouds >> profile >> preset >> headlights;
    readVector(position);
    readVector(forward);
    in >> fov >> count;
    if (!in || format != "MYENGINE_BMW_SCENE_1" || count > 1000000 ||
        profile < 0 || profile > 2 || preset < 0 || preset > 4 || fov < 5 || fov > 160 || glm::length(forward) < 0.001f)
        throw std::runtime_error("Missing or invalid saved BMW scene.");

    const std::filesystem::path materials = MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS);
    const auto readMaterial = [&]() {
        std::string relative;
        in >> std::quoted(relative);
        for (size_t i = 0; !relative.empty() && i < m_Materials.size(); ++i)
            if (m_Materials[i].File.lexically_relative(materials).generic_string() == relative) return static_cast<int>(i);
        if (!relative.empty()) throw std::runtime_error("Saved scene references a material that could not be found.");
        return -1;
    };
    Scene loaded = Scene::CreateFromTemplate(daylight ? SceneTemplate::BMWDaylight : SceneTemplate::BMWSunset);
    auto& entities = loaded.GetEntities();
    entities.clear();
    entities.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        auto& entity=loaded.CreateEntity("");
        int mesh{};
        in >> std::quoted(entity.Name) >> mesh >> entity.Visible >> entity.IsLight;
        readVector(entity.Transform.Position);
        readVector(entity.Transform.Rotation);
        readVector(entity.Transform.Scale);
        readVector(entity.Color);
        in >> entity.Roughness >> entity.Metallic >> entity.Asphalt
           >> entity.Wetness >> entity.TextureScale >> entity.LightIntensity >> entity.SourceAngleDegrees;
        entity.Material = readMaterial();
        size_t slots{};
        in >> slots;
        if (!in || slots > m_BMWMaterials.size() || (mesh != 0 && mesh != 1 && mesh != static_cast<int>(Entity::Mesh::BMW2002) && mesh != static_cast<int>(Entity::Mesh::PointLight)))
            throw std::runtime_error("Invalid entity in the saved BMW scene.");
        entity.Geometry = static_cast<Entity::Mesh>(mesh);
        for (size_t slot = 0; slot < slots; ++slot) entity.MaterialSlots.push_back(readMaterial());
    }
    if (!in) throw std::runtime_error("The saved BMW scene is incomplete.");
    if (m_PlayMode) StopPlay();
    m_Scene = std::move(loaded);
    m_SkyMode = daylight ? 3 : 1;
    std::string setting;
    int skyMode = 0;
    if (in >> setting >> skyMode && setting == "SkyMode" && skyMode >= 0 && skyMode <= 3)
        m_SkyMode = skyMode;
    m_AnimateSun = false;
    m_viewHistory.clear();
    m_SelectedEntity = m_SelectedMaterial = m_SelectedCarPart = -1;
    m_Camera.SetView(position, forward, fov);
    m_ExposureEV = glm::clamp(exposure, -6.0f, 6.0f);
    m_CloudCoverage = glm::clamp(clouds, 0.0f, 1.0f);
    m_GraphicsProfile = profile;
    m_TimePreset = preset;
    m_Headlights = headlights;
}

void Application::ApplyTimePreset(int preset)
{
    struct TimePreset { float Pitch, Yaw, Intensity, Exposure; glm::vec3 Color; };
    const TimePreset times[] = {
        {-3, 38, 6.2f, 0.0f, {1.0f, 0.91f, 0.78f}},
        {-64, -35, 8.0f, -0.45f, {1.0f, 0.98f, 0.95f}},
        {-33, -30, 6.1f, -0.15f, {1.0f, 0.96f, 0.87f}},
        {-4.8f, -17.5f, 7.0f, 0.0f, {1.0f, 0.95f, 0.89f}},
        {17, 125, 0.075f, -0.65f, {0.62f, 0.75f, 1.0f}}
    };
    m_AnimateSun = false;
    const auto& time = times[preset];
    for (auto& entity : m_Scene.GetEntities()) {
        if (!entity.IsLight || entity.Geometry == Entity::Mesh::PointLight) continue;
        entity.Transform.Rotation = {time.Pitch, time.Yaw, 0.0f};
        entity.LightIntensity = time.Intensity;
        entity.Color = time.Color;
        break;
    }
    m_ExposureEV = time.Exposure;
    m_Headlights = preset == 4 || preset == 3;
    m_TimePreset = preset;
}
void Application::ApplyReferenceLighting()
{
    ApplyTimePreset(2);
    m_SkyMode = 3;
    m_ExposureEV = -0.4f;
    m_CloudCoverage = 0.53f;
    for (auto& sun : m_Scene.GetEntities()) {
        if (!sun.IsLight || sun.Geometry == Entity::Mesh::PointLight) continue;
        sun.Transform.Rotation = {-39.0f, -53.0f, 0.0f};
        sun.Color = {1.0f, 0.985f, 0.955f};
        sun.LightIntensity = 7.4f;
        sun.SourceAngleDegrees = 0.5357f;
        break;
    }
}

void Application::FrameSelection()
{
    const auto& entities = m_Scene.GetEntities();
    if (m_SelectedEntity < 0 || m_SelectedEntity >= static_cast<int>(entities.size()))
        return;

    const auto& entity = entities[m_SelectedEntity];
    const auto scale = glm::abs(entity.Transform.Scale);
    const bool isCar = entity.Geometry == Entity::Mesh::BMW2002;
    const float radius = entity.IsLight ? 0.5f : isCar ? glm::length(scale * glm::vec3(0.88f, 0.69f, 2.18f)) :
        0.5f * (entity.Geometry == Entity::Mesh::Sphere ? glm::max(scale.x, glm::max(scale.y, scale.z)) : glm::length(scale));
    m_Camera.Frame(entity.Transform.Position + (isCar ? glm::vec3(0.0f, 0.69f, 0.0f) : glm::vec3(0.0f)),
        glm::max(radius, 0.1f));
}

void Application::StartPlay()
{
    if (m_PlayMode) return;
    m_Player.Reset(m_Scene);
    m_PlayMode = true;
    m_PlayPaused = false;

    m_EditorCamera = m_Camera;
    m_Camera.SetView(m_Player.GetEyePosition(), m_Scene.GetPlayerForward(), 65.0f);
    m_CameraGesture = CameraGesture::None;
    auto* window = m_Window->GetNativeHandle();
    m_PlayHadFocus = false;
    m_JumpHeld = glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS;
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
    std::cout << "[Play] Native first-person character: " << m_Scene.GetName() << std::endl;
}

void Application::StopPlay()
{
    if (!m_PlayMode) return;
    m_PlayMode = false;
    m_PlayPaused = false;
    m_Camera = m_EditorCamera;
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    auto* window = m_Window->GetNativeHandle();
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    glfwGetCursorPos(window, &m_LastMouseX, &m_LastMouseY);
}

void Application::SetPlayPaused(bool paused)
{
    m_PlayPaused = paused;
    m_PlayHadFocus = false;
    glfwSetInputMode(m_Window->GetNativeHandle(), GLFW_CURSOR, paused ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
    if (paused) ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    else ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
}

void Application::ProcessInput(float dt)
{
    if (m_PlayMode) {
        auto* window = m_Window->GetNativeHandle();
        const auto isDown = [&](int key) { return glfwGetKey(window, key) == GLFW_PRESS; };
        if (isDown(GLFW_KEY_F8) || isDown(GLFW_KEY_ESCAPE)) {
            StopPlay();
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) SetPlayPaused(!m_PlayPaused);
        if (m_PlayPaused) return;
        if (glfwGetWindowAttrib(window, GLFW_FOCUSED) != GLFW_TRUE) {
            m_PlayHadFocus = false;
            return;
        }

        double x, y;
        glfwGetCursorPos(window, &x, &y);
        if (m_PlayHadFocus)
            m_Camera.Look(static_cast<float>(x - m_LastMouseX), static_cast<float>(y - m_LastMouseY));
        m_PlayHadFocus = true;
        m_LastMouseX = x;
        m_LastMouseY = y;
        const auto facing = m_Camera.GetForward();
        const auto forward = glm::normalize(glm::vec3(facing.x, 0.0f, facing.z));
        const auto right = glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f));
        const auto direction = forward * static_cast<float>(isDown(GLFW_KEY_W) - isDown(GLFW_KEY_S)) +
            right * static_cast<float>(isDown(GLFW_KEY_D) - isDown(GLFW_KEY_A));
        const bool jumpHeld = isDown(GLFW_KEY_SPACE);
        m_Player.Update(direction, isDown(GLFW_KEY_LEFT_SHIFT) || isDown(GLFW_KEY_RIGHT_SHIFT),
            jumpHeld && !m_JumpHeld, glm::min(dt, 0.05f));
        m_JumpHeld = jumpHeld;
        m_Camera.SetPosition(m_Player.GetEyePosition());
        return;
    }
    auto* window = m_Window->GetNativeHandle();
    const bool focused = glfwGetWindowAttrib(window, GLFW_FOCUSED) == GLFW_TRUE;
    const auto& io = ImGui::GetIO();
    const bool canStart = focused && m_SceneHovered && !io.WantTextInput;
    const auto isDown = [&](int key) { return glfwGetKey(window, key) == GLFW_PRESS; };

    if (m_CameraGesture != CameraGesture::None)
    {
        const auto button = m_CameraGesture == CameraGesture::Pan ? ImGuiMouseButton_Middle :
            (m_CameraGesture == CameraGesture::Orbit ? ImGuiMouseButton_Left : ImGuiMouseButton_Right);
        if (!focused || !ImGui::IsMouseDown(button))
        {
            if (m_CameraGesture == CameraGesture::Fly)
                glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
            m_CameraGesture = CameraGesture::None;
        }
    }

    if (canStart && m_CameraGesture == CameraGesture::None)
    {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
            m_CameraGesture = CameraGesture::Pan;
        else if (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            m_CameraGesture = CameraGesture::Orbit;
        else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
            m_CameraGesture = io.KeyAlt ? CameraGesture::Zoom :
                (m_Camera.IsOrthographic() ? CameraGesture::OrthoPan : CameraGesture::Fly);

        if (m_CameraGesture == CameraGesture::Fly)
            glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        glfwGetCursorPos(window, &m_LastMouseX, &m_LastMouseY);

        if (m_CameraGesture == CameraGesture::None && ImGui::IsKeyPressed(ImGuiKey_F, false))
            FrameSelection();
    }

    double x, y;
    glfwGetCursorPos(window, &x, &y);
    const float dx = static_cast<float>(x - m_LastMouseX);
    const float dy = static_cast<float>(y - m_LastMouseY);
    m_LastMouseX = x;
    m_LastMouseY = y;

    switch (m_CameraGesture)
    {
    case CameraGesture::Fly:
        m_Camera.Look(dx, dy);
        m_Camera.SetMoveSpeed(m_Camera.GetMoveSpeed() * std::exp(0.18f * io.MouseWheel));
        break;
    case CameraGesture::Pan:
    case CameraGesture::OrthoPan:
        m_Camera.Pan(dx, dy, glm::max(1.0f, static_cast<float>(m_SceneRect.bottom - m_SceneRect.top) /
            io.DisplayFramebufferScale.y));
        break;
    case CameraGesture::Orbit:
        m_Camera.Orbit(dx, dy);
        break;
    case CameraGesture::Zoom:
        m_Camera.Zoom((dx - dy) * 0.008f);
        break;
    case CameraGesture::None:
        if (canStart)
            m_Camera.Zoom(0.18f * io.MouseWheel);
        break;
    }

    const bool flying = m_CameraGesture == CameraGesture::Fly;
    m_Camera.SetMoveForward(flying && isDown(GLFW_KEY_W));
    m_Camera.SetMoveBackward(flying && isDown(GLFW_KEY_S));
    m_Camera.SetMoveLeft(flying && isDown(GLFW_KEY_A));
    m_Camera.SetMoveRight(flying && isDown(GLFW_KEY_D));
    m_Camera.SetMoveUp(flying && isDown(GLFW_KEY_E));
    m_Camera.SetMoveDown(flying && isDown(GLFW_KEY_Q));
    m_Camera.SetFastMove(flying && io.KeyShift);
    m_Camera.Update(glm::min(dt, 0.05f));
}


void Application::SetPhysicalCamera(bool enabled,float iso,float aperture,float seconds,float compensation,float kelvin)
{
    m_PhysicalCamera=enabled;
    m_PhysicalCameraEV=PhysicalExposureEV(aperture,seconds,iso,compensation);
    m_WhiteBalanceKelvin=std::clamp(kelvin,1000.0f,15000.0f);
}
void Application::DrawScene(ID3D12GraphicsCommandList* cmd, UINT viewId)
{
    const float width = static_cast<float>(m_SceneRect.right - m_SceneRect.left);
    const float height = static_cast<float>(m_SceneRect.bottom - m_SceneRect.top);
    if (width <= 0.0f || height <= 0.0f)
        return;

    // Incoming directional light vector. All lighting consumers use -lightDir for L.
    glm::vec3 lightDir{0.0f, -1.0f, 0.0f};
    float sunSinHalfAngle = 0.0f;
    glm::vec4 lightColor{0.0f};
    for (const auto& entity : m_Scene.GetEntities())
    {
        if (entity.IsLight && entity.Visible && entity.Geometry != Entity::Mesh::PointLight)
        {
            const float pitch = glm::radians(entity.Transform.Rotation.x);
            const float yaw = glm::radians(entity.Transform.Rotation.y);
            lightDir = {-glm::sin(yaw) * glm::cos(pitch), glm::sin(pitch),
                        -glm::cos(yaw) * glm::cos(pitch)};
            lightColor = glm::vec4(entity.Color * (entity.PhysicalUnits ? TemperatureRGB(entity.Kelvin) : glm::vec3(1)), glm::max(entity.LightIntensity, 0.0f) * (entity.PhysicalUnits ? .0001f : 1.0f));
            sunSinHalfAngle = glm::sin(glm::radians(entity.SourceAngleDegrees * 0.5f));
            break;
        }
    }
    if(m_SunElevationOverride>=-90.0f && m_SunElevationOverride<=90.0f) {
        const float angle=glm::radians(m_SunElevationOverride);
        glm::vec2 horizontal(lightDir.x,lightDir.z);
        if(glm::length(horizontal)<0.0001f) horizontal={0,-1};
        horizontal=glm::normalize(horizontal);
        lightDir={horizontal.x*glm::cos(angle),-glm::sin(angle),horizontal.y*glm::cos(angle)};
    }
    // The directional light is below the horizon when -lightDir.y is negative.
    // Keep the solar radiance and every consumer (surfaces, reflections, DDGI)
    // on the same daylight curve. Otherwise a night sky can be paired with a
    // full-strength Sun and briefly illuminate surfaces from below.
    const float sunElevationSine=-lightDir.y;
    const float solarDaylight=(m_PhysicalAtmosphere || m_SunsetReferenceLighting) && !m_MaterialPreviewLighting
        ? glm::smoothstep(-0.035f,0.012f,sunElevationSine) : 1.0f;
    // The atmosphere keeps its own dim night radiance; extinguishing its
    // source constant would turn the entire sky black instead of only the Sun.
    const glm::vec4 skyLightColor=lightColor;
    lightColor.w*=solarDaylight;
    // Atmosphere attenuates the authored solar spectrum. Do not silently
    // replace the directional light's color or temperature with white.
    // The sunset reference is built on the atmosphere LUT path, so it does not
    // depend on the editor's sky checkbox.
    const bool physicalSky=(m_PhysicalAtmosphere || m_SunsetReferenceLighting) && !m_MaterialPreviewLighting;
    const bool sunsetReference=physicalSky && m_SunsetReferenceLighting;
    // Shader mode: 0 legacy sky, 1 physical atmosphere, 2 sunset reference.
    const float atmosphereMode=sunsetReference ? 2.0f : (physicalSky ? 1.0f : 0.0f);
    // Auxiliary renderers must bind a PSO matching the actual scene targets,
    // including when the editor switches MSAA between views.
    const UINT sceneSamples=m_DX12->GetSceneSampleCount();
    m_OceanRenderer.SelectSampleCount(sceneSamples);
    m_ParticleRenderer.SelectSampleCount(sceneSamples);
    m_CityRenderer.SelectSampleCount(sceneSamples);
    m_VegetationRenderer.SelectSampleCount(sceneSamples);
    m_TerrainRenderer.SelectSampleCount(sceneSamples);
    // Nap irány+szín eltárolás a GTA VI rendererek számára
    m_SceneSunDir   = lightDir;
    m_SceneSunColor = glm::vec3(lightColor);
    // delta time a GTA VI renderereknek (clamped, FrameRate alapján)
    const float lastDt = (m_FrameRate > 1.0f) ? glm::min(1.0f / m_FrameRate, 0.05f) : 0.016f;

    // Keep the HDR daylight environment for paint reflections, but use its
    // softer cloud profile instead of the dense-cloud look used by the GTA demo.
    const float skyStyle = m_PalmShowcaseMode ? 1.0f : static_cast<float>(glm::min(m_SkyMode,2));
    const glm::vec4 renderOptions(m_CloudCoverage, static_cast<float>(m_GraphicsProfile),
        m_RenderTime, static_cast<float>(m_DX12->GetSceneSampleCount()));
    glm::vec4 lampLeft{}, lampRight{}, lampDirection{};
    if (m_Headlights && !m_SunsetReferenceLighting) {
        for (const auto& entity : m_Scene.GetEntities()) {
            if (!entity.Visible || entity.Geometry != Entity::Mesh::BMW2002) continue;
            const glm::mat4 model = entity.ModelMatrix();
            lampLeft = glm::vec4(glm::vec3(model * glm::vec4(-0.63f, 0.68f, -2.02f, 1.0f)), 15.0f);
            lampRight = glm::vec4(glm::vec3(model * glm::vec4(0.63f, 0.68f, -2.02f, 1.0f)), 15.0f);
            const glm::vec3 axis = glm::vec3(model * glm::vec4(0.0f, -0.085f, -1.0f, 0.0f));
            if (glm::length(axis) > 0.00001f) lampDirection = glm::vec4(glm::normalize(axis), 0.0f);
            break;
        }
    }
    const auto cameraPosition = m_Camera.GetPosition();
    auto cameraForward = m_Camera.GetForward();
    // Validation-only: SZENGINE_CAPTURE_ORBIT=<deg/frame> yaws the camera in
    // place so capture runs exercise real motion vectors (ghosting test).
    auto cameraViewMatrix = m_Camera.GetViewMatrix();
    glm::mat4 captureRotation(1.0f);
    if ((m_CaptureOrbitStep != 0.0f || m_CapturePitchStep != 0.0f) && viewId == 0) {
        m_CaptureOrbitYaw += m_CaptureOrbitStep;
        m_CapturePitch += m_CapturePitchStep;
        const auto yaw = glm::rotate(glm::mat4(1.0f), m_CaptureOrbitYaw, glm::vec3(0.0f, 1.0f, 0.0f));
        const auto pitch = glm::rotate(glm::mat4(1.0f), m_CapturePitch, glm::vec3(1.0f, 0.0f, 0.0f));
        captureRotation=yaw*pitch;
        cameraViewMatrix = m_ExternalView ? captureRotation*cameraViewMatrix : cameraViewMatrix*captureRotation;
        cameraForward = glm::vec3(captureRotation * glm::vec4(cameraForward, 0.0f));
    }
    const float cascadeFar[] = {14.0f, 42.0f, 125.0f};
    std::array<glm::mat4, DX12Shadows::CascadeCount> lightVP;
    // Camera-centred spherical splits keep shadow resolution and projection fixed during a pan.
    for (UINT cascade = 0; cascade < DX12Shadows::CascadeCount; ++cascade) {
        const float radius = cascadeFar[cascade] * 1.08f;
        lightVP[cascade] = glm::transpose(m_Shadows.GetLightViewProj(lightDir, cameraPosition, radius,m_LegacySunProjection));
    }
    auto& pages = m_viewConstants[viewId][m_DX12->GetFrameIndex()];
    size_t pageIndex = 0;
    UINT cursor = 0;
    const auto uploadBytes = [&](const void* data,UINT bytes) {
        if(!bytes||bytes>ConstantPageBytes)throw std::runtime_error("Invalid draw upload size");
        const UINT stride=(bytes+255u)&~255u;
        if (cursor+stride > ConstantPageBytes) { ++pageIndex; cursor=0; }
        if (pageIndex == pages.size()) {
            ConstantPage page;
            D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=ConstantPageBytes;
            desc.Height=1; desc.DepthOrArraySize=1; desc.MipLevels=1; desc.SampleDesc.Count=1;
            desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            const D3D12_RANGE noRead{0,0};
            if (FAILED(m_DX12->GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&page.buffer))) ||
                FAILED(page.buffer->Map(0,&noRead,reinterpret_cast<void**>(&page.mapped))))
                throw std::runtime_error("Could not allocate draw constants");
            pages.push_back(std::move(page));
        }
        const auto& page=pages[pageIndex];
        memcpy(page.mapped+cursor,data,bytes);
        const auto address=page.buffer->GetGPUVirtualAddress()+cursor;
        cursor+=stride;
        m_renderCounters.constantBytes+=stride;
        return address;
    };
    const auto uploadConstants = [&](const auto& constants) {
        static_assert(sizeof(constants)<=ConstantPageBytes);
        return uploadBytes(&constants,static_cast<UINT>(sizeof(constants)));
    };
    const auto bindConstants = [&](const auto& constants) {
        cmd->SetGraphicsRootConstantBufferView(0,uploadConstants(constants));
    };
    const auto meshFor = [&](const Entity& entity) -> const DX12Mesh&
    {
        if (entity.EditorMesh) return *entity.EditorMesh;
        switch (entity.Geometry) {
        case Entity::Mesh::Sphere: return m_SphereMesh;
        case Entity::Mesh::TimeOfDayFloor: return m_TimeOfDayFloor;
        case Entity::Mesh::TimeOfDayMaterialPreview: return m_TimeOfDayMaterialPreview;
        default: return m_CubeMesh;
        }
    };
    const auto drawable = [](const Entity& entity)
    {
        return entity.Visible && !entity.IsLight &&
            glm::all(glm::greaterThan(glm::abs(entity.Transform.Scale), glm::vec3(0.0001f)));
    };
    struct RenderItem {
        const Entity* entity;
        glm::mat4 model;
        RenderBounds bounds;
    };
    const auto& entities = m_Scene.GetEntities();
    std::vector<RenderItem> items;
    items.reserve(entities.size());
    auto& visibility=m_visibilityViews[viewId];
    auto& spatialBounds=m_visibilityBounds[viewId];
    spatialBounds.clear(); spatialBounds.reserve(entities.size());
    for (const auto& entity : entities) {
        if (!drawable(entity)) continue;
        const auto model = entity.ModelMatrix();
        RenderBounds bounds;
        if (entity.Geometry == Entity::Mesh::BMW2002) {
            bounds.alwaysVisible = true;
        } else {
            const auto& mesh = meshFor(entity);
            const auto localCenter = (mesh.BoundsMax()+mesh.BoundsMin())*0.5f;
            const auto localExtent = (mesh.BoundsMax()-mesh.BoundsMin())*0.5f;
            const glm::vec3 center(model*glm::vec4(localCenter,1));
            const auto extent = glm::abs(glm::vec3(model[0]))*localExtent.x +
                glm::abs(glm::vec3(model[1]))*localExtent.y + glm::abs(glm::vec3(model[2]))*localExtent.z;
            bounds.min = center-extent;
            bounds.max = center+extent;
        }
        items.push_back({&entity,model,bounds});
        spatialBounds.push_back({{bounds.min.x,bounds.min.y,bounds.min.z},{bounds.max.x,bounds.max.y,bounds.max.z},bounds.alwaysVisible});
    }
    visibility.Update(spatialBounds);
    m_renderCounters={};m_renderCounters.candidates=items.size();
    const auto visitVisible = [&](const glm::mat4& clip, const auto& visit) {
        const auto& visible=visibility.Query(ExtractFrustum(clip));
        m_renderCounters.cullingNodes+=visibility.Stats().testedNodes;
        m_renderCounters.cullingTests+=visibility.Stats().testedObjects;
        for(const auto i:visible)visit(*items[i].entity,items[i].model);
        return visible.size();
    };
    glm::mat4 reflectionCarInverse(0.0f);
    for (const auto& object : m_Scene.GetEntities()) {
        if (drawable(object) && object.Geometry == Entity::Mesh::BMW2002) {
            reflectionCarInverse = glm::transpose(glm::inverse(object.ModelMatrix()));
            break;
        }
    }
    const auto eachVisiblePart = [&](const Entity& entity, size_t slot, const auto& visit) {
        const auto& parts = m_BMWMaterials[slot].Parts;
        for (size_t part = 0; part < parts.size(); ++part)
            if (parts[part].GetIndexCount() && !(entity.HiddenCarParts & (1u << part))) visit(parts[part]);
    };
    const auto sectionMaterial = [&](const Entity& entity, size_t slot) -> const MaterialAsset& {
        return m_Materials[entity.ResolveMaterialSlot(slot,m_BMWMaterials[slot].Material,m_Materials.size())];
    };

    const auto beginGpu=[&](const char* name){
        return m_gpuPassBegin?m_gpuPassBegin("View "+std::to_string(viewId)+" / "+name):0u;
    };
    const auto endGpu=[&](UINT token){if(token&&m_gpuPassEnd)m_gpuPassEnd(token);};
    using Graf = MyEngine::Grafika::KepkockaGraf;
    Graf shadowGraph;
    UINT64 traceAddress = 0;
    std::vector<TraceInstance> instances;
    const auto tracePass = shadowGraph.MenetetHozzaad("DXR gyorsito", {}, [&] {
        const auto traceTiming=beginGpu("DXR gyorsito");
        if (m_Pipeline.SupportsTrace && m_EnableTracing) {
        const auto traceMaterial=[&](TraceInstance& item,const MaterialAsset& material){
            item.emission=material.Emission*(material.EmissiveIntensity*.0001f);item.metallic=material.Metallic;
            item.uvTransform=material.UVTransform;item.alphaCutoff=0;item.twoSided=material.TwoSided;
            item.roughness=material.Roughness;item.reflectance=material.Reflectance;
            item.clearCoat=material.ClearCoat;item.coatRoughness=material.CoatRoughness;
            item.leafTransmission=material.LeafTransmission;
            item.roughnessChannel=static_cast<UINT>(std::clamp(material.RoughnessChannel,0,4));
            item.roughnessContrast=material.roughnessContrast;item.roughnessFloor=material.roughnessFloor;
            item.normalStrength=material.normalStrength;
            // Preserve the old visibility contract for the force-opaque legacy
            // ray queries while enabling alpha-aware GI for these leaves.
            item.legacyVisible=material.AlbedoLayer!=65534&&material.AlbedoLayer!=65532&&material.AlbedoLayer!=65529;
            // Match the visible material binding order, including standalone ORM
            // maps even when the user has disabled the albedo texture.
            if(const auto* maps=SurfaceFor(material)){
                item.albedoMap=maps->resource.Get();item.albedoOffset=maps->offset;item.albedoSize=maps->size;
                const UINT stride=maps->size==1024u?5592448u:
                    static_cast<UINT>((16ull*(UINT64(maps->size)*maps->size-1u)/3u+19u)&~15ull);
                item.maskOffset=maps->offset+2u*stride;
                item.normalOffset=maps->offset+stride;
                item.mapFlags|=TraceInstance::NormalMap|TraceInstance::MipChain;
                if(item.roughnessChannel)item.mapFlags|=TraceInstance::RoughnessMap;
                if(material.AlphaCutoff>0){item.mapFlags|=TraceInstance::AlphaA;item.alphaCutoff=material.AlphaCutoff;}
                if(!material.metallicTexture.empty())item.mapFlags|=TraceInstance::MetallicB;
            }else if(material.UseAlbedo){
                const UINT layer=material.AlbedoLayer;
                if(m_HornbeamSurfaceOffset&&m_HornbeamResolution&&layer>=65529&&layer<=65532){
                    const UINT stride=m_HornbeamMapStrideBytes;
                    item.albedoMap=m_MaterialTexels.Get();
                    item.albedoSize=m_HornbeamResolution;
                    item.albedoOffset=m_HornbeamSurfaceOffset+(65532u-layer)*3u*stride;
                    item.maskOffset=item.albedoOffset+2u*stride;
                    item.normalOffset=item.albedoOffset+stride;
                    item.mapFlags|=TraceInstance::NormalMap;
                    if(m_HornbeamHD)item.mapFlags|=TraceInstance::MipChain;
                    if(item.roughnessChannel)item.mapFlags|=TraceInstance::RoughnessMap;
                    item.mapFlags|=TraceInstance::AlphaR;item.alphaCutoff=material.AlphaCutoff;
                }else if(m_PineSurfaceOffset&&(layer==65534||layer==65533)){
                    item.albedoMap=m_MaterialTexels.Get();item.albedoSize=512;
                    item.albedoOffset=m_PineSurfaceOffset+(layer==65534?0u:2097152u);
                    item.normalOffset=item.albedoOffset+1048576u;
                    item.mapFlags|=TraceInstance::NormalMap;item.normalStrength=.55f;
                    if(layer==65534){item.mapFlags|=TraceInstance::AlphaA;item.alphaCutoff=.3333f;}
                }else if(layer==65535&&m_ForestGroundOffset){
                    item.albedoMap=m_MaterialTexels.Get();item.albedoSize=512;
                    item.albedoOffset=m_ForestGroundOffset;
                    item.normalOffset=item.albedoOffset+1048576u;
                    item.mapFlags|=TraceInstance::NormalMap;item.normalStrength=.55f;
                }else if(layer>0&&layer<=m_AlbedoLayerCount){
                    item.albedoMap=m_MaterialTexels.Get();item.albedoSize=128;
                    item.albedoOffset=1572864u+(layer-1u)*65536u;
                    if(m_MaterialDetailOffset){
                        item.mapFlags|=TraceInstance::AtlasTable;item.maskOffset=m_MaterialDetailOffset;
                        item.atlasLayer=layer-1u;
                    }
                    if(m_MaterialNormalOffset){
                        item.mapFlags|=TraceInstance::NormalAtlas;
                        item.normalOffset=m_MaterialNormalOffset;item.atlasLayer=layer-1u;item.normalStrength=.55f;
                    }
                }
            }
        };
        for (const auto& item : items) {
            const auto& entity = *item.entity;
            const auto& transform = item.model;
            if (entity.Geometry == Entity::Mesh::BMW2002) {
                for (size_t slot=0;slot<m_BMWMaterials.size();++slot) {
                    const auto& mat = sectionMaterial(entity,slot);
                    if (mat.Opacity >= 1) eachVisiblePart(entity,slot,[&](const DX12Mesh& mesh) {
                        instances.push_back({&mesh,transform,mat.Color*entity.Color,
                            mat.Emission*(mat.EmissiveIntensity*.0001f),mat.Metallic});
                        traceMaterial(instances.back(),mat);
                        instances.back().legacyVisible=true; // existing BMW section behavior
                        if(m_BMWMaterials[slot].Headlight&&(!m_Headlights||m_SunsetReferenceLighting))instances.back().emission={};
                    });
                }
            } else if (entity.Material < 0 || m_Materials[entity.Material].Opacity >= 1) {
                instances.push_back({&meshFor(entity),transform,entity.Material < 0 ? entity.Color : m_Materials[entity.Material].Color});
                if(entity.Material>=0)traceMaterial(instances.back(),m_Materials[entity.Material]);
                else {instances.back().roughness=entity.Roughness;instances.back().metallic=entity.Metallic;}
            }
        }
        m_renderCounters.rayInstances=instances.size();
        traceAddress = m_TraceScene.Build(m_DX12->GetDevice(),cmd,m_DX12->GetFrameIndex(),instances,viewId);
        }
        endGpu(traceTiming);
    });
    const auto shadowPass = shadowGraph.MenetetHozzaad("CSM arnyekok", {}, [&] {
        const auto shadowTiming=beginGpu("CSM shadows");
        m_Shadows.BeginShadowPass(cmd);
        const auto bindShadowMaterial = [&](const MaterialAsset* material,bool instanced=false) {
        glm::vec4 maskParameters(0.0f);
        bool twoSided = material && material->TwoSided;
        if (material && m_HornbeamSurfaceOffset && m_HornbeamResolution && material->UseAlbedo &&
            material->AlphaCutoff > 0.0f && material->AlbedoLayer >= 65529 && material->AlbedoLayer <= 65532) {
            const UINT slot = 65532u - material->AlbedoLayer;
            const UINT slotStride = 3u * m_HornbeamMapStrideBytes;
            const UINT baseByte = m_HornbeamSurfaceOffset + slot * slotStride;
            maskParameters = glm::vec4(static_cast<float>(baseByte >> 12u), static_cast<float>(baseByte & 4095u),
                static_cast<float>(m_HornbeamResolution), material->AlphaCutoff);
        }
        auto shadowMaps = m_MaterialTexels->GetGPUVirtualAddress();
        if (material && material->AlphaCutoff > 0) {
            if (const auto* maps = SurfaceFor(*material)) {
                shadowMaps = maps->resource->GetGPUVirtualAddress();
                maskParameters = {float(maps->offset >> 12),float(maps->offset & 4095),float(maps->size),material->AlphaCutoff};
            }
        }
            m_Shadows.BindMaterial(cmd, shadowMaps, maskParameters, twoSided, material && material->VertexCoverage,instanced);
        };
        if (m_ShadowsEnabled) {
    for (UINT cascade = 0; cascade < DX12Shadows::CascadeCount; ++cascade) {
        m_Shadows.BindCascade(cmd, cascade);
        const auto lightClip = glm::transpose(lightVP[cascade]);
        const auto shadowDraw=[&](const DX12Mesh& mesh){++m_renderCounters.shadowDraws;mesh.Draw(cmd);};
        const DX12Mesh* pendingMesh=nullptr;
        const MaterialAsset* pendingMaterial=nullptr;
        std::vector<glm::mat4> transforms;
        static_assert(sizeof(glm::mat4)==64);
        constexpr size_t maxShadowInstances=4096;
        const auto flushShadows=[&]{
            if(transforms.empty())return;
            bindConstants(ShadowConstants{lightVP[cascade],glm::transpose(transforms.front())});
            if(transforms.size()==1){
                bindShadowMaterial(pendingMaterial);
                shadowDraw(*pendingMesh);
            }else{
                const UINT count=static_cast<UINT>(transforms.size()),bytes=count*64;
                const D3D12_VERTEX_BUFFER_VIEW vb{uploadBytes(transforms.data(),bytes),bytes,64};
                bindShadowMaterial(pendingMaterial,true);
                ++m_renderCounters.shadowDraws;
                pendingMesh->DrawInstanced(cmd,vb,count);
            }
            transforms.clear();pendingMesh=nullptr;pendingMaterial=nullptr;
        };
        visitVisible(lightClip,[&](const Entity& entity,const glm::mat4& model) {
            if(entity.Geometry==Entity::Mesh::BMW2002){
                flushShadows();
                bindConstants(ShadowConstants{lightVP[cascade],glm::transpose(model)});
                for(size_t slot=0;slot<m_BMWMaterials.size();++slot){
                    const auto& material=sectionMaterial(entity,slot);
                    if(material.Opacity<1.0f)continue;
                    bindShadowMaterial(&material);
                    eachVisiblePart(entity,slot,shadowDraw);
                }
                return;
            }
            const MaterialAsset* material=entity.Material<0?nullptr:&m_Materials[entity.Material];
            if(material){
                const bool hornbeamMask=material->UseAlbedo && material->AlbedoLayer>=65529 && material->AlbedoLayer<=65532;
                const bool oldFoliage=material->AlbedoLayer==65534 || material->AlbedoLayer==65532 || material->AlbedoLayer==65529;
                if(material->Opacity<1.0f || (!hornbeamMask&&oldFoliage))return;
            }
            const auto& mesh=meshFor(entity);
            if(!m_EnableInstancing || !mesh.GetIndexCount()){
                flushShadows();
                bindConstants(ShadowConstants{lightVP[cascade],glm::transpose(model)});
                bindShadowMaterial(material);
                shadowDraw(mesh);
                return;
            }
            if(pendingMesh!=&mesh || pendingMaterial!=material || transforms.size()>=maxShadowInstances){
                flushShadows();pendingMesh=&mesh;pendingMaterial=material;
            }
            transforms.push_back(model);
        });
        flushShadows();
    }
        } else {
        // Even with shadow casting disabled, initialize every cascade to the
        // far depth value. The scene shader may still sample the map for
        // ambient/contact terms and must never read an uninitialized resource.
        for (UINT cascade = 0; cascade < DX12Shadows::CascadeCount; ++cascade)
            m_Shadows.BindCascade(cmd, cascade);
        }
        m_Shadows.EndShadowPass(cmd);
        endGpu(shadowTiming);
    });
    shadowGraph.Utan(shadowPass, tracePass);
    UINT shadowGraphTiming = 0;
    shadowGraph.Futtat([&](const std::string& name, bool begin) {
        if (begin) shadowGraphTiming = beginGpu(name.c_str());
        else endGpu(shadowGraphTiming);
    });

    const D3D12_VIEWPORT viewport{
        static_cast<float>(m_SceneRect.left), static_cast<float>(m_SceneRect.top),
        width, height, 0.0f, 1.0f
    };
    cmd->RSSetViewports(1, &viewport);
    cmd->RSSetScissorRects(1, &m_SceneRect);
    m_DX12->BindSceneSkyTarget();
    auto& history=m_viewHistory[viewId];
    // At 2/4/8x MSAA use the stable hardware sample pattern. The current
    // post AO/SSR still runs after TAA, so jittering its input reintroduces
    // noise. 1x retains a reduced temporal subpixel pattern.
    const bool jitterEnabled=m_TAAEnabled&&sceneSamples==1&&!m_ComparisonFreeze;
    glm::vec2 jitterPixels{0.0f};
    if(jitterEnabled){jitterPixels=TemporalJitter(history.jitterIndex)*.65f;++history.jitterIndex;}
    const auto stableCameraClip = m_ExternalView && m_CaptureOrbitStep==0.0f && m_CapturePitchStep==0.0f
        ? m_ExternalViewProjection : m_Camera.GetProjectionMatrix()*cameraViewMatrix;
    auto cameraClip=stableCameraClip;
    if (jitterEnabled)
        cameraClip = JitterProjection(cameraClip,
            {2.0f * jitterPixels.x / width, 2.0f * jitterPixels.y / height});
    const auto viewProj = glm::transpose(cameraClip);
    const auto historyTime=std::chrono::steady_clock::now();
    const Temporal::ViewStamp historyStamp{{m_SceneRect.left,m_SceneRect.top,m_SceneRect.right,m_SceneRect.bottom},
        m_Camera.GetFov(),m_Camera.IsOrthographic()};
    const bool historyValid=history.valid && Temporal::CanReuse(history.stamp,historyStamp,
        std::chrono::duration<double>(historyTime-history.time).count(),
        glm::length(cameraPosition-history.position),glm::dot(cameraForward,history.forward));
    const bool stationaryView=historyValid&&glm::length(cameraPosition-history.position)<.0001f&&
        glm::dot(cameraForward,history.forward)>.999999f;
    // A real lighting cut must not reproject an old bright/dark sun image.
    // Keep geometric motion history intact; only reset the color accumulation.
    const bool lightingCut=history.valid &&
        (glm::dot(glm::vec3(history.sunDirection),lightDir)<0.9999619f ||
         glm::abs(history.sunDirection.w-sunSinHalfAngle)>0.0001f ||
         glm::length(glm::vec3(history.sunColor-lightColor))>0.05f ||
         glm::abs(history.sunColor.w-lightColor.w)>0.1f*glm::max(glm::max(history.sunColor.w,lightColor.w),0.01f) ||
         history.sunShadows!=m_ShadowsEnabled);
    std::unordered_map<std::uint64_t,MotionObject> nextObjects;
    const float atmosphereAltitude = m_Scene.GetAtmosphereAltitudeKm();
    const float environment = !physicalSky && m_SkyMode == 3
        ? static_cast<float>(m_DaylightSkyOffset) : 0.0f;
    const float observerAltitude=glm::clamp(atmosphereAltitude+cameraPosition.y*0.001f,0.002f,99.9f);
    auto& atmosphereFrame=m_atmosphereFrames[viewId];
    if(physicalSky && !atmosphereFrame.initialized) std::cout << "[Atmosphere] Physical sky active\n";
    glm::vec3 atmosphereSun = !m_MaterialPreviewLighting ? -lightDir : glm::vec3(0,1,0);
    const float atmosphereLutAltitude=m_MaterialPreviewLighting ? 0.002f : observerAltitude;
    if (sunsetReference) {
        // The visible disc and direct light track every editor frame. Rebuild
        // the higher cost sky/IBL/GI LUTs at the same quarter-second cadence as
        // their drifting clouds, with a small angular step for the changing sun.
        const float azimuth=std::atan2(atmosphereSun.z,atmosphereSun.x);
        const float elevation=std::asin(glm::clamp(atmosphereSun.y,-1.0f,1.0f));
        const float step=glm::radians(0.15f);
        const float snapped=std::round(elevation/step)*step;
        atmosphereSun={std::cos(snapped)*std::cos(azimuth),std::sin(snapped),std::cos(snapped)*std::sin(azimuth)};
    }
    auto skyOptions = renderOptions;
    skyOptions.w = m_GraphicsDemo ? 1.0f : 0.0f;
    Graf atmosferaGraf;
    D3D12_GPU_VIRTUAL_ADDRESS atmosphere = 0;
    const auto atmospherePass = atmosferaGraf.MenetetHozzaad("Legkor LUT", {}, [&] {
        // DDGI also reads the atmosphere LUT in legacy sky mode. Keep its
        // sun direction aligned with direct lighting instead of a fixed zenith.
        atmosphere = m_Pipeline.GenerateAtmosphere(cmd,m_DX12->GetDevice(),atmosphereFrame,
            glm::vec4(atmosphereSun,atmosphereLutAltitude),
            physicalSky ? m_AtmosphereMedium : glm::vec4(1,1,1,0.18f),
            physicalSky?glm::clamp(m_CloudCoverage,0.0f,1.0f)+(sunsetReference?2.0f:0.0f):0.0f,
            // Keep the expensive environment convolution at a fixed cloud phase.
            // Replacing its entire buffer every quarter second causes lighting pops.
            0.0f);
    });
    const auto skyPass = atmosferaGraf.MenetetHozzaad("Egbolt", {}, [&] {
        // Keep the analytic solar disc and sky on the fixed pixel grid. The
        // geometry still receives temporal jitter at 1x; the sky has no valid
        // motion vectors and must not oscillate with the Halton sequence.
        m_Pipeline.DrawSky(cmd, glm::inverse(glm::transpose(stableCameraClip)), glm::vec4(-lightDir, sunSinHalfAngle),
            skyLightColor, {observerAltitude, skyStyle, environment, m_PalmShowcaseMode ? 1.0f : 0.0f},
            skyOptions, m_MaterialTexels->GetGPUVirtualAddress(), {m_IBLIntensity,m_IBLRotation,atmosphereMode,0}, atmosphere);
    });
    atmosferaGraf.Utan(skyPass, atmospherePass);
    UINT atmosferaTiming = 0;
    atmosferaGraf.Futtat([&](const std::string& name, bool begin) {
        if (begin) atmosferaTiming = beginGpu(name.c_str());
        else endGpu(atmosferaTiming);
    });
    const auto geometryTiming=beginGpu("Surface lighting");
    m_DX12->BindSceneRenderTargets(true);
    m_Pipeline.Bind(cmd);
    cmd->SetGraphicsRootShaderResourceView(DX12Pipeline::kAtmosphereRootSlot,atmosphere);

    ID3D12DescriptorHeap* heaps[] = {m_Shadows.GetSrvHeap()};
    cmd->SetDescriptorHeaps(1, heaps);
    cmd->SetGraphicsRootDescriptorTable(1, m_Shadows.GetShadowSrvGpu());
    cmd->SetGraphicsRootShaderResourceView(3, m_MaterialTexels->GetGPUVirtualAddress());

    if (m_Pipeline.SupportsTrace) cmd->SetGraphicsRootShaderResourceView(4,traceAddress);
    const UINT lightWidth=static_cast<UINT>(width),lightHeight=static_cast<UINT>(height);
    std::vector<SceneLightRecord> lights;
    std::vector<Lighting::Rect> lightBounds;
    for (const auto& light:m_Scene.GetEntities()) {
        if (!light.Visible || !light.IsLight || light.Geometry!=Entity::Mesh::PointLight || light.LightIntensity<=0) continue;
        const float outerCos=std::cos(glm::radians(std::clamp(light.OuterSpotAngle,.1f,179.0f)*.5f));
        const float innerCos=std::cos(glm::radians(std::clamp(light.InnerSpotAngle,0.0f,light.OuterSpotAngle)*.5f));
        const float solidAngle=light.Spot ? 6.2831853f*(1-outerCos) : 12.5663706f;
        const float intensity=light.LightIntensity*(light.PhysicalUnits?.0001f/std::max(solidAngle,.0001f):1.0f);
        const auto position=light.Transform.Position;
        Lighting::Rect bounds=Lighting::FullRect(lightWidth,lightHeight);
        if(light.LightRange>0&&std::isfinite(light.LightRange)){
            std::array<Lighting::ClipPoint,8> corners{};
            const float radius=light.LightRange;
            for(unsigned i=0;i<8;++i){
                const glm::vec3 corner=position+glm::vec3(i&1?radius:-radius,i&2?radius:-radius,i&4?radius:-radius);
                const glm::vec4 clip=cameraClip*glm::vec4(corner,1);
                corners[i]={clip.x,clip.y,clip.z,clip.w};
            }
            bounds=Lighting::ProjectBounds(corners,lightWidth,lightHeight);
        }
        // Off-screen lights can still illuminate DDGI hits and bounce into the camera.
        lights.push_back({{position,intensity},{light.Color*(light.PhysicalUnits?TemperatureRGB(light.Kelvin):glm::vec3(1)),light.LightRange},
            {light.LightDirection,light.Spot?1.0f:0.0f},{innerCos,outerCos,0,0}});
        lightBounds.push_back(bounds);
    }
    const auto grid=Lighting::BuildTileLists(lightWidth,lightHeight,lightBounds);
    // Global power proxy for secondary ray next-event estimation. Keep the
    // raster tile lists separate: off-screen lights still affect ray hits.
    const auto linear=[](float channel){
        const double x=std::clamp(double(channel),0.0,1.0);
        return x<=.04045?x/12.92:std::pow((x+.055)/1.055,2.4);
    };
    std::vector<double> lightWeights;lightWeights.reserve(lights.size());
    for(const auto& light:lights){
        const double luminance=.2126*linear(light.color.x)+.7152*linear(light.color.y)+.0722*linear(light.color.z);
        const double solidAngle=light.direction.w>0?6.28318530718*(1.0-std::clamp(double(light.spot.y),-1.0,1.0)):12.56637061436;
        lightWeights.push_back(luminance*std::max(0.0,double(light.position.w))*solidAngle);
    }
    const auto alias=Lighting::BuildLightAliasTable(lightWeights);
    const UINT64 aliasOffset=32ull+sizeof(SceneLightRecord)*lights.size();
    const UINT64 tileOffset=aliasOffset+sizeof(Lighting::LightAliasEntry)*alias.size();
    const UINT64 indexOffset=tileOffset+sizeof(Lighting::Tile)*grid.tiles.size();
    const UINT64 totalBytes=indexOffset+sizeof(uint32_t)*grid.indices.size();
    if(totalBytes>0xfffffff0ull)throw std::runtime_error("Light buffer exceeds raw GPU address range");
    const UINT pointCount=static_cast<UINT>(lights.size());
    const std::array<uint32_t,8> lightHeader={pointCount,grid.columns,grid.rows,Lighting::TileSize,
        static_cast<UINT>(m_SceneRect.left),static_cast<UINT>(m_SceneRect.top),static_cast<UINT>(tileOffset),static_cast<UINT>(indexOffset)};
    auto& upload=m_lightUploads[viewId][m_DX12->GetFrameIndex()];
    if(!upload.buffer||upload.buffer->GetDesc().Width<totalBytes){
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=(totalBytes+65535ull)&~65535ull;desc.Height=1;desc.DepthOrArraySize=1;desc.MipLevels=1;
        desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(upload.buffer&&upload.mapped)upload.buffer->Unmap(0,nullptr);
        upload.mapped=nullptr;
        if(FAILED(m_DX12->GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,IID_PPV_ARGS(upload.buffer.ReleaseAndGetAddressOf()))))throw std::runtime_error("Light buffer allocation failed");
        const D3D12_RANGE noRead{0,0};
        if(FAILED(upload.buffer->Map(0,&noRead,reinterpret_cast<void**>(&upload.mapped))))throw std::runtime_error("Light buffer map failed");
    }
    std::memcpy(upload.mapped,lightHeader.data(),sizeof(lightHeader));
    if(!lights.empty())std::memcpy(upload.mapped+32,lights.data(),lights.size()*sizeof(SceneLightRecord));
    if(!alias.empty())std::memcpy(upload.mapped+aliasOffset,alias.data(),alias.size()*sizeof(Lighting::LightAliasEntry));
    std::memcpy(upload.mapped+tileOffset,grid.tiles.data(),grid.tiles.size()*sizeof(Lighting::Tile));
    if(!grid.indices.empty())std::memcpy(upload.mapped+indexOffset,grid.indices.data(),grid.indices.size()*sizeof(uint32_t));
    cmd->SetGraphicsRootShaderResourceView(DX12Pipeline::kSceneLightsRootSlot,upload.buffer->GetGPUVirtualAddress());
    m_renderCounters.activeLights=lights.size();m_renderCounters.lightReferences=grid.indices.size();
    m_renderCounters.lightGridFullScan=grid.fullScan?1:0;
    const auto ddgiTiming=beginGpu("GI irradiance probes");
    // A compact room/test scene can fit completely inside one GI volume.
    // In that case anchor to its bounds, even if the viewer stands outside.
    // Large scenes retain camera-relative coverage.
    glm::vec3 giCenter=cameraPosition;
    if(m_DDGI.settings.enabled && traceAddress && !items.empty()){
        glm::vec3 lo(1e20f),hi(-1e20f);
        bool compact=true;
        for(const auto& item:items){
            if(item.bounds.alwaysVisible){compact=false;break;}
            lo=glm::min(lo,item.bounds.min);hi=glm::max(hi,item.bounds.max);
        }
        const float spacing=std::clamp(m_DDGI.settings.spacing,.25f,20.0f);
        const glm::vec3 span=glm::vec3(15,7,15)*spacing;
        if(compact&&glm::all(glm::greaterThanEqual(hi,lo))&&
            glm::all(glm::lessThanEqual(hi-lo,span-glm::vec3(spacing*.5f))))
            giCenter=(lo+hi)*.5f;
    }
    // A moving or edited local light must not leave the old irradiance
    // history alive for dozens of frames. A stable signature is independent
    // of camera-dependent tile list construction.
    uint64_t giLightSignature=14695981039346656037ull;
    const auto* lightBytes=reinterpret_cast<const unsigned char*>(lights.data());
    for(size_t i=0;i<lights.size()*sizeof(SceneLightRecord);++i){
        giLightSignature^=lightBytes[i];giLightSignature*=1099511628211ull;
    }
    const bool ddgiActive=m_DDGI.Update(m_DX12->GetDevice(),cmd,m_DX12->GetFrameIndex(),viewId,
        traceAddress,instances,giCenter,glm::vec4(-lightDir,0),lightColor,m_IBLIntensity,atmosphere,
        upload.buffer->GetGPUVirtualAddress(),m_Shadows.GetShadowResource(),giLightSignature);
    if(ddgiActive){
        m_Pipeline.Bind(cmd);m_DDGI.Bind(cmd,viewId);
        cmd->SetGraphicsRootShaderResourceView(DX12Pipeline::kAtmosphereRootSlot,atmosphere);
        cmd->SetGraphicsRootShaderResourceView(3,m_MaterialTexels->GetGPUVirtualAddress());
        if(m_Pipeline.SupportsTrace)cmd->SetGraphicsRootShaderResourceView(4,traceAddress);
        cmd->SetGraphicsRootShaderResourceView(DX12Pipeline::kSceneLightsRootSlot,upload.buffer->GetGPUVirtualAddress());
    }
    else {
        auto fallback=m_Shadows.GetShadowSrvGpu();fallback.ptr+=m_DX12->GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        cmd->SetGraphicsRootDescriptorTable(8,fallback);cmd->SetGraphicsRootShaderResourceView(9,0);
    }
    // Explicitly rebind the authoritative view sunlight after all compute
    // and descriptor-heap switches. Root constants are captured in the GPU
    // command list and cannot be changed by later CPU upload writes.
    m_Pipeline.BindSun(cmd,glm::vec4(-lightDir,sunSinHalfAngle),lightColor);
    endGpu(ddgiTiming);
    const glm::vec4 cameraView = m_Camera.IsOrthographic()
        ? glm::vec4(-m_Camera.GetForward(), 0.0f)
        : glm::vec4(m_Camera.GetPosition(), 1.0f);
    struct InstanceTransform {glm::mat4 model,normal,previousClip;};
    static_assert(sizeof(InstanceTransform)==192);
    constexpr size_t maxInstances=2048;
    struct SurfaceBatch {
        const DX12Mesh* mesh=nullptr;
        FrameCB constants{};
        FrameCB key{};
        D3D12_GPU_VIRTUAL_ADDRESS surface=0;
        bool twoSided=false;
        std::vector<InstanceTransform> transforms;
    } batch;
    const auto drawSingle=[&](const DX12Mesh& mesh,const FrameCB& constants,D3D12_GPU_VIRTUAL_ADDRESS surface,bool twoSided){
        bindConstants(constants);
        cmd->SetGraphicsRootShaderResourceView(5,surface);
        if(twoSided)m_Pipeline.BindTwoSided(cmd);
        else cmd->SetPipelineState(m_Pipeline.GetPSO());
        ++m_renderCounters.surfaceDraws;
        m_renderCounters.surfaceTriangles+=mesh.GetIndexCount()/3;
        mesh.Draw(cmd);
    };
    const auto flushBatch=[&]{
        if(batch.transforms.empty())return;
        if(batch.transforms.size()==1){
            drawSingle(*batch.mesh,batch.constants,batch.surface,batch.twoSided);
        }else{
            const auto count=static_cast<UINT>(batch.transforms.size());
            const UINT bytes=count*static_cast<UINT>(sizeof(InstanceTransform));
            const D3D12_VERTEX_BUFFER_VIEW vb{uploadBytes(batch.transforms.data(),bytes),bytes,sizeof(InstanceTransform)};
            bindConstants(batch.constants);
            cmd->SetGraphicsRootShaderResourceView(5,batch.surface);
            m_Pipeline.BindInstanced(cmd,batch.twoSided);
            ++m_renderCounters.surfaceDraws;
            m_renderCounters.surfaceTriangles+=std::size_t(batch.mesh->GetIndexCount()/3)*count;
            batch.mesh->DrawInstanced(cmd,vb,count);
        }
        batch.transforms.clear();batch.mesh=nullptr;
    };
    m_renderCounters.visible=visitVisible(cameraClip,[&](const Entity& entity,const glm::mat4& model) {
        FrameCB constants{
            glm::transpose(model), viewProj, lightVP, glm::inverse(model),
            glm::vec4(entity.Color, 1.0f), glm::vec4(lightDir, sunSinHalfAngle), lightColor,
            cameraView, glm::vec4(entity.Roughness, entity.Metallic, atmosphereAltitude, skyStyle),
            glm::vec4(entity.Asphalt ? 1.0f : 0.0f, entity.Wetness, entity.TextureScale, 0.0f),
            {}, {1.0f, 1.0f, 0.0f, 0.0f}, {}, renderOptions, lampLeft, lampRight, lampDirection,
            glm::vec4(cameraPosition, m_ShadowsEnabled ? 1.0f : 0.0f), glm::vec4(cameraForward, environment), reflectionCarInverse, {m_MaterialDetailOffset,traceAddress ? 1u : 0u,pointCount,m_Scene.HasDaylightLook() ? 1u : 0u},
        };
        // TemporalControls lives at the END of FrameCB, not the next aggregate
        // field (Foliage). Do not corrupt alpha testing or leaf transmission.
        constants.TemporalControls={float(history.jitterIndex % TemporalJitterSamples),jitterEnabled?1.f:0.f,0,0};

        if(entity.RenderId){
            const MotionObject state{model,entity.EditorMesh,entity.Geometry,entity.HiddenCarParts};
            if(historyValid){
                const auto old=history.objects.find(entity.RenderId);
                if(old!=history.objects.end() && old->second.mesh==state.mesh && old->second.geometry==state.geometry && old->second.hidden==state.hidden)
                    constants.PreviousClip=glm::transpose(glm::transpose(history.previous)*old->second.model);
            }
            nextObjects.insert_or_assign(entity.RenderId,state);
        }
        bool twoSidedMaterial = false;
        constants.EnvironmentControls={float(m_FilamentSpecularOffset),m_IBLIntensity,m_IBLRotation,m_MaterialPreviewLighting ? 1.0f : (m_LegacyPBR ? -1.0f : 0.0f)};
        constants.AtmosphereControls={atmosphereMode,atmosphereAltitude,observerAltitude,m_SunContactShadows?1.0f:0.0f};
        const int giDebug=m_DDGI.settings.debug;
        constants.DDGIControls={ddgiActive?std::clamp(m_DDGI.settings.intensity,0.0f,4.0f):0.0f,
            ddgiActive&&giDebug>=1&&giDebug<=4?float(giDebug):0.0f,ddgiActive?1.0f:0.0f,ddgiActive?m_DDGI.HistoryConfidence(viewId):0.0f};
        auto surfaceBuffer = m_MaterialTexels->GetGPUVirtualAddress();
        const auto drawSurface = [&](const DX12Mesh& mesh) {
            if (entity.VertexAlbedo) constants.MaterialFlags.x=float(uint32_t(constants.MaterialFlags.x)|16u);
            constants.Emission.w = static_cast<float>(m_AsphaltDetailOffset);
            // Preserve the original order: only adjacent, fully compatible
            // opaque draws can share a draw. Transparent/car sections retain
            // their original path (including per-section shell behavior).
            if(!m_EnableInstancing || constants.Color.a<1.0f ||
               entity.Geometry==Entity::Mesh::BMW2002 || !mesh.GetIndexCount()){
                flushBatch();drawSingle(mesh,constants,surfaceBuffer,twoSidedMaterial);return;
            }
            FrameCB key=constants;
            key.Model=glm::mat4(1);key.NormalMatrix=glm::mat4(1);key.PreviousClip=glm::mat4(0);
            if(batch.mesh!=&mesh||batch.surface!=surfaceBuffer||batch.twoSided!=twoSidedMaterial||
               batch.transforms.size()>=maxInstances||std::memcmp(&batch.key,&key,sizeof(key))!=0){
                flushBatch();
                batch.mesh=&mesh;batch.surface=surfaceBuffer;batch.twoSided=twoSidedMaterial;
                batch.key=key;batch.constants=constants;
            }
            batch.transforms.push_back({model,glm::transpose(constants.NormalMatrix),glm::transpose(constants.PreviousClip)});
        };
        const auto bindMaterial = [&](const MaterialAsset& material, glm::vec3 tint) {
            surfaceBuffer = m_MaterialTexels->GetGPUVirtualAddress();
            constants.PbrControls = {material.Reflectance,material.AmbientOcclusion,material.EmissiveIntensity,material.Anisotropy};
            constants.DetailControls = {material.DetailScale,material.DetailAlbedoStrength,material.DetailNormalStrength,material.CoatNormalStrength};
            constants.AnisotropyControls = {material.AnisotropyRotation,0,0,0};
            constants.SurfaceMapControls = {material.normalStrength,material.roughnessContrast,material.roughnessFloor,0};
            constants.Corrosion.x = std::clamp(material.rustAmount,0.0f,1.0f);
            constants.Corrosion.y = m_PalmShowcaseMode ? 1.0f : 0.0f;
            // Byte address of the per-layer normal atlas, split like Finish.x
            // so it stays exact in a float constant.
            constants.Corrosion.z = static_cast<float>(m_MaterialNormalOffset >> 12u);
            constants.Corrosion.w = static_cast<float>(m_MaterialNormalOffset & 4095u);
            constants.Foliage = {0.0f, glm::clamp(material.LeafTransmission, 0.0f, 1.0f), 0.0f, 0.0f};
            constants.MaterialFlags = {float((material.TwoSided ? 1 : 0) | (material.VertexCoverage ? 2 : 0) |
                (!material.metallicTexture.empty() ? 4 : 0) | (material.Shell ? 32 : 0)), 0.0f, 0.0f, 0.0f};
            twoSidedMaterial = material.TwoSided;
            constants.Color = glm::vec4(material.Color * tint, material.Opacity);
            constants.Material.x = material.Roughness;
            constants.Material.y = material.Metallic;
            constants.SurfaceControls = {material.Asphalt ? 1.0f : 0.0f, material.Wetness, material.TextureScale,
                material.Lens ? 1.0f : 0.0f};
            constants.Emission = glm::vec4(material.Emission, 0.0f);
            constants.TextureTransform = material.UVTransform;
            constants.Finish = {material.UseAlbedo ? static_cast<float>(material.AlbedoLayer) : 0.0f,
                material.ClearCoat, material.CoatRoughness, 0.0f};
            if (material.UseAlbedo && material.AlbedoLayer == 65535 && m_ForestGroundOffset) {
                constants.Finish.x = -static_cast<float>(m_ForestGroundOffset >> 12u);
                constants.MaterialFlags.w = static_cast<float>(m_ForestGroundOffset & 4095u);
            }
            if (material.UseAlbedo && m_HornbeamSurfaceOffset &&
                material.AlbedoLayer >= 65529 && material.AlbedoLayer <= 65532) {
                const UINT slot = 65532u - material.AlbedoLayer;
                const UINT slotStride = m_HornbeamMapStrideBytes ? 3u*m_HornbeamMapStrideBytes : 3145728u;
                const UINT baseByte = m_HornbeamSurfaceOffset + slot*slotStride;
                constants.Finish.x = -static_cast<float>(baseByte >> 12u);
                constants.MaterialFlags.w = static_cast<float>(baseByte & 4095u);
                constants.Finish.w = m_HornbeamHD ? -2.0f : (m_HornbeamBaked ? -1.3333f : -0.75f);
                constants.MaterialFlags.y = static_cast<float>(m_HornbeamResolution);
                constants.MaterialFlags.z = static_cast<float>(slot + 1u);
                constants.Foliage = {glm::clamp(material.AlphaCutoff,0.0f,1.0f),
                    glm::clamp(material.LeafTransmission,0.0f,1.0f),
                    static_cast<float>(std::clamp(material.RoughnessChannel,0,4)),
                    static_cast<float>(std::clamp(material.OcclusionChannel,0,4))};
            }
            if (material.UseAlbedo && m_PineSurfaceOffset &&
                (material.AlbedoLayer == 65534 || material.AlbedoLayer == 65533)) {
                const bool leaves = material.AlbedoLayer == 65534;
                const UINT baseByte = m_PineSurfaceOffset + (leaves ? 0u : 2097152u);
                constants.Finish.x = -static_cast<float>(baseByte >> 12u);
                constants.MaterialFlags.w = static_cast<float>(baseByte & 4095u);
                if (leaves) constants.Finish.w = -0.3333f;
            }
            if (const auto* maps = SurfaceFor(material)) {
                surfaceBuffer = maps->resource->GetGPUVirtualAddress();
                constants.MaterialFlags.x += 8.0f;
                constants.AnisotropyControls.y = float((!material.coatNormalTexture.empty() ? 1 : 0) |
                    (!material.detailNormalTexture.empty() ? 2 : 0) | (!material.detailAlbedoTexture.empty() ? 4 : 0));
                constants.SurfaceMapControls.w = maps->offset == 0 ? 1.0f : 0.0f;
                constants.Finish.x = -float(std::max(1u,maps->offset >> 12));
                constants.Finish.w = -2;
                constants.MaterialFlags.y = float(maps->size);
                constants.MaterialFlags.z = 1;
                constants.MaterialFlags.w = float(maps->offset & 4095);
                constants.Foliage = {material.AlphaCutoff,material.LeafTransmission,float(material.RoughnessChannel),float(material.OcclusionChannel)};
            }
        };
        if (entity.Geometry == Entity::Mesh::BMW2002) {
            for (bool translucent : {false, true}) {
                for (size_t slot = 0; slot < m_BMWMaterials.size(); ++slot) {
                    const auto& material = sectionMaterial(entity, slot);
                    if ((material.Opacity < 1.0f) != translucent) continue;
                    bindMaterial(material, entity.Color);
                    if(m_BMWMaterials[slot].BodyPaint)
                        constants.MaterialFlags.x=float(uint32_t(constants.MaterialFlags.x)|64u);
                    if (!(uint32_t(constants.MaterialFlags.x) & 8u)) constants.Finish.w = static_cast<float>(m_BMWMaterials[slot].NormalMap);
                    if (m_BMWMaterials[slot].Headlight) {
                        if (!m_Headlights || m_SunsetReferenceLighting) constants.Emission = {};
                        else if (m_PalmShowcaseMode) {
                            constants.Emission = glm::vec4(0.92f,0.61f,0.32f,0);
                            constants.SurfaceControls.w = 1.0f;
                        }
                    }
                    eachVisiblePart(entity,slot,drawSurface);
                }
            }
        } else {
            if (m_Scene.HasDaylightLook() && entity.Material < 0) {
                if (entity.Name.starts_with("Parking stripe")) constants.SurfaceControls.x = -1.0f;
                if (entity.Name.starts_with("Concrete")) constants.SurfaceControls.x = -2.0f;
            }
            if (entity.Material >= 0) bindMaterial(m_Materials[entity.Material], glm::vec3(1.0f));
            drawSurface(meshFor(entity));
        }
    });
    flushBatch();
    m_DDGI.End(cmd,viewId);
    m_DX12->BindSceneRenderTargets(); // legacy auxiliary PSOs keep two MRTs
    endGpu(geometryTiming);
    const auto auxiliaryTiming=beginGpu("Auxiliary renderers");
    // ===== GTA VI kiterjesztett renderelők =====
    // Terep (tesszellált patch, 4 réteg splat)
    if (m_TerrainEnabled && m_TerrainRenderer.IsInitialized()) {
        m_TerrainRenderer.Render(cmd, cameraPosition, viewProj,
            pages[pageIndex].buffer->GetGPUVirtualAddress() + cursor);
    }
    // Növényzet (fák, fű)
    if (m_VegetationEnabled) {
        m_VegetationRenderer.Update(m_DX12->GetDevice(), cmd, m_TotalTime, viewProj);
        m_VegetationRenderer.RenderTrees(cmd, cameraPosition,
            pages[pageIndex].buffer->GetGPUVirtualAddress() + cursor);
        m_VegetationRenderer.RenderGrass(cmd, cameraPosition,
            pages[pageIndex].buffer->GetGPUVirtualAddress() + cursor);
    }
    // SSAO pass (scene AO, napfény feletti réteg)
    if (m_SSAOEnabled && m_SSAORenderer.IsInitialized()) {
        // Szükséges: depth SRV és view mátrix
        m_SSAORenderer.Render(cmd,
            m_Camera.GetProjectionMatrix(),
            m_Camera.GetViewMatrix(),
            m_TotalTime);
        // Visszaállítjuk a fő SceneColor + SceneGeometry + Depth render targeteket!
        m_DX12->BindSceneRenderTargets();
        cmd->RSSetViewports(1, &viewport);
        cmd->RSSetScissorRects(1, &m_SceneRect);
    }
    // Város (aszfalt, épületek, neon, utcai fények)
    if (m_CityEnabled && m_CityRenderer.IsInitialized()) {
        m_CityRenderer.Update(m_TotalTime);
        m_CityRenderer.Render(cmd, viewProj, cameraPosition,
            m_SceneSunDir, m_SceneSunColor);
    }
    // Partikulák (eső, füst, szikra)
    if (m_ParticlesEnabled && m_ParticleRenderer.IsInitialized()) {
        m_ParticleRenderer.Update(lastDt, cameraPosition);
        m_ParticleRenderer.Render(cmd, viewProj, cameraPosition,
            m_SceneSunDir, m_SceneSunColor);
    }
    // Óceán (Gerstner + FBM hullámok, foam, SSS) – az ég után, de a tonemapping előtt
    if (m_OceanEnabled) {
        m_DX12->BindSceneRenderTargets(true,false); // ocean PSO retains its five MRTs
        m_OceanRenderer.SetTime(m_TotalTime); // shared simulation clock, not one increment per viewport
        m_OceanRenderer.Render(cmd, viewProj, cameraPosition,
            pages[pageIndex].buffer->GetGPUVirtualAddress() + cursor,
            m_SceneSunDir, m_SceneSunColor,
            lightColor.w,
            m_DX12->GetFrameIndex(), viewId, atmosphere,
            glm::vec4(physicalSky?1.0f:0.0f,atmosphereAltitude,m_IBLIntensity,sunSinHalfAngle),
            m_Shadows,lightVP,m_ShadowsEnabled);
        m_DX12->BindSceneRenderTargets();
    }
    // ===========================================
    endGpu(auxiliaryTiming);
    const auto postTiming=beginGpu("Resolve and display");
    m_DX12->ResolveSceneColor();
    // Screen-space global illumination gather (Lumen-style): blends the
    // short-range ray traced irradiance around the viewpoint with the
    // long-range probe volume, temporally denoises it using the motion
    // vectors and composites the result into the scene colour.
    if(ddgiActive&&m_DDGI.settings.debug==0&&m_DDGI.ScreenReady()&&m_Pipeline.SupportsTrace&&traceAddress){
        const auto giTiming=beginGpu("GI screen gather");
        DX12DDGI::ScreenInputs screen{};
        screen.color=m_DX12->GetSceneColorOutput();
        screen.geometry=m_DX12->GetSceneGeometry();
        screen.motion=m_DX12->GetSceneMotion();
        screen.albedo=m_DX12->GetSceneAlbedo();
        screen.probeContribution=m_DX12->GetSceneGIProbe();
        screen.diffuseResponse=m_DX12->GetSceneGIResponse();
        screen.tlas=traceAddress;
        screen.materials=m_DDGI.MaterialsAddress(viewId);
        screen.lights=upload.buffer->GetGPUVirtualAddress();
        screen.atmosphere=atmosphere;
        screen.sun={-lightDir,float(m_DX12->GetFrameIndex())};
        screen.sunColor=lightColor;
        screen.traceMax=2.5f;
        screen.reset=(!historyValid||lightingCut)?1.0f:0.0f;
        screen.intensity=m_DDGI.settings.intensity;
        screen.msaaSamples=m_DX12->GetSceneSampleCount();
        screen.width=static_cast<UINT>(width);
        screen.height=static_cast<UINT>(height);
        screen.left=m_SceneRect.left;
        screen.top=m_SceneRect.top;
        screen.clipToWorld=glm::inverse(viewProj);
        if(m_DDGI.CompositeGI(m_DX12->GetDevice(),cmd,m_DX12->GetFrameIndex(),viewId,screen))
            m_DX12->CopyIntoSceneOutput(m_DDGI.Output(viewId));
        cmd->RSSetViewports(1,&viewport);
        cmd->RSSetScissorRects(1,&m_SceneRect);
        endGpu(giTiming);
    }
    // Temporal accumulation runs on the resolved colour plus the motion vectors
    // written by the surface pass. Its result replaces the scene colour so the
    // tone mapper keeps a single, aliasing-free input.
    if (m_TAAEnabled) {
        if (auto* sceneOutput = m_DX12->GetSceneColorOutput()) {
            const auto desc = sceneOutput->GetDesc();
            auto& taa = m_TAAViews[viewId];
            if (taa.Init(m_DX12->GetDevice(),static_cast<UINT>(desc.Width),static_cast<UINT>(desc.Height),
                         m_DX12->GetFrameIndex(),sceneOutput,m_DX12->GetSceneMotion(),m_DX12->GetSceneGeometry()) &&
                taa.Render(cmd,{static_cast<float>(m_SceneRect.left),static_cast<float>(m_SceneRect.top)},
                    {width,height},!historyValid||lightingCut,stationaryView,sceneSamples>1?.055f:.08f)) {
                m_DX12->CopyIntoSceneOutput(taa.Output());
            }
        }
        cmd->RSSetViewports(1, &viewport);
        cmd->RSSetScissorRects(1, &m_SceneRect);
    }
    m_DX12->BindMainRenderTarget();
    // Immutable view-level inputs for the coat SSR environment replacement.
    FrameCB postEnvironment{};
    postEnvironment.Material={0,0,atmosphereAltitude,skyStyle};
    postEnvironment.RenderOptions=renderOptions;
    postEnvironment.ShadowCameraForward=glm::vec4(cameraForward,environment);
    postEnvironment.Corrosion.y=m_PalmShowcaseMode?1.0f:0.0f;
    postEnvironment.EnvironmentControls={float(m_FilamentSpecularOffset),m_IBLIntensity,m_IBLRotation,m_MaterialPreviewLighting?1.0f:(m_LegacyPBR?-1.0f:0.0f)};
    postEnvironment.AtmosphereControls={atmosphereMode,atmosphereAltitude,observerAltitude,0};
    m_Pipeline.DrawToneMap(cmd, m_DX12->GetSceneColorSrvHeap(), viewProj,
        {viewport.TopLeftX, viewport.TopLeftY, width, height},
        {m_PhysicalCamera ? m_PhysicalCameraEV : m_ExposureEV,
            static_cast<float>(m_GraphicsProfile) + m_WhiteBalanceKelvin/100000.0f, 0.40f,
            (m_PalmShowcaseMode ? 3.0f : (m_GraphicsDemo ? 2.0f : 1.0f)) + 4.0f*float(m_ToneMapping)},
        glm::vec4(cameraPosition, m_Camera.IsOrthographic() ? 0.0f : 1.0f),
        glm::vec4(-lightDir,sunSinHalfAngle),skyLightColor,uploadConstants(postEnvironment),
        m_MaterialTexels->GetGPUVirtualAddress(),atmosphere,
        {m_SunsetReferenceLighting ? 0.12f : m_Bloom ? (m_GraphicsDemo ? 0.22f : 0.10f) : 0.0f,m_GBufferDebug>=2 ? -float(m_GBufferDebug) : (m_MotionDebug ? -1.0f : (m_MotionBlur && !m_SunsetReferenceLighting ? 0.5f : 0.0f)),
            m_EditorGrid.w > 0.5f ? m_EditorGrid.z : 0.0f});
    history={viewProj,cameraPosition,cameraForward,historyTime,historyStamp,true,history.jitterIndex,std::move(nextObjects),
        glm::vec4(lightDir,sunSinHalfAngle),lightColor,m_ShadowsEnabled};
    m_DX12->EndSceneComposite();
    endGpu(postTiming);
}


const Application::SurfaceBinding* Application::SurfaceFor(const MaterialAsset& material)
{
    const std::string albedoRef = material.UseAlbedo ? material.albedoTexture : std::string{};
    const bool hasStandaloneMaps = !albedoRef.empty() || !material.normalTexture.empty() ||
        !material.roughnessTexture.empty() || !material.metallicTexture.empty() || !material.occlusionTexture.empty() ||
        !material.coatNormalTexture.empty() || !material.detailNormalTexture.empty() || !material.detailAlbedoTexture.empty();
    if (material.surfacePack.empty() && !hasStandaloneMaps) return nullptr;

    const bool validPackSize = material.packSize == 1024 || material.packSize == 2048 || material.packSize == 4096;
    if (!material.surfacePack.empty() && (material.packSlot < 0 || !validPackSize)) return nullptr;
    const auto path = material.surfacePack.empty()
        ? material.File
        : (material.File.parent_path() / std::filesystem::u8path(material.surfacePack)).lexically_normal();
    std::string mapKey = albedoRef + "|" + material.normalTexture + "|" + material.roughnessTexture + "|" +
        material.metallicTexture + "|" + material.occlusionTexture + "|" + material.coatNormalTexture + "|" + material.detailNormalTexture + "|" + material.detailAlbedoTexture;
    const auto key = std::make_tuple(path, material.packSlot, material.packSize, mapKey);
    if (auto it = m_SurfaceBindings.find(key); it != m_SurfaceBindings.end()) return &it->second;

    // A legacy surfacePack already contains Albedo / Normal / ORM with their mip chains.
    // Keep that fast path when no individual map overrides are assigned.
    if (!hasStandaloneMaps && material.UseAlbedo) {
    const UINT size = material.packSize;
    const UINT stride = size == 1024u ? 5592448u : ((4u * ((4u * size * size - 1u) / 3u)) + 15u) & ~15u;
    const UINT bytes = stride * 3u;
    const uint64_t start = uint64_t(bytes) * material.packSlot;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || uint64_t(input.tellg()) < start + bytes) return nullptr;
    SurfaceBinding binding;
    binding.size = size;
    const auto stock = std::filesystem::path(PackagedPath(L"SzData/Renderer/BMWSunset", MYENGINE_BMW_ASSETS)) / "HornbeamSurface4K.bgra";
    std::error_code error;
    if (size == 4096 && material.packSlot < 4 && m_HornbeamResolution == size && std::filesystem::equivalent(path, stock, error)) {
        binding.resource = m_MaterialTexels;
        binding.offset = m_HornbeamSurfaceOffset + static_cast<UINT>(start);
    } else {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = bytes; desc.Height = 1; desc.DepthOrArraySize = 1; desc.MipLevels = 1; desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(m_DX12->GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&binding.resource)))) return nullptr;
        void* mapped{};
        if (FAILED(binding.resource->Map(0,nullptr,&mapped))) return nullptr;
        input.seekg(start);
        input.read(static_cast<char*>(mapped),bytes);
        binding.resource->Unmap(0,nullptr);
        if (!input) return nullptr;
    }
    return &m_SurfaceBindings.emplace(key,std::move(binding)).first->second;
    }

    struct RawMap { UINT width = 0, height = 0; std::vector<uint32_t> pixels; };
    const auto loadRaw = [&](const std::string& relative, RawMap& out) {
        if (relative.empty()) return true;
        const auto texturePath = (material.File.parent_path() / std::filesystem::u8path(relative)).lexically_normal();
        TextureImageBGRA image;
        if (!ReadTextureImageBGRA(texturePath,image)) return false;
        out.width=image.width; out.height=image.height; out.pixels=std::move(image.pixels);
        return true;
    };
    RawMap albedo, normal, roughness, metallic, occlusion, coatNormal, detailNormal, detailAlbedo;
    if (!loadRaw(albedoRef, albedo) || !loadRaw(material.normalTexture, normal) ||
        !loadRaw(material.roughnessTexture, roughness) || !loadRaw(material.metallicTexture, metallic) ||
        !loadRaw(material.occlusionTexture, occlusion) || !loadRaw(material.coatNormalTexture, coatNormal) ||
        !loadRaw(material.detailNormalTexture, detailNormal) || !loadRaw(material.detailAlbedoTexture, detailAlbedo)) return nullptr;

    UINT size = 0;
    const UINT requestedPackSize = material.surfacePack.empty() ? 0u : static_cast<UINT>(material.packSize);
    std::vector<uint8_t> packed;
    UINT packedStride = 0;
    if (!material.surfacePack.empty()) {
        size = requestedPackSize;
        packedStride = size == 1024u ? 5592448u : ((4u * ((4u * size * size - 1u) / 3u)) + 15u) & ~15u;
        const UINT64 bytes = UINT64(packedStride) * 3u;
        const UINT64 start = bytes * static_cast<UINT64>(material.packSlot);
        std::ifstream input(path,std::ios::binary|std::ios::ate);
        if (input && static_cast<UINT64>(input.tellg()) >= start + bytes) {
            packed.resize(static_cast<size_t>(bytes));
            input.seekg(static_cast<std::streamoff>(start));
            input.read(reinterpret_cast<char*>(packed.data()),static_cast<std::streamsize>(bytes));
            if (!input) packed.clear();
        }
    }
    if (packed.empty()) {
        const auto nextPowerOfTwo=[](UINT dimension) {
            UINT result=1;
            while (result<dimension && result<4096u) result<<=1u;
            return result;
        };
        size = std::max({1024u,nextPowerOfTwo(albedo.width),nextPowerOfTwo(albedo.height),
            nextPowerOfTwo(normal.width),nextPowerOfTwo(normal.height),nextPowerOfTwo(roughness.width),
            nextPowerOfTwo(roughness.height),nextPowerOfTwo(metallic.width),nextPowerOfTwo(metallic.height),
            nextPowerOfTwo(occlusion.width),nextPowerOfTwo(occlusion.height)});
    }
    if (size == 0) return nullptr;
    const UINT64 pixelCount = UINT64(size) * size;
    const UINT stride = size == 1024u ? 5592448u : static_cast<UINT>((16ull*(pixelCount-1u)/3u+19u)&~15ull);
    const UINT mapCount=(!material.coatNormalTexture.empty() || !material.detailNormalTexture.empty() || !material.detailAlbedoTexture.empty()) ? 6u : 3u;
    const UINT64 totalBytes = UINT64(stride) * mapCount;
    if (totalBytes > 1024ull * 1024 * 1024) return nullptr;

    std::array<std::vector<uint32_t>,6> base;
    base[0].assign(static_cast<size_t>(pixelCount),0xffffffffu);
    base[1].assign(static_cast<size_t>(pixelCount),0xff8080ffu);
    const uint32_t baseMetallic = static_cast<uint32_t>(std::lround(std::clamp(material.Metallic,0.0f,1.0f)*255.0f));
    base[2].assign(static_cast<size_t>(pixelCount),0xffff8000u | baseMetallic); // AO=1, roughness=0.5, metallic=material value.
    base[3].assign(static_cast<size_t>(pixelCount),0xff8080ffu);
    base[4].assign(static_cast<size_t>(pixelCount),0xff8080ffu);
    base[5].assign(static_cast<size_t>(pixelCount),0xff808080u);
    if (!packed.empty()) {
        for (UINT map=0;map<3;++map)
            std::memcpy(base[map].data(),packed.data()+size_t(packedStride)*map,static_cast<size_t>(pixelCount)*4);
    }
    if (!material.UseAlbedo) std::fill(base[0].begin(),base[0].end(),0xffffffffu);
    const auto sample = [size](const RawMap& source, UINT x, UINT y) {
        return source.pixels[(size_t(y)*source.height/size)*source.width+(size_t(x)*source.width/size)];
    };
    if (albedo.width) for (UINT y=0;y<size;++y) for (UINT x=0;x<size;++x) base[0][size_t(y)*size+x]=sample(albedo,x,y);
    if (normal.width) for (UINT y=0;y<size;++y) for (UINT x=0;x<size;++x) base[1][size_t(y)*size+x]=sample(normal,x,y);
    if (roughness.width || metallic.width || occlusion.width) {
        for (UINT y=0;y<size;++y) for (UINT x=0;x<size;++x) {
            uint32_t& mask=base[2][size_t(y)*size+x];
            if (roughness.width) mask=(mask&0xffff00ffu)|(((sample(roughness,x,y)>>16)&255u)<<8);
            if (metallic.width) mask=(mask&0xffffff00u)|((sample(metallic,x,y)>>16)&255u);
            if (occlusion.width) mask=(mask&0xff00ffffu)|(((sample(occlusion,x,y)>>16)&255u)<<16);
        }
    }

    if (coatNormal.width) for (UINT y=0;y<size;++y) for (UINT x=0;x<size;++x) base[3][size_t(y)*size+x]=sample(coatNormal,x,y);
    if (detailNormal.width) for (UINT y=0;y<size;++y) for (UINT x=0;x<size;++x) base[4][size_t(y)*size+x]=sample(detailNormal,x,y);
    if (detailAlbedo.width) for (UINT y=0;y<size;++y) for (UINT x=0;x<size;++x) base[5][size_t(y)*size+x]=sample(detailAlbedo,x,y);
    SurfaceBinding binding;
    binding.size = size;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = totalBytes; desc.Height = 1; desc.DepthOrArraySize = 1; desc.MipLevels = 1; desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(m_DX12->GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&binding.resource)))) return nullptr;
    uint8_t* mapped = nullptr;
    if (FAILED(binding.resource->Map(0,nullptr,reinterpret_cast<void**>(&mapped)))) return nullptr;
    std::memset(mapped,0,static_cast<size_t>(totalBytes));
    const auto srgbToLinear=[](float value) { return value<=0.04045f ? value/12.92f : std::pow((value+0.055f)/1.055f,2.4f); };
    const auto linearToSrgb=[](float value) { return value<=0.0031308f ? value*12.92f : 1.055f*std::pow(value,1.0f/2.4f)-0.055f; };
    const auto averageByte=[](uint32_t a,uint32_t b,uint32_t c,uint32_t d) {
        return ((a+b+c+d+2u)/4u);
    };
    for (UINT map=0;map<mapCount;++map) {
        uint8_t* mapBytes=mapped+size_t(stride)*map;
        std::memcpy(mapBytes,base[map].data(),static_cast<size_t>(pixelCount)*4);
        UINT previousSize=size;
        std::vector<uint32_t> previous=base[map];
        while (previousSize>1) {
            const UINT mipSize=previousSize/2;
            const UINT64 mipOffset=16ull*(pixelCount-UINT64(mipSize)*mipSize)/(3ull);
            uint8_t* destination=mapBytes+mipOffset;
            std::vector<uint32_t> current(size_t(mipSize)*mipSize);
            for (UINT y=0;y<mipSize;++y) for (UINT x=0;x<mipSize;++x) {
                const uint32_t p0=previous[size_t(y*2)*previousSize+x*2];
                const uint32_t p1=previous[size_t(y*2)*previousSize+x*2+1];
                const uint32_t p2=previous[size_t(y*2+1)*previousSize+x*2];
                const uint32_t p3=previous[size_t(y*2+1)*previousSize+x*2+1];
                uint32_t averaged=0xff000000u;
                if (map==0 || map==5) {
                    for (UINT shift : {0u,8u,16u}) {
                        const float linear=(srgbToLinear(float((p0>>shift)&255u)/255.0f)+srgbToLinear(float((p1>>shift)&255u)/255.0f)+
                            srgbToLinear(float((p2>>shift)&255u)/255.0f)+srgbToLinear(float((p3>>shift)&255u)/255.0f))*0.25f;
                        const UINT channel=static_cast<UINT>(std::lround(std::clamp(linearToSrgb(linear),0.0f,1.0f)*255.0f));
                        averaged|=channel<<shift;
                    }
                    averaged=(averaged&0x00ffffffu)|(averageByte(p0>>24,p1>>24,p2>>24,p3>>24)<<24);
                } else if (map==1 || map==3 || map==4) {
                    float nx=0,ny=0,nz=0;
                    for (uint32_t pixel : {p0,p1,p2,p3}) {
                        nx += float((pixel>>16)&255u)/127.5f-1.0f;
                        ny += float((pixel>>8)&255u)/127.5f-1.0f;
                        nz += float(pixel&255u)/127.5f-1.0f;
                    }
                    const float length=std::max(0.0001f,std::sqrt(nx*nx+ny*ny+nz*nz));
                    nx/=length; ny/=length; nz/=length;
                    const UINT red=static_cast<UINT>(std::lround((nx*0.5f+0.5f)*255.0f));
                    const UINT green=static_cast<UINT>(std::lround((ny*0.5f+0.5f)*255.0f));
                    const UINT blue=static_cast<UINT>(std::lround((nz*0.5f+0.5f)*255.0f));
                    averaged|=(red<<16)|(green<<8)|blue;
                } else {
                    for (UINT shift : {0u,8u,16u}) {
                        const UINT channel=averageByte((p0>>shift)&255u,(p1>>shift)&255u,(p2>>shift)&255u,(p3>>shift)&255u);
                        averaged|=channel<<shift;
                    }
                }
                current[size_t(y)*mipSize+x]=averaged;
            }
            std::memcpy(destination,current.data(),current.size()*4);
            previous=std::move(current); previousSize=mipSize;
        }
    }
    binding.resource->Unmap(0,nullptr);
    return &m_SurfaceBindings.emplace(key,std::move(binding)).first->second;
}

std::vector<Application::BMWSlotInfo> Application::EditorBMWSlots(const std::vector<int>& overrides) const
{
    std::vector<BMWSlotInfo> result;
    for (size_t i = 0; i < m_BMWMaterials.size(); ++i) {
        const auto& section = m_BMWMaterials[i];
        const auto& material = m_Materials[i < overrides.size() && overrides[i] >= 0 ? overrides[i] : section.Material];
        const auto file = material.File.parent_path().filename() == "BMW"
            ? std::filesystem::path("BMW") / material.File.filename() : material.File.filename();
        unsigned parts = 0;
        for (size_t p = 0; p < section.Parts.size(); ++p)
            if (section.Parts[p].GetIndexCount()) parts |= 1u << p;
        result.push_back({parts, material.Name, file});
    }
    return result;
}

int Application::TemporaryEditorMaterial(const MaterialAsset& material)
{
    if (m_editorPreviewIndex < 0) {
        m_editorPreviewIndex = static_cast<int>(m_Materials.size());
        m_Materials.emplace_back();
    }
    m_Materials[m_editorPreviewIndex] = material;
    return m_editorPreviewIndex;
}

int Application::ResolveEditorMaterial(const std::filesystem::path& path, const MaterialAsset* preview)
{
    MaterialAsset material;
    if (preview) material = *preview;
    else {
        material.File = path;
        if (!ReadMaterialAsset(material)) return -1;
    }
    material.File = path;
    for (size_t i = 0; i < m_Materials.size(); ++i) {
        if (static_cast<int>(i) == m_editorPreviewIndex || m_Materials[i].File != path) continue;
        m_Materials[i] = std::move(material);
        return static_cast<int>(i);
    }
    m_Materials.push_back(std::move(material));
    return static_cast<int>(m_Materials.size()-1);
}

void Application::ResizeEditorView(UINT width, UINT height)
{
    m_DX12->ResizeOffscreen(width,height);
    m_viewHistory.clear();
}

void Application::SetEditorSampleCount(UINT count)
{
    const UINT requested=count;
    count=m_DX12->GetSupportedSampleCount(count);
    std::cout << "[MSAA] Requested " << requested << "x, active " << count << "x\n";
    if (count == m_DX12->GetSceneSampleCount()) return;
    m_DX12->SetSceneSampleCount(count);
    DX12Pipeline replacement;
    if (!replacement.Create(m_DX12->GetDevice(), m_DX12->GetSceneSampleCount()))
        throw std::runtime_error("Could not rebuild the editor pipeline for the requested MSAA level.");
    m_Pipeline = std::move(replacement);
    m_viewHistory.clear();
}

void Application::RenderEditorView(ID3D12GraphicsCommandList* command, UINT frame, UINT width, UINT height,
    D3D12_CPU_DESCRIPTOR_HANDLE output, const glm::mat4& viewProjection, glm::vec3 position,
    glm::vec3 forward, float fov, bool orthographic, glm::vec4 editorGrid, UINT viewId)
{
    const auto now = std::chrono::steady_clock::now();
    if (m_LastEditorTick.time_since_epoch().count() != 0) {
        const float dt = std::chrono::duration<float>(now - m_LastEditorTick).count();
        const float clampedDt = glm::clamp(dt, 0.0001f, 0.05f);
        m_TotalTime += clampedDt;
        if (!m_HasEditorRenderTime) m_RenderTime += clampedDt;
        m_FrameRate = 1.0f / clampedDt;
    }
    m_LastEditorTick = now;
    if (m_HasEditorRenderTime) m_RenderTime = m_EditorRenderTime;
    if(m_ComparisonFreeze){m_TotalTime=0.0f;m_RenderTime=0.0f;}
    m_Camera.SetAspectRatio(static_cast<float>(width)/height);
    m_Camera.SetView(position,forward,fov);
    m_Camera.SetOrthographic(orthographic);
    m_Camera.SetPosition(position);
    m_EditorGrid = m_PlayMode ? glm::vec4(0.0f) : editorGrid;
    m_ExternalViewProjection=viewProjection;
    m_SceneRect={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
    if(m_DX12->SelectOffscreenView(viewId,width,height,frame))m_viewHistory.erase(viewId);
    m_DX12->BeginOffscreen(command,frame,output);
    DrawScene(command,viewId);
}
void Application::DrawMaterialInspector(MaterialAsset& material, std::string& status)
{
    char nameBuffer[128]{};
    strncpy(nameBuffer, material.Name.c_str(), sizeof(nameBuffer) - 1);
    if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer)) && nameBuffer[0]) material.Name = nameBuffer;
    ImGui::TextDisabled("Shader  SzEngine Next / Photorealistic PBR");
    if (material.File.has_filename()) {
        ImGui::TextDisabled("Path: %s", material.File.filename().string().c_str());
    }

    // Preset selector quick apply
    if (ImGui::BeginCombo("Preset Templates", "Select to Apply Preset...")) {
        struct MatPreset { const char* label; glm::vec3 col; float r; float m; float trans; float cut; bool ts; bool vc; float coat; float coatR; bool asp; };
        static const MatPreset presets[] = {
            {"Leaf / Foliage", {0.18f, 0.42f, 0.08f}, 0.58f, 0.0f, 0.45f, 0.333f, true, true, 0.0f, 0.16f, false},
            {"Wet Asphalt",    {0.07f, 0.07f, 0.08f}, 0.75f, 0.0f, 0.0f, 0.333f, false, false, 0.0f, 0.16f, true},
            {"Car Paint (ClearCoat)", {0.05f, 0.22f, 0.65f}, 0.15f, 0.0f, 0.0f, 0.333f, false, false, 0.95f, 0.04f, false},
            {"Chrome / Metal", {0.85f, 0.85f, 0.88f}, 0.12f, 1.0f, 0.0f, 0.333f, false, false, 0.0f, 0.16f, false},
            {"Brushed Metal",  {0.65f, 0.65f, 0.67f}, 0.42f, 0.95f, 0.0f, 0.333f, false, false, 0.0f, 0.16f, false},
            {"Gold",           {1.00f, 0.78f, 0.28f}, 0.18f, 1.0f, 0.0f, 0.333f, false, false, 0.0f, 0.16f, false},
            {"Glass / Window", {0.95f, 0.95f, 0.98f}, 0.02f, 0.0f, 0.0f, 0.05f, false, false, 1.0f, 0.02f, false},
            {"Rough Concrete", {0.48f, 0.47f, 0.46f}, 0.88f, 0.0f, 0.0f, 0.333f, false, false, 0.0f, 0.16f, false},
            {"Rubber",         {0.12f, 0.12f, 0.12f}, 0.82f, 0.0f, 0.0f, 0.333f, false, false, 0.0f, 0.16f, false},
            {"Emissive Lamp",  {1.00f, 0.90f, 0.70f}, 0.30f, 0.0f, 0.0f, 0.333f, false, false, 0.0f, 0.16f, false}
        };
        for (const auto& pr : presets) {
            if (ImGui::Selectable(pr.label)) {
                material.Color = pr.col;
                material.Roughness = pr.r;
                material.Metallic = pr.m;
                material.LeafTransmission = pr.trans;
                material.AlphaCutoff = pr.cut;
                material.TwoSided = pr.ts;
                material.VertexCoverage = pr.vc;
                material.ClearCoat = pr.coat;
                material.CoatRoughness = pr.coatR;
                material.Asphalt = pr.asp;
                if (std::string(pr.label).find("Glass") != std::string::npos) {
                    material.Opacity = 0.25f;
                    material.Lens = true;
                }
                if (std::string(pr.label).find("Lamp") != std::string::npos) {
                    material.Emission = pr.col * 5.0f;
                }
            }
        }
        ImGui::EndCombo();
    }

    if (ImGui::CollapsingHeader("Surface", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("Asphalt", &material.Asphalt);
        ImGui::SliderFloat("Opacity", &material.Opacity, 0.0f, 1.0f);
        ImGui::SliderFloat("Metallic", &material.Metallic, 0.0f, 1.0f);
        float smoothness = 1.0f - material.Roughness;
        if (ImGui::SliderFloat("Smoothness", &smoothness, 0.0f, 0.98f))
            material.Roughness = 1.0f - smoothness;
        ImGui::SliderFloat("Roughness", &material.Roughness, 0.02f, 1.0f);
    }
    if (ImGui::CollapsingHeader("Surface Inputs", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::ColorEdit3("Base Color", &material.Color.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
        ImGui::ColorEdit3("Emission", &material.Emission.x, ImGuiColorEditFlags_HDR);

        // Foliage / Leaf Controls
        ImGui::SeparatorText("Foliage / Vegetation / Cutout");
        ImGui::Checkbox("Two Sided (Leaves)", &material.TwoSided);
        ImGui::Checkbox("Vertex Coverage (Wind/Geometry)", &material.VertexCoverage);
        ImGui::SliderFloat("Alpha Cutoff", &material.AlphaCutoff, 0.0f, 1.0f, "%.3f");
        ImGui::SliderFloat("Leaf Transmission (Subsurface)", &material.LeafTransmission, 0.0f, 1.0f, "%.2f");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Simulates light passing through leaves/foliage");

        if (material.AlbedoLayer >= 65529 && material.AlbedoLayer <= 65532) {
            const char* slot = material.AlbedoLayer == 65532 ? "TwoSided_Summer" :
                material.AlbedoLayer == 65531 ? "Tileable" : material.AlbedoLayer == 65530 ? "Trunk_01" : "Decoration";
            ImGui::TextDisabled("Maps: %s / Albedo, Normal, Mask (4K)", slot);
            ImGui::SliderInt("Roughness Channel", &material.RoughnessChannel, 0, 4);
            ImGui::SliderInt("AO Channel", &material.OcclusionChannel, 0, 4);
        }
        const char* mapName = material.AlbedoLayer ? "Imported map" : "None";
        for (const auto& [layer, name] : m_ImportedBaseMaps)
            if (layer == material.AlbedoLayer) { mapName = name.c_str(); break; }
        if (ImGui::BeginCombo("Base Map", mapName)) {
            if (ImGui::Selectable("None", material.AlbedoLayer == 0)) material.AlbedoLayer = 0;
            for (const auto& [layer, name] : m_ImportedBaseMaps) {
                ImGui::PushID(static_cast<int>(layer));
                if (ImGui::Selectable(name.c_str(), layer == material.AlbedoLayer)) {
                    material.AlbedoLayer = layer;
                    material.UseAlbedo = true;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        if (material.AlbedoLayer) {
            ImGui::Checkbox("Use Base Map", &material.UseAlbedo);
            ImGui::DragFloat2("Tiling", &material.UVTransform.x, 0.05f);
            ImGui::DragFloat2("Offset", &material.UVTransform.z, 0.01f);
        }
        if (material.Asphalt) {
            ImGui::SliderFloat("Wetness", &material.Wetness, 0.0f, 1.0f);
            ImGui::DragFloat("Texture scale", &material.TextureScale, 0.05f, 0.1f, 20.0f, "%.2f");
        }
    }
    if (ImGui::CollapsingHeader("Clear Coat & Optical")) {
        ImGui::SliderFloat("Clear Coat Weight", &material.ClearCoat, 0.0f, 1.0f);
        ImGui::SliderFloat("Coat roughness", &material.CoatRoughness, 0.04f, 1.0f);
        ImGui::Checkbox("Refractive Lens", &material.Lens);
    }
    if (ImGui::CollapsingHeader("Photorealistic Normal & Micro-surface")) {
        ImGui::SliderFloat("Normal Strength", &material.normalStrength, 0.0f, 4.0f, "%.2f");
        ImGui::SliderFloat("Roughness Contrast", &material.roughnessContrast, 0.0f, 4.0f, "%.2f");
        ImGui::SliderFloat("Roughness Floor", &material.roughnessFloor, 0.0f, 0.5f, "%.3f");
    }
    ImGui::Spacing();
    if (ImGui::Button("Save Material", ImVec2(140, 28))) {
        try {
            SaveMaterialAsset(material);
            status = "Material saved successfully.";
        } catch (const std::exception& error) {
            status = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Re-read From Disk", ImVec2(140, 28))) {
        if (ReadMaterialAsset(material)) {
            status = "Material reloaded from disk.";
        } else {
            status = "Could not reload material file.";
        }
    }
    if (!status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.85f, 0.45f, 1.0f));
        ImGui::TextWrapped("%s", status.c_str());
        ImGui::PopStyleColor();
    }
}

void Application::DrawMaterialAssignment(const char* label, int& index)
{
    ImGui::PushID(label);
    if (ImGui::BeginCombo(label, index >= 0 ? m_Materials[index].Name.c_str() : "Default")) {
        if (ImGui::Selectable("Default", index < 0)) index = -1;
        for (int i = 0; i < static_cast<int>(m_Materials.size()); ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(m_Materials[i].Name.c_str(), index == i)) index = i;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload("MYENGINE_MATERIAL");
            payload && payload->DataSize == sizeof(int)) {
            const int material = *static_cast<const int*>(payload->Data);
            if (material >= 0 && material < static_cast<int>(m_Materials.size())) index = material;
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::PopID();
}

void Application::DrawUI(float deltaTime)
{
    m_ImGui->Begin();
    static std::string sceneError;
    static std::string materialStatus;

    const ImGuiID dockId = ImHashStr("SzEngineNextEditorDock");
    static bool resetLayout = false;
    static int pendingLayout = -1;
    static bool showHierarchy = true, showInspector = true, showProject = true, showConsole = true;
    static constexpr const char* layouts[] = {"Modeling", "Materials", "Lighting"};
    const auto layoutRoot = std::filesystem::path(MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS)).parent_path().parent_path() / "EditorLayouts";
    if (pendingLayout >= 0) {
        const auto path = layoutRoot / (std::string(layouts[pendingLayout]) + ".ini");
        ImGui::LoadIniSettingsFromDisk(path.string().c_str());
        pendingLayout = -1;
    }
    if (resetLayout) ImGui::DockBuilderRemoveNode(dockId);
    if (!ImGui::DockBuilderGetNode(dockId)) {
        resetLayout = false;
        showHierarchy = showInspector = showProject = showConsole = true;
        ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockId, ImGui::GetMainViewport()->WorkSize);
        ImGuiID main=dockId;
        ImGuiID left=ImGui::DockBuilderSplitNode(main,ImGuiDir_Left,0.17f,nullptr,&main);
        ImGuiID right=ImGui::DockBuilderSplitNode(main,ImGuiDir_Right,0.25f,nullptr,&main);
        ImGuiID bottom=ImGui::DockBuilderSplitNode(main,ImGuiDir_Down,0.30f,nullptr,&main);
        ImGui::DockBuilderDockWindow("Hierarchy",left);
        ImGui::DockBuilderDockWindow("Inspector",right);
        ImGui::DockBuilderDockWindow("Console",bottom);
        ImGui::DockBuilderDockWindow("Project",bottom);
        ImGui::DockBuilderDockWindow("Scene",main);
        ImGui::DockBuilderFinish(dockId);
    }
    if(ImGui::BeginMainMenuBar()){
        if(ImGui::BeginMenu("File")){
            if (ImGui::MenuItem("Save BMW Scene", nullptr, false, m_Scene.HasSunsetLook())) {
                try { SaveBMWScene(); sceneError.clear(); }
                catch (const std::exception& error) { sceneError = error.what(); }
            }
            if (ImGui::MenuItem("Open Saved BMW Scene")) {
                try { OpenSavedBMWScene(); sceneError.clear(); }
                catch (const std::exception& error) { sceneError = error.what(); }
            }
            if (ImGui::MenuItem("Open Saved Daylight Scene")) {
                try { OpenSavedBMWScene(true); sceneError.clear(); }
                catch (const std::exception& error) { sceneError = error.what(); }
            }
            if(ImGui::BeginMenu("New Scene")){
                if(ImGui::MenuItem("Empty")) NewScene(SceneTemplate::Empty);
                if(ImGui::MenuItem("Basic")) NewScene(SceneTemplate::Basic);
                if(ImGui::MenuItem("Demo Scene")) NewScene(SceneTemplate::Demo);
                ImGui::EndMenu();
            }
            if(ImGui::MenuItem("Exit")) glfwSetWindowShouldClose(m_Window->GetNativeHandle(),true);
            ImGui::EndMenu();
        }
        if(ImGui::BeginMenu("GameObject")){
            if(ImGui::MenuItem("Point Light")) {
                auto& light=m_Scene.CreateEntity("Point Light");
                light.IsLight=true; light.Geometry=Entity::Mesh::PointLight;
                light.Transform.Position=m_Camera.GetPosition()+m_Camera.GetForward()*2.0f;
                light.Color=glm::vec3(1); light.LightIntensity=8.0f;
                m_SelectedEntity=static_cast<int>(m_Scene.GetEntities().size())-1;
                m_SelectedMaterial=-1;
            }
            if(ImGui::MenuItem("Cube")){ auto& e=m_Scene.CreateEntity("Cube"); e.Color=glm::vec3(0.7f); }
            if (ImGui::MenuItem("Sphere")) {
                auto& entity = m_Scene.CreateEntity("Sphere");
                entity.Geometry = Entity::Mesh::Sphere;
                entity.Transform.Position.y = 0.5f;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            ImGui::SliderFloat("Exposure (EV)", &m_ExposureEV, -6.0f, 6.0f, "%.2f");
            ImGui::Combo("Graphics Profile", &m_GraphicsProfile, "Performance\0High\0Ultra\0");
                ImGui::Combo("Tone Mapping", &m_ToneMapping, "Legacy Filmic\0AgX Neutral\0AgX Punchy\0AgX Golden\0");
            if (ImGui::BeginMenu("Anti-Aliasing")) {
                const UINT samples = m_DX12->GetSceneSampleCount();
                for (UINT requested : {1u, 2u, 4u, 8u}) {
                    const auto label = requested == 1 ? std::string("Off") : std::to_string(requested) + "x MSAA";
                    if (ImGui::MenuItem(label.c_str(), nullptr, requested == samples,
                            requested != samples && m_DX12->GetSupportedSampleCount(requested) == requested)) {
                        DX12Pipeline replacement;
                        if (!replacement.Create(m_DX12->GetDevice(), requested)) {
                            sceneError = "Could not compile the requested anti-aliasing pipeline.";
                        } else {
                            m_DX12->SetSceneSampleCount(requested);
                            m_Pipeline = std::move(replacement);
                        }
                    }
                }
                ImGui::Separator();
                if (ImGui::Checkbox("Temporal accumulation (TAA)", &m_TAAEnabled)) {
                    m_viewHistory.clear();
                    for (auto& view : m_TAAViews) view.second.RequestReset();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Window Resolution")) {
                auto* window = m_Window->GetNativeHandle();
                if (ImGui::MenuItem("1280 × 720")) glfwSetWindowSize(window, 1280, 720);
                if (ImGui::MenuItem("1600 × 900")) glfwSetWindowSize(window, 1600, 900);
                if (ImGui::MenuItem("1920 × 1080")) glfwSetWindowSize(window, 1920, 1080);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Environment")) {
                ImGui::Checkbox("Hillaire Physical Sky",&m_PhysicalAtmosphere);
                if(m_PhysicalAtmosphere) {
                    ImGui::SliderFloat("Rayleigh",&m_AtmosphereMedium.x,0.0f,4.0f);
                    ImGui::SliderFloat("Mie / aerosols",&m_AtmosphereMedium.y,0.0f,8.0f);
                    ImGui::SliderFloat("Ozone",&m_AtmosphereMedium.z,0.0f,4.0f);
                    ImGui::SliderFloat("Ground albedo",&m_AtmosphereMedium.w,0.0f,0.9f);
                } else ImGui::Combo("Legacy Sky", &m_SkyMode, "Atmosphere\0Volumetric clouds\0Dense volumetric clouds\0HDR panorama\0");
                if (ImGui::MenuItem("BMW daylight lighting")) ApplyReferenceLighting();
                ImGui::SliderFloat("Cloud Coverage", &m_CloudCoverage, 0.0f, 1.0f);
                int preset = m_TimePreset;
                if (ImGui::Combo("Time of Day", &preset, "Morning\0Noon\0Afternoon\0Sunset\0Night\0"))
                    ApplyTimePreset(preset);
                if (ImGui::Checkbox("Animate sun (4 minute day)", &m_AnimateSun) && m_AnimateSun) {
                    for (const auto& sun : m_Scene.GetEntities()) {
                        if (!sun.IsLight || sun.Geometry == Entity::Mesh::PointLight) continue;
                        const float altitude = glm::radians(-sun.Transform.Rotation.x);
                        m_SolarPhase = std::asin(glm::clamp(std::sin(altitude) / 0.92f,-1.0f,1.0f));
                        if (m_TimePreset == 2 || m_TimePreset == 3) m_SolarPhase = 3.14159265f - m_SolarPhase;
                        m_SolarAzimuth = glm::radians(sun.Transform.Rotation.y) -
                            std::atan2(0.392f * std::sin(m_SolarPhase), std::cos(m_SolarPhase));
                        break;
                    }
                }
                ImGui::Checkbox("Headlights", &m_Headlights);
                ImGui::EndMenu();
            }
            if (m_Pipeline.SupportsTrace) ImGui::Checkbox("Hardware ray tracing", &m_EnableTracing);
            if(ImGui::TreeNode("SzEngine Ray Traced GI")){
                ImGui::Checkbox("Enable diffuse GI",&m_DDGI.settings.enabled);
                ImGui::SliderFloat("Probe spacing (m)",&m_DDGI.settings.spacing,.25f,10.0f);
                ImGui::SliderFloat("GI intensity",&m_DDGI.settings.intensity,0.0f,2.0f);
                ImGui::SliderFloat("Probe hysteresis",&m_DDGI.settings.hysteresis,.0f,.99f);
                if(ImGui::Button("Reset GI history"))m_DDGI.Reset();
                ImGui::TextWrapped("%s",m_DDGI.Status().c_str());ImGui::TreePop();
            }
            ImGui::Checkbox("HDR bloom", &m_Bloom);
            ImGui::Checkbox("Object and camera motion blur", &m_MotionBlur);
             ImGui::Checkbox("Motion vector debug", &m_MotionDebug);
            if (ImGui::MenuItem("Frame Selected", "F", false, m_SelectedEntity >= 0))
                FrameSelection();
            if (ImGui::MenuItem("Orthographic", nullptr, m_Camera.IsOrthographic()))
                m_Camera.SetOrthographic(!m_Camera.IsOrthographic());

            // ===== GTA VI-szintű grafikai funkciók =====
            ImGui::Separator();
            ImGui::TextDisabled("-- GTA VI-stílusú funkciók --");

            if (ImGui::BeginMenu("Ocean / Víz")) {
                ImGui::Checkbox("Engedélyezés##ocean", &m_OceanEnabled);
                if (m_OceanEnabled) {
                    ImGui::SliderFloat("Szél erő (m/s)", &m_OceanRenderer.Settings.WindSpeed, 0.0f, 25.0f, "%.1f");
                    ImGui::SliderFloat2("Szél irány", &m_OceanRenderer.Settings.WindDirection.x, -1.0f, 1.0f);
                    ImGui::ColorEdit3("Mélyvíz szín", &m_OceanRenderer.Settings.DeepWaterColor.r);
                    ImGui::ColorEdit3("Szórás szín", &m_OceanRenderer.Settings.ScatterColor.r);
                    ImGui::SliderFloat("Hab borítottság", &m_OceanRenderer.Settings.FoamCoverage, 0.0f, 1.0f);
                    ImGui::SliderFloat("SSS intenzitás", &m_OceanRenderer.Settings.ScatterIntensity, 0.0f, 3.0f);
                    ImGui::SliderFloat("Átlátszóság mélység", &m_OceanRenderer.Settings.TransparencyDepth, 0.5f, 20.0f);
                    ImGui::Separator();
                    ImGui::Text("Hullám beállítások (8 Gerstner):");
                    for (int wi = 0; wi < 4; ++wi) {
                        ImGui::PushID(wi);
                        char lbl[32]; snprintf(lbl, sizeof(lbl), "Hullám %d", wi + 1);
                        if (ImGui::TreeNode(lbl)) {
                            ImGui::SliderFloat("Amplitúdó", &m_OceanRenderer.Settings.Waves[wi].Amplitude, 0.01f, 2.0f);
                            ImGui::SliderFloat("Hullámhossz", &m_OceanRenderer.Settings.Waves[wi].Wavelength, 0.5f, 40.0f);
                            ImGui::SliderFloat2("Irány", &m_OceanRenderer.Settings.Waves[wi].Direction.x, -1.0f, 1.0f);
                            ImGui::TreePop();
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Terep / Terrain")) {
                ImGui::Checkbox("Engedélyezés##terrain", &m_TerrainEnabled);
                if (m_TerrainEnabled) {
                    ImGui::SliderFloat("Max magasság (m)", &m_TerrainRenderer.Settings.MaxHeightM, 10.0f, 500.0f);
                    ImGui::SliderFloat("Max tessz. faktor", &m_TerrainRenderer.Settings.MaxTessFactor, 1.0f, 64.0f);
                    ImGui::SliderFloat("Szikla meredekség", &m_TerrainRenderer.Settings.CliffSteepness, 0.1f, 1.0f);
                    ImGui::SliderFloat("Hó magasság", &m_TerrainRenderer.Settings.SnowHeight, 10.0f, 500.0f);
                    ImGui::SliderFloat("Nedvesség", &m_TerrainRenderer.Settings.WetThreshold, 0.0f, 1.0f);
                    ImGui::Separator();
                    if (ImGui::Button("Heightmap újragenerálás")) {
                        m_TerrainRenderer.GenerateHeightmap(1024, 1.0f, 0.65f,
                            static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
                    }
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Növényzet")) {
                ImGui::Checkbox("Engedélyezés##veg", &m_VegetationEnabled);
                if (m_VegetationEnabled) {
                    ImGui::SliderFloat("Szél erő##veg", &m_VegetationRenderer.Settings.WindStrength, 0.0f, 3.0f);
                    ImGui::SliderFloat("Gust erő", &m_VegetationRenderer.Settings.GustStrength, 0.0f, 5.0f);
                    ImGui::SliderFloat("Turbulencia", &m_VegetationRenderer.Settings.Turbulence, 0.0f, 2.0f);
                    ImGui::ColorEdit3("Foliage tinta", &m_VegetationRenderer.Settings.FoliageTint.r);
                    ImGui::SliderFloat("SSS (levelek)", &m_VegetationRenderer.Settings.SSSIntensity, 0.0f, 2.0f);
                    ImGui::SliderFloat("LOD0 távolság", &m_VegetationRenderer.Settings.LOD0Distance, 5.0f, 100.0f);
                    ImGui::SliderFloat("Billboard táv.", &m_VegetationRenderer.Settings.BillboardDistance, 50.0f, 500.0f);
                    ImGui::Text("Fák: %d  |  Fű: %d",
                        m_VegetationRenderer.GetTreeCount(),
                        m_VegetationRenderer.GetGrassCount());
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Post-Processing")) {
                ImGui::Checkbox("Post-process aktív", &m_PostProcessEnabled);
                if (m_PostProcessEnabled) {
                    auto& pp = m_PostProcessRenderer.Settings;
                    ImGui::Separator();
                    ImGui::TextDisabled("Mélységélesség (Bokeh DoF)");
                    ImGui::Checkbox("DoF aktív", &pp.DOFEnabled);
                    if (pp.DOFEnabled) {
                        ImGui::SliderFloat("Fókusz táv. (m)", &pp.FocusDistance, 0.5f, 100.0f);
                        ImGui::SliderFloat("Fókusz mélység (m)", &pp.FocusRange, 0.1f, 30.0f);
                        ImGui::SliderFloat("Max blur (px)", &pp.MaxBlurRadius, 0.0f, 32.0f);
                        ImGui::SliderFloat("Bokeh lapok", &pp.BokehBlades, 0.0f, 12.0f);
                    }
                    ImGui::Separator();
                    ImGui::TextDisabled("Bloom");
                    ImGui::Checkbox("Bloom aktív", &pp.BloomEnabled);
                    if (pp.BloomEnabled) {
                        ImGui::SliderFloat("Intenzitás##bloom", &pp.BloomIntensity, 0.0f, 1.0f);
                        ImGui::SliderFloat("Küszöb##bloom", &pp.BloomThreshold, 0.1f, 5.0f);
                        ImGui::SliderFloat("Lens dirt##bloom", &pp.BloomDirt, 0.0f, 1.0f);
                    }
                    ImGui::Separator();
                    ImGui::TextDisabled("Motion Blur");
                    ImGui::Checkbox("Motion blur aktív", &pp.MotionBlurEnabled);
                    if (pp.MotionBlurEnabled)
                        ImGui::SliderFloat("MB erősség", &pp.MotionBlurStrength, 0.0f, 1.5f);
                    ImGui::Separator();
                    ImGui::TextDisabled("Lencsehibák");
                    ImGui::SliderFloat("Chrom. aberráció", &pp.ChromaticAberration, 0.0f, 0.02f, "%.4f");
                    ImGui::SliderFloat("Lens torzítás", &pp.LensDistortion, -0.2f, 0.2f);
                    ImGui::SliderFloat("Vignette erő", &pp.VignettePower, 0.0f, 5.0f);
                    ImGui::SliderFloat("Vignette méret", &pp.VignetteSize, 0.5f, 3.0f);
                    ImGui::Separator();
                    ImGui::TextDisabled("Film Grain");
                    ImGui::SliderFloat("Grain mennyiség", &pp.GrainAmount, 0.0f, 0.1f);
                    ImGui::SliderFloat("Grain méret", &pp.GrainSize, 0.5f, 4.0f);
                    ImGui::Separator();
                    ImGui::TextDisabled("Színkorrekció");
                    ImGui::SliderFloat("Telítettség", &pp.Saturation, 0.0f, 2.0f);
                    ImGui::SliderFloat("Kontraszt", &pp.Contrast, 0.5f, 2.0f);
                    ImGui::SliderFloat("Lift##cc", &pp.Lift, -0.2f, 0.2f);
                    ImGui::SliderFloat("Gain##cc", &pp.Gain, 0.5f, 2.0f);
                    ImGui::Separator();
                    if (ImGui::Button("GTA VI preset")) {
                        pp.DOFEnabled = true;    pp.FocusDistance = 12.0f;
                        pp.FocusRange = 6.0f;    pp.MaxBlurRadius = 18.0f;
                        pp.BokehBlades = 6.0f;
                        pp.BloomEnabled = true;  pp.BloomIntensity = 0.09f;
                        pp.BloomThreshold = 0.95f; pp.BloomDirt = 0.18f;
                        pp.MotionBlurEnabled = true; pp.MotionBlurStrength = 0.70f;
                        pp.ChromaticAberration = 0.0035f; pp.LensDistortion = 0.025f;
                        pp.VignettePower = 1.6f; pp.VignetteSize = 1.25f;
                        pp.GrainAmount = 0.022f; pp.GrainSize = 1.4f;
                        pp.Saturation = 1.12f;   pp.Contrast = 1.09f;
                        pp.Lift = 0.0f;          pp.Gain = 1.0f;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Reset##pp"))
                        pp = PostProcessSettings{};
                }
                ImGui::EndMenu();
            }
            
            // ---- SSAO / SSR ------------------------------------------------
            if (ImGui::BeginMenu("SSAO / SSR")) {
                ImGui::Checkbox("SSAO aktív##ssao", &m_SSAOEnabled);
                if (m_SSAOEnabled && m_SSAORenderer.IsInitialized()) {
                    auto& s = m_SSAORenderer.Settings;
                    ImGui::SeparatorText("HBAO+ beállítások");
                    ImGui::SliderFloat("Sugár (m)##ssao",    &s.Radius,       0.1f, 2.0f);
                    ImGui::SliderFloat("Bias##ssao",          &s.Bias,         0.001f, 0.1f);
                    ImGui::SliderFloat("Intenzitás##ssao",    &s.Intensity,    0.5f, 3.0f);
                    ImGui::SliderInt("Minta szám##ssao",      &s.SampleCount,  4, 32);
                    ImGui::SliderFloat("Zaj méret##ssao",     &s.NoiseScale,   1.0f, 16.0f);
                    ImGui::Checkbox("Blur##ssao",             &s.BlurEnabled);
                    ImGui::Checkbox("Temporal blend##ssao",   &s.TemporalBlend);
                    if (s.TemporalBlend)
                        ImGui::SliderFloat("Temporal alpha##ssao", &s.TemporalAlpha, 0.05f, 0.5f);
                }
                ImGui::EndMenu();
            }
            // === vége GTA VI funkciók ===
            // ---- Partikulák ------------------------------------------------
            if (ImGui::BeginMenu("Partikulák / FX")) {
                ImGui::Checkbox("Aktív##particles", &m_ParticlesEnabled);
                if (m_ParticlesEnabled) {
                    auto& ps = m_ParticleRenderer.Settings;
                    ImGui::SeparatorText("Eső");
                    ImGui::Checkbox("Eső aktív", &ps.RainEnabled);
                    if (ps.RainEnabled) {
                        ImGui::SliderFloat("Eső sűrűség", &ps.RainDensity, 0.0f, 1.0f);
                        ImGui::SliderFloat("Eső sebesség", &ps.RainSpeed, 1.0f, 20.0f);
                        ImGui::SliderFloat("Eső hossz", &ps.RainLength, 0.05f, 0.5f);
                        ImGui::ColorEdit3("Eső szín", &ps.RainColor.r);
                    }
                    ImGui::SeparatorText("Füst");
                    ImGui::Checkbox("Füst aktív", &ps.SmokeEnabled);
                    if (ps.SmokeEnabled) {
                        ImGui::SliderFloat("Füst sűrűség", &ps.SmokeDensity, 0.0f, 1.0f);
                        ImGui::SliderFloat("Emelkedés", &ps.SmokeRiseSpeed, 0.1f, 3.0f);
                        ImGui::ColorEdit3("Füst szín", &ps.SmokeColor.r);
                    }
                    ImGui::SeparatorText("Szikra");
                    ImGui::Checkbox("Szikra aktív", &ps.SparkEnabled);
                    if (ps.SparkEnabled) {
                        ImGui::SliderFloat("Szikra sebesség", &ps.SparkSpeed, 0.5f, 10.0f);
                        ImGui::SliderFloat("Szikra élettartam", &ps.SparkLife, 0.1f, 2.0f);
                        ImGui::ColorEdit3("Szikra szín", &ps.SparkColor.r);
                    }
                    ImGui::SeparatorText("Globális");
                    ImGui::SliderFloat("Szél erő##part", &ps.WindStrength, 0.0f, 10.0f);
                    ImGui::SliderFloat2("Szél irány##part", &ps.WindDirection.x, -1.0f, 1.0f);
                    ImGui::SliderFloat("Globális fade", &ps.GlobalFade, 0.0f, 1.0f);
                    ImGui::Text("Aktív partikulák: %d / %d",
                        (int)m_ParticleRenderer.Settings.MaxParticles,
                        m_ParticleRenderer.Settings.MaxParticles);
                }
                ImGui::EndMenu();
            }
            // ---- Város / City ---------------------------------------------
            if (ImGui::BeginMenu("Város / City")) {
                ImGui::Checkbox("Aktív##city", &m_CityEnabled);
                if (m_CityEnabled && m_CityRenderer.IsInitialized()) {
                    auto& cs = m_CityRenderer.Settings;
                    ImGui::SeparatorText("Aszfalt");
                    ImGui::SliderFloat("Nedvesség", &cs.WetnessFactor, 0.0f, 1.0f);
                    ImGui::SliderFloat("Tócsák mérete", &cs.PuddleScale, 0.5f, 10.0f);
                    ImGui::SliderFloat("Visszatükrözés", &cs.PuddleReflectivity, 0.0f, 1.0f);
                    ImGui::SliderFloat("Eső intenzitás##city", &cs.RainIntensity, 0.0f, 1.0f);
                    ImGui::SeparatorText("Köd");
                    ImGui::Checkbox("Köd aktív", &cs.FogEnabled);
                    if (cs.FogEnabled) {
                        ImGui::SliderFloat("Köd kezdet", &cs.FogNear, 10.0f, 200.0f);
                        ImGui::SliderFloat("Köd vége", &cs.FogFar, 50.0f, 1000.0f);
                        ImGui::SliderFloat("Köd sűrűség", &cs.FogDensity, 0.0f, 0.1f);
                        ImGui::ColorEdit3("Köd szín", &cs.FogColor.r);
                    }
                    ImGui::SeparatorText("Neon");
                    ImGui::Checkbox("Neon aktív", &cs.NeonEnabled);
                    if (cs.NeonEnabled) {
                        ImGui::ColorEdit3("Neon szín", &cs.NeonColor.r);
                        ImGui::SliderFloat("Neon intenzitás", &cs.NeonIntensity, 0.0f, 10.0f);
                    }
                    ImGui::SeparatorText("Utcai fények");
                    ImGui::Text("Fények: %d", (int)m_CityRenderer.StreetLights.size());
                    ImGui::SliderFloat("Ablak ragyogás", &cs.WindowGlowIntensity, 0.0f, 5.0f);
                    ImGui::SliderFloat("Bekapcsolt ablakok", &cs.WindowDensity, 0.0f, 1.0f);
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            ImGui::MenuItem("Hierarchy", nullptr, &showHierarchy);
            ImGui::MenuItem("Inspector", nullptr, &showInspector);
            ImGui::MenuItem("Project", nullptr, &showProject);
            ImGui::MenuItem("Console", nullptr, &showConsole);
            ImGui::Separator();
            if (ImGui::MenuItem("Reset dock layout")) resetLayout = true;
            if (ImGui::MenuItem("Save dock layout")) ImGui::SaveIniSettingsToDisk(ImGui::GetIO().IniFilename);
            if (ImGui::BeginMenu("Layouts")) {
                for (int i = 0; i < std::size(layouts); ++i) {
                    const auto path = layoutRoot / (std::string(layouts[i]) + ".ini");
                    ImGui::PushID(i);
                    if (ImGui::MenuItem(layouts[i], nullptr, false, std::filesystem::exists(path))) pendingLayout = i;
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Save")) {
                        std::error_code error;
                        std::filesystem::create_directories(layoutRoot, error);
                        if (error) sceneError = error.message();
                        else ImGui::SaveIniSettingsToDisk(path.string().c_str());
                    }
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }

    static int transformTool = 0;
    using sz::editor::Icon;
    const auto* viewport = ImGui::GetMainViewport();
    const float toolbarHeight = ImGui::GetFrameHeight() + 6;
    constexpr auto shellFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize({viewport->WorkSize.x, toolbarHeight});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 3));
    if (ImGui::Begin("##EditorToolbar", nullptr, shellFlags)) {
        const Icon icons[] = {Icon::Move, Icon::Rotate, Icon::Scale};
        const char* names[] = {"Move", "Rotate", "Scale"};
        for (int tool = 0; tool < 3; ++tool) {
            if (tool > 0) ImGui::SameLine();
            if (sz::editor::IconButton(names[tool], icons[tool], ImGui::GetFrameHeight(), tool == transformTool, names[tool]))
                transformTool = tool;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("Global");
        ImGui::SameLine();
        ImGui::SetCursorPosX(glm::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth()*0.5f-35.0f));
        if (sz::editor::IconButton("Play", Icon::Play, ImGui::GetFrameHeight(), m_PlayMode, "Play")) {
            if (!m_PlayMode) StartPlay();
            else StopPlay();
        }
        ImGui::SameLine();
        if (sz::editor::IconButton("Pause", Icon::Pause, ImGui::GetFrameHeight(), m_PlayPaused, "Pause / Resume (F7)", m_PlayMode))
            SetPlayPaused(!m_PlayPaused);
    }
    ImGui::End();
    ImGui::PopStyleVar();

    ImGui::SetNextWindowPos({viewport->WorkPos.x, viewport->WorkPos.y+toolbarHeight});
    ImGui::SetNextWindowSize({viewport->WorkSize.x, glm::max(1.0f,viewport->WorkSize.y-toolbarHeight)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0,0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0,0,0,0));
    ImGui::Begin("##EditorDockHost", nullptr, shellFlags | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::DockSpace(dockId);
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    auto& entities=m_Scene.GetEntities();
    if (showHierarchy) {
    if (ImGui::Begin("Hierarchy", &showHierarchy)) {
    ImGui::Text("%s", m_Scene.GetName().c_str());
    ImGui::Separator();
    static ImGuiTextFilter hierarchyFilter;
    hierarchyFilter.Draw("##FindObjects");
    ImGui::SetItemTooltip("Filter objects by name");
    for(int i=0;i<(int)entities.size();++i){
        if (!hierarchyFilter.PassFilter(entities[i].Name.c_str())) continue;
        ImGuiTreeNodeFlags f=ImGuiTreeNodeFlags_Leaf|ImGuiTreeNodeFlags_NoTreePushOnOpen|ImGuiTreeNodeFlags_SpanAvailWidth;
        if(m_SelectedEntity==i) f|=ImGuiTreeNodeFlags_Selected;
        const bool car = entities[i].Geometry == Entity::Mesh::BMW2002;
        if (car) f = (f & ~(ImGuiTreeNodeFlags_Leaf|ImGuiTreeNodeFlags_NoTreePushOnOpen)) | ImGuiTreeNodeFlags_OpenOnArrow;
        const auto row = ImGui::GetCursorScreenPos();
        const bool open = ImGui::TreeNodeEx((void*)(intptr_t)i,f,"%s",("     "+entities[i].Name).c_str());
        const auto icon = entities[i].IsLight ? Icon::Light : Icon::Cube;
        sz::editor::DrawIcon(ImGui::GetWindowDrawList(),icon,
            {row.x+ImGui::GetTreeNodeToLabelSpacing()+7,row.y+ImGui::GetTextLineHeight()*0.5f},
            12,entities[i].IsLight ? IM_COL32(225,184,75,255) : IM_COL32(100,160,225,255));
        if (ImGui::IsItemClicked()) {
            m_SelectedEntity = i;
            m_SelectedCarPart = -1;
            m_SelectedMaterial = -1;
        }
        if (!entities[i].IsLight && entities[i].Geometry != Entity::Mesh::BMW2002 && ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload("MYENGINE_MATERIAL");
                payload && payload->DataSize == sizeof(int)) {
                const int material = *static_cast<const int*>(payload->Data);
                if (material >= 0 && material < static_cast<int>(m_Materials.size())) {
                    entities[i].Material = material;
                    m_SelectedEntity = i;
                    m_SelectedMaterial = -1;
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (car && open) {
            for (int part = 0; part < std::size(CarParts); ++part) {
                if (!ImGui::Selectable(CarParts[part], m_SelectedEntity == i && m_SelectedCarPart == part)) continue;
                m_SelectedEntity = i;
                m_SelectedCarPart = part;
                m_SelectedMaterial = -1;
            }
            ImGui::TreePop();
        }
    }
    }
    ImGui::End();
    }

    if (showInspector) {
    if (ImGui::Begin("Inspector", &showInspector)) {
    if (m_SelectedMaterial >= 0 && m_SelectedMaterial < static_cast<int>(m_Materials.size())) {
        DrawMaterialInspector(m_Materials[m_SelectedMaterial], materialStatus);
    } else if(m_SelectedEntity>=0 && m_SelectedEntity<(int)entities.size()){
        auto& e=entities[m_SelectedEntity];
        ImGui::TextDisabled("%s",e.IsLight ? "LIGHT" : "SCENE OBJECT");
        ImGui::SeparatorText(e.Name.c_str());
        if (e.Geometry == Entity::Mesh::BMW2002 && m_SelectedCarPart >= 0) {
            ImGui::TextUnformatted(CarParts[m_SelectedCarPart]);
            const unsigned bit = 1u << m_SelectedCarPart;
            bool visible = !(e.HiddenCarParts & bit);
            if (ImGui::Checkbox("Visible", &visible)) e.HiddenCarParts ^= bit;
            e.MaterialSlots.resize(m_BMWMaterials.size(), -1);
            for (size_t slot = 0; slot < m_BMWMaterials.size(); ++slot) {
                const auto& section = m_BMWMaterials[slot];
                if (!section.Parts[m_SelectedCarPart].GetIndexCount()) continue;
                ImGui::PushID(static_cast<int>(slot));
                DrawMaterialAssignment(m_Materials[section.Material].Name.c_str(), e.MaterialSlots[slot]);
                ImGui::PopID();
            }
        } else {
        char buf[128]{};
        strncpy(buf,e.Name.c_str(),sizeof(buf) - 1);
        if(ImGui::InputText("Name",buf,sizeof(buf))) e.Name=buf;
        ImGui::Checkbox("Visible",&e.Visible);
        if (!e.IsLight && ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::DragFloat3("Position", &e.Transform.Position.x, 0.1f);
            ImGui::DragFloat3("Rotation", &e.Transform.Rotation.x, 0.5f);
            ImGui::DragFloat3("Scale", &e.Transform.Scale.x, 0.05f);
        }
        if (e.IsLight) {
            if (ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (e.Geometry == Entity::Mesh::PointLight) ImGui::DragFloat3("Position",&e.Transform.Position.x,0.05f);
                else {
                ImGui::DragFloat("Pitch", &e.Transform.Rotation.x, 0.5f);
                ImGui::DragFloat("Yaw", &e.Transform.Rotation.y, 0.5f);
                }
                ImGui::ColorEdit3("Light Color", &e.Color.x);
                ImGui::SliderFloat("Intensity", &e.LightIntensity, 0.0f, 12.0f);
                if(e.Geometry != Entity::Mesh::PointLight) ImGui::SliderFloat("Source angle", &e.SourceAngleDegrees, 0.0f, 10.0f, "%.2f deg");
            }
        } else if (ImGui::CollapsingHeader("Mesh Renderer", ImGuiTreeNodeFlags_DefaultOpen)) {
            int mesh = static_cast<int>(e.Geometry);
            if (e.Geometry == Entity::Mesh::BMW2002)
                ImGui::TextDisabled("BMW 2002 Turbo | Project > Materials");
            else if (mesh > static_cast<int>(Entity::Mesh::Sphere))
                ImGui::TextDisabled("Time of Day mesh");
            else if (ImGui::Combo("Mesh", &mesh, "Cube\0Sphere\0"))
                e.Geometry = static_cast<Entity::Mesh>(mesh);
            if (e.Geometry == Entity::Mesh::BMW2002) {
                ImGui::ColorEdit3("Tint", &e.Color.x);
                if (ImGui::TreeNode("Material Slots")) {
                    e.MaterialSlots.resize(m_BMWMaterials.size(), -1);
                    for (size_t i = 0; i < e.MaterialSlots.size(); ++i) {
                        const auto& name = m_Materials[m_BMWMaterials[i].Material].Name;
                        const auto label = std::to_string(i + 1) + "  " + name;
                        DrawMaterialAssignment(label.c_str(), e.MaterialSlots[i]);
                    }
                    ImGui::TreePop();
                }
            } else {
                DrawMaterialAssignment("Material", e.Material);
                if (e.Material >= 0) {
                    if (ImGui::Button("Edit Material")) {
                        m_SelectedMaterial = e.Material;
                        m_SelectedEntity = -1;
                        materialStatus.clear();
                    }
                } else {
                    ImGui::ColorEdit3("Base Color", &e.Color.x);
                    ImGui::SliderFloat("Roughness", &e.Roughness, 0.06f, 1.0f);
                    ImGui::SliderFloat("Metallic", &e.Metallic, 0.0f, 1.0f);
                    ImGui::Checkbox("Asphalt", &e.Asphalt);
                    if (e.Asphalt) {
                        ImGui::SliderFloat("Wetness", &e.Wetness, 0.0f, 1.0f);
                        ImGui::DragFloat("Texture scale", &e.TextureScale, 0.05f, 0.1f, 20.0f, "%.2f");
                    }
                }
            }
        }
        }
    } else ImGui::TextDisabled("No selection");
    }
    ImGui::End();
    }

    m_SceneRect = {};
    m_SceneHovered = false;
    if (ImGui::Begin("Scene", nullptr, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar)) {
        ImGui::BeginDisabled(m_SelectedEntity < 0);
        if (ImGui::Button("Frame"))
            FrameSelection();
        ImGui::SetItemTooltip("Frame selection (F)");
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(m_Camera.IsOrthographic() ? "Orthographic" : "Perspective"))
            m_Camera.SetOrthographic(!m_Camera.IsOrthographic());
        ImGui::SameLine();
        if (ImGui::BeginCombo("##orientation", "View", ImGuiComboFlags_WidthFitPreview)) {
            if (ImGui::Selectable("Front")) { m_Camera.Align(-90.0f, 0.0f); m_Camera.SetOrthographic(true); }
            if (ImGui::Selectable("Right")) { m_Camera.Align(180.0f, 0.0f); m_Camera.SetOrthographic(true); }
            if (ImGui::Selectable("Top")) { m_Camera.Align(-90.0f, -89.99f); m_Camera.SetOrthographic(true); }
            if (ImGui::Selectable("Three-quarter")) { m_Camera.Align(-125.0f, -25.0f); m_Camera.SetOrthographic(false); }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(85.0f);
        float speed = m_Camera.GetMoveSpeed();
        if (ImGui::DragFloat("Speed", &speed, 0.1f, 0.25f, 50.0f, "%.1f"))
            m_Camera.SetMoveSpeed(speed);
        ImGui::SetItemTooltip("Fly speed. Scroll while flying to adjust.");
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        ImGui::SetItemTooltip("Alt + LMB: orbit\nMMB: pan\nWheel / Alt + RMB: zoom\nRMB + WASD / Q / E: fly\nShift: faster flight\nF: frame selected");
        ImGui::Separator();

        ImRect clip = ImGui::GetCurrentWindow()->InnerClipRect;
        clip.Min.y = glm::max(clip.Min.y, ImGui::GetCursorScreenPos().y);
        m_SceneHovered = ImGui::IsWindowHovered() && clip.Contains(ImGui::GetIO().MousePos);
        const ImVec2 origin = ImGui::GetMainViewport()->Pos;
        const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
        const LONG width = static_cast<LONG>(m_DX12->GetWidth());
        const LONG height = static_cast<LONG>(m_DX12->GetHeight());
        m_SceneRect = {
            glm::clamp(static_cast<LONG>((clip.Min.x - origin.x) * scale.x), 0L, width),
            glm::clamp(static_cast<LONG>((clip.Min.y - origin.y) * scale.y), 0L, height),
            glm::clamp(static_cast<LONG>((clip.Max.x - origin.x) * scale.x), 0L, width),
            glm::clamp(static_cast<LONG>((clip.Max.y - origin.y) * scale.y), 0L, height)
        };
        if (!m_PlayMode && clip.GetWidth() > 1 && clip.GetHeight() > 1) {
            const auto vp = m_Camera.GetProjectionMatrix() * m_Camera.GetViewMatrix();
            auto* draw = ImGui::GetWindowDrawList();
            draw->PushClipRect(clip.Min, clip.Max, true);
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const auto project = [&](glm::vec3 world, ImVec2& screen) {
                const auto p = vp * glm::vec4(world, 1);
                if (p.w <= 0.001f || p.z < 0 || p.z > p.w) return false;
                screen = {clip.Min.x + (0.5f + 0.5f*p.x/p.w)*clip.GetWidth(),
                          clip.Min.y + (0.5f - 0.5f*p.y/p.w)*clip.GetHeight()};
                return true;
            };
            static int axisDrag = -1;
            int marker = -1;
            float markerDistance = 144;
            for (int i=0; i<static_cast<int>(entities.size()); ++i) {
                const auto& light = entities[i];
                if (!light.IsLight || light.Geometry != Entity::Mesh::PointLight) continue;
                ImVec2 pos;
                if (!project(light.Transform.Position,pos)) continue;
                const auto tint = ImGui::ColorConvertFloat4ToU32({light.Color.r,light.Color.g,light.Color.b,1});
                draw->AddCircleFilled(pos,9,IM_COL32(17,20,25,240));
                draw->AddCircle(pos,8,tint,20,i==m_SelectedEntity ? 2.5f : 1.5f);
                draw->AddCircleFilled(pos,3,tint);
                if (i==m_SelectedEntity) draw->AddText({pos.x+12,pos.y-9},tint,light.Name.c_str());
                const float distance = (pos.x-mouse.x)*(pos.x-mouse.x)+(pos.y-mouse.y)*(pos.y-mouse.y);
                if (distance<markerDistance) { marker=i; markerDistance=distance; }
            }
            const bool click = m_SceneHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) axisDrag=-1;
            if (m_SelectedEntity>=0 && m_SelectedEntity<static_cast<int>(entities.size())) {
                auto& selected=entities[m_SelectedEntity];
                auto& transform=selected.Transform;
                const glm::vec3 pivot=transform.Position+(selected.Geometry==Entity::Mesh::BMW2002
                    ? glm::vec3(0,0.65f,0) : glm::vec3(0));
                ImVec2 start;
                if (project(pivot,start)) {
                    const float length=glm::max(0.2f,glm::length(pivot-m_Camera.GetPosition())*0.10f);
                    constexpr ImU32 colors[]={IM_COL32(238,84,81,255),IM_COL32(108,209,113,255),IM_COL32(76,147,232,255)};
                    for(int axis=0;axis<3;++axis) {
                        glm::vec3 direction(0); direction[axis]=length;
                        ImVec2 end;
                        if (!project(pivot+direction,end)) continue;
                        const glm::vec2 line(end.x-start.x,end.y-start.y);
                        const float square=glm::dot(line,line);
                        if (square<16) continue;
                        const glm::vec2 offset(mouse.x-start.x,mouse.y-start.y);
                        const float t=glm::clamp(glm::dot(offset,line)/square,0.02f,1.0f);
                        if(click && axisDrag<0 && glm::length(offset-line*t)<7) axisDrag=axis;
                        draw->AddLine(start,end,colors[axis],axisDrag==axis ? 4.0f : 2.0f);
                        draw->AddCircleFilled(end,4,colors[axis]);
                        if (axisDrag==axis && !click) {
                            const auto delta=ImGui::GetIO().MouseDelta;
                            const float step=glm::dot(glm::vec2(delta.x,delta.y),line)/square;
                            if (transformTool==0) transform.Position[axis]+=length*step;
                            else if (transformTool==1) transform.Rotation[axis]+=90.0f*step;
                            else if (!selected.IsLight) transform.Scale[axis]*=std::exp(glm::clamp(step,-1.0f,1.0f));
                        }
                    }
                }
            }
            if (click && axisDrag<0) {
                int hit=marker;
                if(hit<0) {
                    const glm::vec2 uv((mouse.x-clip.Min.x)/clip.GetWidth(),(mouse.y-clip.Min.y)/clip.GetHeight());
                    const auto inverse=glm::inverse(vp);
                    const glm::vec4 start=inverse*glm::vec4(2*uv.x-1,1-2*uv.y,0,1);
                    const glm::vec4 end=inverse*glm::vec4(2*uv.x-1,1-2*uv.y,1,1);
                    const auto rayOrigin=glm::vec3(start)/start.w;
                    const auto ray=glm::normalize(glm::vec3(end)/end.w-rayOrigin);
                    float nearest=1e6f;
                    for(int i=0;i<static_cast<int>(entities.size());++i) {
                        const auto& object=entities[i];
                        if(!object.Visible || object.IsLight || glm::any(glm::lessThan(glm::abs(object.Transform.Scale),glm::vec3(0.0001f)))) continue;
                        const auto worldToLocal=glm::inverse(object.ModelMatrix());
                        const auto from=glm::vec3(worldToLocal*glm::vec4(rayOrigin,1));
                        const auto dir=glm::vec3(worldToLocal*glm::vec4(ray,0));
                        const bool car=object.Geometry==Entity::Mesh::BMW2002;
                        const glm::vec3 low=car ? glm::vec3(-0.89f,0,-2.18f) : glm::vec3(-0.5f);
                        const glm::vec3 high=car ? glm::vec3(0.89f,1.39f,2.18f) : glm::vec3(0.5f);
                        float enter=0, leave=nearest;
                        for(int axis=0;axis<3 && enter<=leave;++axis) {
                            if(std::abs(dir[axis])<1e-7f) {
                                if(from[axis]<low[axis] || from[axis]>high[axis]) leave=-1;
                                continue;
                            }
                            const float a=(low[axis]-from[axis])/dir[axis], b=(high[axis]-from[axis])/dir[axis];
                            enter=glm::max(enter,glm::min(a,b)); leave=glm::min(leave,glm::max(a,b));
                        }
                        if (enter<=leave && enter<nearest) { nearest=enter; hit=i; }
                    }
                }
                m_SelectedEntity=hit;
                m_SelectedCarPart=m_SelectedMaterial=-1;
            }
            draw->PopClipRect();
        }
        if (m_FrameRate > 0 && clip.GetWidth()>100 && clip.GetHeight()>24) {
            char label[64];
            std::snprintf(label,sizeof(label),"%.1f FPS   %.2f ms",m_FrameRate,1000.0f/m_FrameRate);
            ImVec2 pos(clip.Min.x+8,clip.Min.y+8);
            auto* draw = ImGui::GetWindowDrawList();
            auto size = ImGui::CalcTextSize(label);
            draw->AddRectFilled(pos,ImVec2(pos.x+size.x+12,pos.y+size.y+6),IM_COL32(0,0,0,170),3);
            draw->AddText(ImVec2(pos.x+6,pos.y+3),IM_COL32_WHITE,label);
        }
        if (m_PlayMode && clip.GetWidth() > 0.0f && clip.GetHeight() > 0.0f) {
            const ImVec2 center = clip.GetCenter();
            auto* overlay = ImGui::GetWindowDrawList();
            overlay->AddCircleFilled(center, 2.5f, IM_COL32(0, 0, 0, 180));
            overlay->AddCircleFilled(center, 1.5f, IM_COL32(255, 255, 255, 220));
        }
        if (m_SceneRect.bottom > m_SceneRect.top && m_SceneRect.right > m_SceneRect.left)
            m_Camera.SetAspectRatio(static_cast<float>(m_SceneRect.right - m_SceneRect.left) /
                static_cast<float>(m_SceneRect.bottom - m_SceneRect.top));
    }
    ImGui::End();

    if (showProject) {
    if (ImGui::Begin("Project", &showProject)) {
    static int folder = 0;
    static bool assetGrid = true;
    static ImGuiTextFilter assetFilter;
    static std::filesystem::path relativeFolder;
    static char folderName[96]{};
    static std::string folderError;
    const auto assetRoot = std::filesystem::path(MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS)).parent_path();
    if (ImGui::Button("+ Folder")) {
        folderName[0] = 0;
        folderError.clear();
        ImGui::OpenPopup("New asset folder");
    }
    if (ImGui::BeginPopupModal("New asset folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", folderName, sizeof(folderName));
        if (ImGui::Button("Create")) {
            const std::filesystem::path name(folderName);
            if (name.empty() || name == "." || name == ".." || name.has_root_path() ||
                name != name.filename() || std::string_view(folderName).find_first_of("<>:\"/\\|?*") != std::string_view::npos) {
                folderError = "Enter a single folder name.";
            } else {
                std::error_code error;
                const auto parent = folder == 4 ? relativeFolder : std::filesystem::path{};
                if (std::filesystem::create_directory(assetRoot / parent / name,error)) {
                    folder = 4;
                    relativeFolder = parent / name;
                    ImGui::CloseCurrentPopup();
                } else folderError = error ? error.message() : "Folder already exists.";
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        if (!folderError.empty()) ImGui::TextWrapped("%s",folderError.c_str());
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(assetGrid ? "List view" : "Grid view")) assetGrid = !assetGrid;
    ImGui::SameLine();
    assetFilter.Draw("##AssetSearch", -1);
    ImGui::SetItemTooltip("Search assets by name");
    if (ImGui::BeginTable("Assets", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Folders", ImGuiTableColumnFlags_WidthFixed, 132.0f);
        ImGui::TableSetupColumn("Items", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();
        if (ImGui::Selectable("Assets / Folders", folder == 4)) {
            folder = 4;
            relativeFolder.clear();
        }
        ImGui::Separator();
        for (int i = 0; const char* name : {"Scenes", "Models", "Materials", "Shaders"}) {
            if (ImGui::Selectable(name, folder == i)) folder = i;
            ++i;
        }
        ImGui::TableNextColumn();
        ImGui::BeginChild("AssetList");
        try {
            if (folder == 4) {
                ImGui::TextDisabled("Assets / %s", relativeFolder.generic_string().c_str());
                if (!relativeFolder.empty() && ImGui::Button("Up")) relativeFolder = relativeFolder.parent_path();
                const auto path = assetRoot / relativeFolder;
                for (const auto& file : std::filesystem::directory_iterator(path)) {
                    const auto name = file.path().filename().string();
                    if (!assetFilter.PassFilter(name.c_str())) continue;
                    if (file.is_directory() && !file.is_symlink()) {
                        if (ImGui::Selectable(("[Folder] " + name).c_str())) relativeFolder /= file.path().filename();
                    } else ImGui::TextUnformatted(name.c_str());
                }
            } else if (folder == 0) {
                ImGui::TextDisabled("Assets / Scenes");
                ImGui::Separator();
                const char* names[] = {"BMW 2002 - Sunset","BMW 2002 - Daylight Reference","Time of Day","Demo","Basic","Empty"};
                int shown = 0;
                const int columns = glm::max(1,static_cast<int>(ImGui::GetContentRegionAvail().x / 177));
                for (int index=0;index<6;++index) {
                    if (!assetFilter.PassFilter(names[index])) continue;
                    ImGui::PushID(index);
                    if (assetGrid && shown++ % columns != 0) ImGui::SameLine();
                    bool open;
                    if (assetGrid) {
                        // File tile adapted from the vs2022 editor's ProjectPanel.
                        const ImVec2 p = ImGui::GetCursorScreenPos();
                        open = ImGui::InvisibleButton("##SceneTile", {169, 86});
                        auto* dl = ImGui::GetWindowDrawList();
                        if (ImGui::IsItemHovered())
                            dl->AddRectFilled(p, {p.x+169,p.y+86}, IM_COL32(255,255,255,20),3);
                        const ImVec2 top(p.x+65,p.y+6), bottom(p.x+104,p.y+56);
                        dl->AddRectFilled(top,bottom,IM_COL32(74,74,80,255),3);
                        dl->AddRectFilled(top,{bottom.x,top.y+13},IM_COL32(91,111,139,255),3,ImDrawFlags_RoundCornersTop);
                        const auto extension = ImGui::CalcTextSize("scene");
                        dl->AddText({p.x+(169-extension.x)*0.5f,p.y+35},IM_COL32(200,200,205,255),"scene");
                        dl->PushClipRect(p,{p.x+169,p.y+86},true);
                        const float labelWidth = ImGui::CalcTextSize(names[index]).x;
                        dl->AddText({p.x+glm::max(4.0f,(169-labelWidth)*0.5f),p.y+63},IM_COL32(220,220,224,255),names[index]);
                        dl->PopClipRect();
                        ImGui::SetItemTooltip("%s",names[index]);
                    } else open = ImGui::Selectable(names[index]);
                    ImGui::PopID();
                    if (!open) continue;
                    switch(index) {
                    case 0: OpenBMWSunset(); break;
                    case 1: OpenBMWDaylight(); break;
                    case 2: OpenNativeTimeOfDay(); break;
                    case 3: NewScene(SceneTemplate::Demo); break;
                    case 4: NewScene(SceneTemplate::Basic); break;
                    case 5: NewScene(SceneTemplate::Empty); break;
                    }
                }
            } else if (folder == 1) {
                ImGui::TextUnformatted("BMW 2002 Turbo");
                if (ImGui::Button("Add to scene")) {
                    LoadBMWModel();
                    m_Scene.CreateEntity("BMW 2002 Turbo").Geometry = Entity::Mesh::BMW2002;
                    m_SelectedEntity = static_cast<int>(entities.size()) - 1;
                    m_SelectedMaterial = -1;
                }
            } else if (folder == 3) {
                for (const auto& file : std::filesystem::directory_iterator(MyEngine::PackagedPath(L"SzData/Shaders", MYENGINE_SHADER_DIR))) {
                    if (!assetFilter.PassFilter(file.path().filename().string().c_str())) continue;
                    if ((file.path().extension() != ".hlsl" && file.path().extension() != ".hlsli")) continue;
                    if (ImGui::TreeNode(file.path().filename().string().c_str())) {
                        static std::string selected, source;
                        const auto path = file.path().string();
                        if (selected != path) {
                            std::ifstream input(file.path());
                            source.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
                            selected = path;
                        }
                        ImGui::TextUnformatted(source.c_str());
                        ImGui::TreePop();
                    }
                }
            } else {
                LoadBMWModel();
                static int newPresetIndex = 0;
                static const char* presetNames[] = {
                    "Custom Blank", "Leaf / Foliage", "Wet Asphalt", "Car Paint (ClearCoat)",
                    "Chrome / Metal", "Glass / Lens", "Gold", "Rough Concrete"
                };
                ImGui::SetNextItemWidth(180.0f);
                ImGui::Combo("##NewPreset", &newPresetIndex, presetNames, IM_ARRAYSIZE(presetNames));
                ImGui::SameLine();
                if (ImGui::Button("+ Create Material")) {
                    MaterialAsset material;
                    material.Name = std::string(presetNames[newPresetIndex]) + " Material";
                    if (newPresetIndex == 1) { // Leaf
                        material.Color = {0.18f, 0.42f, 0.08f};
                        material.Roughness = 0.58f;
                        material.TwoSided = true;
                        material.VertexCoverage = true;
                        material.AlphaCutoff = 0.333f;
                        material.LeafTransmission = 0.45f;
                    } else if (newPresetIndex == 2) { // Wet Asphalt
                        material.Color = {0.07f, 0.07f, 0.08f};
                        material.Roughness = 0.75f;
                        material.Asphalt = true;
                        material.Wetness = 0.65f;
                    } else if (newPresetIndex == 3) { // Car paint
                        material.Color = {0.05f, 0.22f, 0.65f};
                        material.Roughness = 0.15f;
                        material.ClearCoat = 0.95f;
                        material.CoatRoughness = 0.04f;
                    } else if (newPresetIndex == 4) { // Metal
                        material.Color = {0.85f, 0.85f, 0.88f};
                        material.Roughness = 0.12f;
                        material.Metallic = 1.0f;
                    } else if (newPresetIndex == 5) { // Glass
                        material.Color = {0.95f, 0.95f, 0.98f};
                        material.Roughness = 0.02f;
                        material.Opacity = 0.25f;
                        material.Lens = true;
                    } else if (newPresetIndex == 6) { // Gold
                        material.Color = {1.00f, 0.78f, 0.28f};
                        material.Roughness = 0.18f;
                        material.Metallic = 1.0f;
                    } else if (newPresetIndex == 7) { // Concrete
                        material.Color = {0.48f, 0.47f, 0.46f};
                        material.Roughness = 0.88f;
                    }
                    const std::filesystem::path materialFolder = MyEngine::PackagedPath(L"SzData/Renderer/Materials", MYENGINE_MATERIAL_ASSETS);
                    int n = 1;
                    do { material.File = materialFolder / ("Material-" + std::to_string(n++) + ".mat"); }
                    while (std::filesystem::exists(material.File));
                    SaveMaterialAsset(material);
                    m_Materials.push_back(std::move(material));
                    m_SelectedMaterial = static_cast<int>(m_Materials.size()) - 1;
                    m_SelectedEntity = -1;
                    materialStatus.clear();
                }
                ImGui::Separator();
                int shown = 0;
                const int columns = glm::max(1,static_cast<int>(ImGui::GetContentRegionAvail().x / 125));
                for (int i = 0; i < static_cast<int>(m_Materials.size()); ++i) {
                    const auto& material = m_Materials[i];
                    if (!assetFilter.PassFilter(material.Name.c_str())) continue;
                    if (assetGrid && shown++ % columns != 0) ImGui::SameLine();
                    ImGui::BeginGroup();
                    ImGui::PushID(i);
                    const auto& color = material.Color;
                    const auto pos = ImGui::GetCursorScreenPos();
                    const bool swatch = ImGui::InvisibleButton("##Preview", ImVec2(28, 28));
                    auto* preview = ImGui::GetWindowDrawList();
                    for (int ring=0; ring<12; ++ring) {
                        const float layer=ring/11.0f;
                        const float shade=0.25f+0.75f*layer;
                        const float gloss=(1-material.Roughness)*layer*layer*layer*0.38f;
                        const auto tint=glm::clamp(color*shade+glm::vec3(gloss),0.0f,1.0f);
                        preview->AddCircleFilled({pos.x+14-4*layer,pos.y+14-5*layer},13-11*layer,
                            ImGui::ColorConvertFloat4ToU32({tint.r,tint.g,tint.b,1}),24);
                    }
                    if (!assetGrid) ImGui::SameLine();
                    const auto label = assetGrid && material.Name.size()>17 ? material.Name.substr(0,14)+"..." : material.Name;
                    if (ImGui::Selectable(label.c_str(), m_SelectedMaterial == i, 0, {assetGrid ? 116.0f : 0.0f, 0}) || swatch) {
                        m_SelectedMaterial = i;
                        m_SelectedEntity = -1;
                        materialStatus.clear();
                    }
                    if (ImGui::BeginDragDropSource()) {
                        ImGui::SetDragDropPayload("MYENGINE_MATERIAL", &i, sizeof(i));
                        ImGui::TextUnformatted(material.Name.c_str());
                        ImGui::EndDragDropSource();
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",material.Name.c_str());
                    ImGui::EndGroup();
                    ImGui::PopID();
                }
            }
        } catch (const std::exception& error) {
            sceneError = error.what();
        }
        if (!sceneError.empty()) ImGui::TextWrapped("%s", sceneError.c_str());
        ImGui::EndChild();
        ImGui::EndTable();
    }
    }
    ImGui::End();
    }

    struct EditorEvent { const char* level; std::string message; };
    static std::vector<EditorEvent> events;
    static std::string lastScene, lastError, lastMaterialStatus;
    const auto appendEvent = [&](const char* level, std::string message) {
        if (events.size() == 200) events.erase(events.begin());
        events.push_back({level, std::move(message)});
    };
    if (lastScene != m_Scene.GetName()) {
        lastScene = m_Scene.GetName();
        appendEvent("Info", "Scene opened: " + lastScene);
    }
    if (lastError != sceneError) {
        lastError = sceneError;
        if (!lastError.empty()) appendEvent("Error", lastError);
    }
    if (lastMaterialStatus != materialStatus) {
        lastMaterialStatus = materialStatus;
        if (!lastMaterialStatus.empty()) appendEvent("Material", lastMaterialStatus);
    }
    if (showConsole) {
        if (ImGui::Begin("Console", &showConsole)) {
            static int selectedEvent = -1;
            static bool showInfo = true, showErrors = true, autoScroll = true;
            if (ImGui::Button("Clear")) { events.clear(); selectedEvent = -1; }
            ImGui::SameLine(); ImGui::Checkbox("Info", &showInfo);
            ImGui::SameLine(); ImGui::Checkbox("Errors", &showErrors);
            ImGui::SameLine(); ImGui::Checkbox("Auto-scroll", &autoScroll);
            static ImGuiTextFilter logFilter;
            logFilter.Draw("##FilterEvents", -1);
            ImGui::Separator();
            const float details = selectedEvent >= 0 ? ImGui::GetTextLineHeightWithSpacing()*3 : 0;
            if (ImGui::BeginChild("Events", {0,-details}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
                for (int i=0;i<static_cast<int>(events.size());++i) {
                    const auto& event=events[i];
                    const bool error=std::string_view(event.level)=="Error";
                    if (!(error ? showErrors : showInfo) || !logFilter.PassFilter(event.message.c_str())) continue;
                    const auto line=std::string("[")+event.level+"] "+event.message;
                    ImGui::PushID(i);
                    if (error) ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1,0.45f,0.4f,1));
                    if (ImGui::Selectable(line.c_str(),selectedEvent==i)) selectedEvent=i;
                    if (error) ImGui::PopStyleColor();
                    if (ImGui::BeginPopupContextItem()) {
                        if (ImGui::MenuItem("Copy")) ImGui::SetClipboardText(line.c_str());
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
                if (autoScroll && ImGui::GetScrollY()>=ImGui::GetScrollMaxY()-4) ImGui::SetScrollHereY(1);
            }
            ImGui::EndChild();
            if (selectedEvent>=0 && selectedEvent<static_cast<int>(events.size())) {
                ImGui::Separator();
                ImGui::TextWrapped("%s",events[selectedEvent].message.c_str());
            }
        }
        ImGui::End();
    }

    ProcessInput(deltaTime);
    m_ImGui->End();
}

void Application::Run(const std::filesystem::path& capturePath)
{
    using clock=std::chrono::high_resolution_clock;
    const bool referenceCapture = m_Scene.HasDaylightLook() && !capturePath.empty();
    if (referenceCapture) {
        // Fixed 1280x720 keeps reference captures comparable across runs;
        // SZENGINE_CAPTURE_SIZE=2560x1440 renders a supersampled image instead.
        int captureWidth = 1280, captureHeight = 720;
        wchar_t sizeBuffer[32]{};
        if (GetEnvironmentVariableW(L"SZENGINE_CAPTURE_SIZE", sizeBuffer, 32) > 0) {
            wchar_t* separator = std::wcschr(sizeBuffer, L'x');
            if (separator) {
                *separator = L'\0';
                const auto parsedWidth = std::wcstoul(sizeBuffer, nullptr, 10);
                const auto parsedHeight = std::wcstoul(separator + 1, nullptr, 10);
                if (parsedWidth && parsedHeight) {
                    captureWidth = static_cast<int>(parsedWidth);
                    captureHeight = static_cast<int>(parsedHeight);
                }
            }
        }
        glfwSetWindowSize(m_Window->GetNativeHandle(), captureWidth, captureHeight);
    }
    auto last=clock::now();
    auto benchmarkStart = last;
    auto fpsStart = last;
    unsigned presentedFrames = 0;
    unsigned frames = 0;
    unsigned captureFrames = 0;
    unsigned gpuSamples = 0;
    double gpuMilliseconds = 0.0;
    while(m_Running && !m_Window->ShouldClose()){
        auto now=clock::now();
        float dt=std::chrono::duration<float>(now-last).count();
        last=now;
        if (capturePath.empty() && !m_PlayPaused) {
            m_RenderTime += glm::min(dt, 0.1f);
            m_TotalTime  += glm::min(dt, 0.1f); // TotalTime növelés
        }
        if (m_AnimateSun && !m_PlayPaused) {
            m_SolarPhase = std::fmod(m_SolarPhase + glm::min(dt,0.1f) * 0.02617994f,6.2831853f);
            for (auto& sun : m_Scene.GetEntities()) {
                if (!sun.IsLight || sun.Geometry == Entity::Mesh::PointLight) continue;
                const float elevation = 0.92f * std::sin(m_SolarPhase);
                sun.Transform.Rotation.x = -glm::degrees(std::asin(elevation));
                sun.Transform.Rotation.y = glm::degrees(m_SolarAzimuth + std::atan2(0.392f * std::sin(m_SolarPhase),std::cos(m_SolarPhase)));
                sun.LightIntensity = glm::mix(0.075f,7.4f,glm::smoothstep(-0.15f,0.05f,elevation));
                sun.Color = {1.0f,0.985f,0.955f};
                break;
            }
        }
        m_Window->PollEvents();
        const auto width = m_Window->GetWidth();
        const auto height = m_Window->GetHeight();
        if (width == 0 || height == 0) {
            glfwWaitEvents();
            continue;
        }
        if (width != m_DX12->GetWidth() || height != m_DX12->GetHeight()) {
            m_DX12->OnResize(width, height);
            // GTA VI renderelők resize-ja
            if (m_PostProcessEnabled)
                m_PostProcessRenderer.Resize(m_DX12->GetDevice(), width, height);
        }
        if (m_Benchmark || referenceCapture) {
            m_SceneRect = {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
            m_Camera.SetAspectRatio(static_cast<float>(width) / static_cast<float>(height));
        } else {
            DrawUI(dt);
        }
        m_DX12->BeginFrame();
        if (m_Benchmark && frames >= 22 && m_DX12->GetGpuMilliseconds() > 0.0) {
            gpuMilliseconds += m_DX12->GetGpuMilliseconds();
            ++gpuSamples;
        }
        auto* cmd=m_DX12->GetCommandList();
        DrawScene(cmd);
        if (!capturePath.empty() && captureFrames >= m_CaptureFrame &&
            m_SceneRect.right > m_SceneRect.left && m_SceneRect.bottom > m_SceneRect.top) {
            m_DX12->CaptureFrame(m_SceneRect, capturePath);
            return;
        }
        ++captureFrames;
        if (!m_Benchmark && capturePath.empty()) {
            // A capture run never records a capture frame with the UI on top, so
            // the intermediate frames must not submit an ImGui frame either.
            m_DX12->BindMainRenderTarget();
            m_ImGui->Render(cmd);
        }
        m_DX12->EndFrame();
        ++presentedFrames;
        const auto presented = clock::now();
        const float span = std::chrono::duration<float>(presented-fpsStart).count();
        if (span >= 0.5f) {
            m_FrameRate = presentedFrames / span;
            presentedFrames = 0;
            fpsStart = presented;
        }
        if (m_Benchmark) {
            ++frames;
            if (frames == 20) benchmarkStart = clock::now();
            if (frames == 142) {
                const double elapsed = std::chrono::duration<double>(clock::now() - benchmarkStart).count();
                if (!gpuSamples) throw std::runtime_error("No GPU timestamp results");
                std::cout << "[Benchmark] BMW " << m_DX12->GetWidth() << 'x' << m_DX12->GetHeight()
                          << ", " << gpuSamples << " GPU samples, " << 122.0 / elapsed << " submitted FPS, "
                          << gpuMilliseconds / gpuSamples << " ms GPU average" << std::endl;
                return;
            }
        }
    }
}

} // namespace MyEngine
