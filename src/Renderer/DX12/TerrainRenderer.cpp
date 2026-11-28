#include "Renderer/DX12/RendererPipelineDefaults.hpp"
// ===========================================================================
// TerrainRenderer.cpp  –  Nyílt világ terep DX12 implementáció
// Diamond-Square/Perlin heightmap generálás, tesszellált patch renderelés
// ===========================================================================

#include "Renderer/DX12/TerrainRenderer.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <glm/gtc/noise.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <cstring>
#include <random>
#include <algorithm>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine
{

// GPU Terrain CB (megfelel a Terrain.hlsl TerrainCB-nek)
struct TerrainCBData
{
    glm::mat4 TerrViewProj;
    glm::vec4 TerrainSize;
    glm::vec4 TerrainLOD;
    glm::vec4 TerrainLayer[4];
    glm::vec4 TerrainBlend;
};

// ---- Init ------------------------------------------------------------------
bool TerrainRenderer::Init(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList,
                           ID3D12RootSignature* /*rootSig_unused*/, UINT sampleCount)
{
    // ---- Saját root signature (space4, elkülönített) -----------------------
    {
        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].Descriptor.RegisterSpace  = 4; // space4
        params[0].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[1].Descriptor.ShaderRegister = 0;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        D3D12_DESCRIPTOR_RANGE textures{};
        textures.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        textures.NumDescriptors = 10;
        textures.BaseShaderRegister = 10;
        textures.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable = {1, &textures};
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_STATIC_SAMPLER_DESC samp{};
        samp.Filter         = D3D12_FILTER_ANISOTROPIC;
        samp.MaxAnisotropy  = 8;
        samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samp.ShaderRegister = 3;
        samp.RegisterSpace  = 0;
        samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        const D3D12_ROOT_SIGNATURE_DESC rsDesc{3, params, 1, &samp,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        ComPtr<ID3DBlob> blob, err;
        if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1,
                &blob, &err)) ||
            FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(),
                blob->GetBufferSize(), IID_PPV_ARGS(&m_OwnRootSig))))
        {
            OutputDebugStringW(L"[TerrainRenderer] Root signature creation failed\n");
            return false;
        }
        m_RootSig = m_OwnRootSig.Get();
    }

    // ---- Default rétegek ---------------------------------------------------
    Settings.Layers[0].Tiling    = 8.0f;  Settings.Layers[0].Roughness = 0.90f; // agyag/talaj
    Settings.Layers[1].Tiling    = 6.0f;  Settings.Layers[1].Roughness = 0.75f; // fű
    Settings.Layers[2].Tiling    = 3.0f;  Settings.Layers[2].Roughness = 0.65f; // kő/szikla
    Settings.Layers[3].Tiling    = 2.0f;  Settings.Layers[3].Roughness = 0.30f; // hó

    // ---- Terrain CB --------------------------------------------------------
    UINT64 cbSize = (sizeof(TerrainCBData) + 255) & ~255;
    D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
    D3D12_RESOURCE_DESC   rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = cbSize; rd.Height = 1; rd.DepthOrArraySize = 1;
    rd.MipLevels = 1; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_TerrainCB))))
        return false;
    m_TerrainCB->Map(0, nullptr, &m_MappedTerrainCB);

    // ---- PSO kompilálás (tesszellálás: HS + DS) ----------------------------

    std::wstring shaderPath = std::wstring(MYENGINE_SHADER_DIR) + L"/Terrain.hlsl";

    auto vsBlob = CompileShaderFile(shaderPath, L"TerrainVS", L"vs_6_0");
    auto hsBlob = CompileShaderFile(shaderPath, L"TerrainHS", L"hs_6_0");
    auto dsBlob = CompileShaderFile(shaderPath, L"TerrainDS", L"ds_6_0");
    auto psBlob = CompileShaderFile(shaderPath, L"TerrainPS", L"ps_6_0");

    if (!vsBlob || !hsBlob || !dsBlob || !psBlob)
    {
        // Ha a shader kompilálás nem sikerül (pl. fejlesztés közben),
        // csak logolunk és nem inicializálunk
        OutputDebugStringW(L"[TerrainRenderer] Shader compile failed.\n");
        // Folytatjuk tessellálás nélkül is
    }
    else
    {
        D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 12,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = m_RootSig;
        psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
        psoDesc.HS = { hsBlob->GetBufferPointer(), hsBlob->GetBufferSize() };
        psoDesc.DS = { dsBlob->GetBufferPointer(), dsBlob->GetBufferSize() };
        psoDesc.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
        psoDesc.InputLayout   = { inputLayout, _countof(inputLayout) };
        psoDesc.RasterizerState   = DefaultRasterizer();
        psoDesc.BlendState        = DefaultBlend();
        psoDesc.DepthStencilState = DefaultDepthStencil();
        psoDesc.SampleMask        = UINT_MAX;
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
        psoDesc.NumRenderTargets  = 2;
        psoDesc.RTVFormats[0]     = DX12Context::SceneColorFormat;
        psoDesc.RTVFormats[1]     = DXGI_FORMAT_R32G32B32A32_FLOAT;
        psoDesc.DSVFormat         = DXGI_FORMAT_D32_FLOAT;
        psoDesc.SampleDesc.Count  = sampleCount;
        psoDesc.SampleDesc.Quality= 0;

        if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_TerrainPSO))))
            return false;
    }

    // ---- Procedurális heightmap generálás ---------------------------------
    GenerateHeightmap(1024, 1.0f, 0.65f, 42);
    UploadHeightmap(device, cmdList);

    BuildPatchGrid(device);
    UploadTerrainCB();

    m_Initialized = true;
    return true;
}

// ---- Procedurális heightmap: Fractal Brownian Motion (GLM Perlin) -----------
void TerrainRenderer::GenerateHeightmap(UINT resolution, float scale,
                                        float roughness, unsigned seed)
{
    m_HMResolution = resolution;
    m_HeightData.resize(resolution * resolution, 0.0f);
    m_SplatData.resize(resolution * resolution, glm::u8vec4(255, 0, 0, 0));

    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> dist(-1000.0f, 1000.0f);
    glm::vec2 offset(dist(rng), dist(rng));

    float maxH = 0.0f;
    for (UINT z = 0; z < resolution; ++z)
    for (UINT x = 0; x < resolution; ++x)
    {
        float fx = (float)x / resolution;
        float fz = (float)z / resolution;
        glm::vec2 uv = glm::vec2(fx, fz) * scale + offset;

        // FBM 6 oktávval
        float h = 0.0f, amp = 0.5f, freq = 1.0f;
        for (int oct = 0; oct < 6; ++oct)
        {
            h    += amp * (glm::perlin(uv * freq) * 0.5f + 0.5f);
            amp  *= roughness;
            freq *= 2.17f;
        }

        // Partszegély: szélek felé 0
        float edgeDist = std::min({ fx, fz, 1.0f-fx, 1.0f-fz });
        h *= glm::smoothstep(0.0f, 0.15f, edgeDist);

        m_HeightData[z * resolution + x] = h;
        maxH = std::max(maxH, h);
    }

    // Normalizálás
    if (maxH > 0.0f)
        for (auto& v : m_HeightData) v /= maxH;

    // ---- Splat map számítás (meredekség és magasság alapján) ----------------
    for (UINT z = 1; z + 1 < resolution; ++z)
    for (UINT x = 1; x + 1 < resolution; ++x)
    {
        float h  = m_HeightData[z * resolution + x];
        float hL = m_HeightData[z * resolution + x - 1];
        float hR = m_HeightData[z * resolution + x + 1];
        float hD = m_HeightData[(z-1) * resolution + x];
        float hU = m_HeightData[(z+1) * resolution + x];

        float dh = glm::length(glm::vec2(hR - hL, hU - hD)) * 8.0f;
        float steepness = glm::clamp(dh, 0.0f, 1.0f);

        // Réteg döntés:
        // R=talaj (alacsony+lapos), G=fű (közepes), B=szikla (meredek), A=hó (magas)
        float snow  = glm::smoothstep(0.75f, 0.90f, h);
        float rock  = glm::smoothstep(0.4f, 0.7f, steepness) * (1.0f - snow);
        float grass = glm::smoothstep(0.1f, 0.4f, h) * (1.0f - rock) * (1.0f - snow);
        float soil  = glm::max(0.0f, 1.0f - rock - grass - snow);

        m_SplatData[z * resolution + x] = glm::u8vec4(
            (uint8_t)(soil  * 255.0f),
            (uint8_t)(grass * 255.0f),
            (uint8_t)(rock  * 255.0f),
            (uint8_t)(snow  * 255.0f)
        );
    }

    m_SplatDirty = true;
}

// ---- Height lekérdezés CPU-n ----------------------------------------------
float TerrainRenderer::SampleHeight(float wx, float wz) const
{
    if (m_HMResolution == 0 || m_HeightData.empty()) return 0.0f;

    float fx = (wx + Settings.WidthMeters * 0.5f) / Settings.WidthMeters;
    float fz = (wz + Settings.HeightMeters * 0.5f) / Settings.HeightMeters;
    fx = glm::clamp(fx, 0.0f, 1.0f);
    fz = glm::clamp(fz, 0.0f, 1.0f);

    float px = fx * (m_HMResolution - 1);
    float pz = fz * (m_HMResolution - 1);
    int   ix = (int)px, iz = (int)pz;
    float tx = px - ix, tz = pz - iz;

    auto Get = [&](int x, int z) -> float {
        x = glm::clamp(x, 0, (int)m_HMResolution - 1);
        z = glm::clamp(z, 0, (int)m_HMResolution - 1);
        return m_HeightData[z * m_HMResolution + x];
    };

    float h00 = Get(ix, iz), h10 = Get(ix+1, iz);
    float h01 = Get(ix, iz+1), h11 = Get(ix+1, iz+1);
    float h = glm::mix(glm::mix(h00, h10, tx), glm::mix(h01, h11, tx), tz);
    return h * Settings.MaxHeightM + Settings.HeightOffset;
}

glm::vec3 TerrainRenderer::SampleNormal(float wx, float wz) const
{
    float step = Settings.WidthMeters / m_HMResolution;
    float hL = SampleHeight(wx - step, wz);
    float hR = SampleHeight(wx + step, wz);
    float hD = SampleHeight(wx, wz - step);
    float hU = SampleHeight(wx, wz + step);
    return glm::normalize(glm::vec3(hL - hR, 2.0f * step, hD - hU));
}

// ---- Heightmap GPU feltöltés ----------------------------------------------
void TerrainRenderer::UploadHeightmap(ID3D12Device* device,
                                      ID3D12GraphicsCommandList* cmd)
{
    UINT res = m_HMResolution;

    // R16_UNORM textúra
    D3D12_HEAP_PROPERTIES defHP{ D3D12_HEAP_TYPE_DEFAULT };
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = res; td.Height = res;
    td.DepthOrArraySize = 1; td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R16_UNORM;
    td.SampleDesc.Count = 1;

    device->CreateCommittedResource(&defHP, D3D12_HEAP_FLAG_NONE, &td,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_HeightmapTex));

    // R16 konverzió
    std::vector<uint16_t> r16(res * res);
    for (size_t i = 0; i < m_HeightData.size(); ++i)
        r16[i] = (uint16_t)(glm::clamp(m_HeightData[i], 0.0f, 1.0f) * 65535.0f);

    // Upload buffer
    UINT64 uploadSize;
    device->GetCopyableFootprints(&td, 0, 1, 0, nullptr, nullptr, nullptr, &uploadSize);

    D3D12_HEAP_PROPERTIES upHP{ D3D12_HEAP_TYPE_UPLOAD };
    D3D12_RESOURCE_DESC upRD{};
    upRD.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    upRD.Width = uploadSize; upRD.Height = 1; upRD.DepthOrArraySize = 1;
    upRD.MipLevels = 1; upRD.SampleDesc.Count = 1;
    upRD.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    device->CreateCommittedResource(&upHP, D3D12_HEAP_FLAG_NONE, &upRD,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_HeightmapUpload));

    // CPU feltöltés
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
    device->GetCopyableFootprints(&td, 0, 1, 0, &layout, nullptr, nullptr, nullptr);
    uint8_t* mapped;
    m_HeightmapUpload->Map(0, nullptr, (void**)&mapped);
    for (UINT z = 0; z < res; ++z)
        memcpy(mapped + z * layout.Footprint.RowPitch,
               r16.data() + z * res, res * sizeof(uint16_t));
    m_HeightmapUpload->Unmap(0, nullptr);

    // GPU copy
    D3D12_TEXTURE_COPY_LOCATION dst{}; dst.pResource=m_HeightmapTex.Get(); dst.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION src{}; src.pResource=m_HeightmapUpload.Get(); src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; src.PlacedFootprint=layout;
    cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

    D3D12_RESOURCE_BARRIER barrier = TransitionResource(
        m_HeightmapTex.Get(),
        D3D12_RESOURCE_STATE_COPY_DEST,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    cmd->ResourceBarrier(1, &barrier);
}

// ---- Terrain CB feltöltés -------------------------------------------------
void TerrainRenderer::UploadTerrainCB(const glm::mat4& viewProj)
{
    if (!m_MappedTerrainCB) return;

    TerrainCBData cb{};
    cb.TerrViewProj = viewProj;
    cb.TerrainSize  = glm::vec4(Settings.WidthMeters, Settings.HeightMeters,
                                Settings.MaxHeightM, Settings.HeightOffset);
    cb.TerrainLOD   = glm::vec4(Settings.PatchSizeMeters, Settings.MaxDistance,
                                Settings.MaxTessFactor, Settings.LODBias);
    for (int i = 0; i < 4; ++i)
        cb.TerrainLayer[i] = glm::vec4(Settings.Layers[i].Tiling,
                                       Settings.Layers[i].Roughness,
                                       Settings.Layers[i].Metallic,
                                       Settings.Layers[i].BlendSharpness);
    cb.TerrainBlend = glm::vec4(Settings.CliffSteepness,
                                Settings.SnowHeight / Settings.MaxHeightM,
                                Settings.WetThreshold, Settings.ErosionStrength);
    memcpy(m_MappedTerrainCB, &cb, sizeof(cb));
}

// ---- Patch grid (egyszerű quad háló, tesszellálás bővíti) ----------------
void TerrainRenderer::BuildPatchGrid(ID3D12Device* device)
{
    UINT nx = (UINT)(Settings.WidthMeters  / Settings.PatchSizeMeters);
    UINT nz = (UINT)(Settings.HeightMeters / Settings.PatchSizeMeters);
    m_PatchCount = nx * nz;

    struct PatchVert { float x, y, z; float u, v; };
    // Csak a 4 corner-t tároljuk per patch, a tess bővíti
    std::vector<PatchVert> verts;
    verts.reserve(m_PatchCount * 4);
    m_Patches.reserve(m_PatchCount);

    float startX = -Settings.WidthMeters  * 0.5f;
    float startZ = -Settings.HeightMeters * 0.5f;

    for (UINT z = 0; z < nz; ++z)
    for (UINT x = 0; x < nx; ++x)
    {
        float wx0 = startX + x * Settings.PatchSizeMeters;
        float wz0 = startZ + z * Settings.PatchSizeMeters;
        float wx1 = wx0 + Settings.PatchSizeMeters;
        float wz1 = wz0 + Settings.PatchSizeMeters;

        float u0 = (float)x / nx, u1 = (float)(x+1) / nx;
        float v0 = (float)z / nz, v1 = (float)(z+1) / nz;

        verts.push_back({ wx0, 0, wz0, u0, v0 });
        verts.push_back({ wx1, 0, wz0, u1, v0 });
        verts.push_back({ wx0, 0, wz1, u0, v1 });
        verts.push_back({ wx1, 0, wz1, u1, v1 });

        m_Patches.push_back({ glm::vec3((wx0+wx1)*0.5f, 0.0f, (wz0+wz1)*0.5f),
                              Settings.PatchSizeMeters });
    }

    // VB feltöltés
    UINT64 vbSize = verts.size() * sizeof(PatchVert);
    D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = vbSize; rd.Height = 1; rd.DepthOrArraySize = 1;
    rd.MipLevels = 1; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_PatchVB));

    void* mapped;
    m_PatchVB->Map(0, nullptr, &mapped);
    memcpy(mapped, verts.data(), vbSize);
    m_PatchVB->Unmap(0, nullptr);

    m_PatchVBView.BufferLocation = m_PatchVB->GetGPUVirtualAddress();
    m_PatchVBView.SizeInBytes    = (UINT)vbSize;
    m_PatchVBView.StrideInBytes  = sizeof(PatchVert);
}

// ---- Render ---------------------------------------------------------------
void TerrainRenderer::Render(ID3D12GraphicsCommandList* cmd,
                             const glm::vec3& cameraPos,
                             const glm::mat4& viewProj,
                             D3D12_GPU_VIRTUAL_ADDRESS frameCBAddr)
{
    if (!m_Initialized || !m_TerrainPSO) return;
    // Layer import and SRV-table upload must finish before any textured terrain draw.
    if (!m_HeightmapTex || !m_SplatMapTex) return;
    for (int layer = 0; layer < 4; ++layer)
        if (!m_LayerAlbedos[layer] || !m_LayerNormals[layer]) return;

    if (m_OwnRootSig) cmd->SetGraphicsRootSignature(m_OwnRootSig.Get());
    UploadTerrainCB(viewProj);
    cmd->SetPipelineState(m_TerrainPSO.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
    cmd->IASetVertexBuffers(0, 1, &m_PatchVBView);
    cmd->SetGraphicsRootConstantBufferView(0, m_TerrainCB->GetGPUVirtualAddress());
    cmd->SetGraphicsRootConstantBufferView(1, frameCBAddr);

    // Frustum + LOD culling a patchekre
    for (UINT i = 0; i < m_PatchCount; ++i)
    {
        float dist = glm::length(m_Patches[i].center - cameraPos);
        if (dist > Settings.MaxDistance * 1.5f) continue;

        // 4 vertex per patch (tesszellálás bővíti)
        cmd->DrawInstanced(4, 1, i * 4, 0);
    }
}

// ---- UploadSplatMap -------------------------------------------------------
// Splat map feltoltese a GPU-ra (4 csatorna: reteg sulyok)
void TerrainRenderer::UploadSplatMap(ID3D12Device* device, ID3D12GraphicsCommandList* cmd)
{
    // Stub: a splat map a heightmap-bol automatikusan generalodik a shaderben.
    // Teljes implementacio: 4-csatornas R8G8B8A8 texturat generalunk es feltoltunk.
    // Ha nincs SplatMapTex, a shader az automatikus retegblending-et hasznalja.
    (void)device; (void)cmd;
}
// ---- Shutdown -------------------------------------------------------------
void TerrainRenderer::Shutdown()
{
    if (m_TerrainCB && m_MappedTerrainCB)
        m_TerrainCB->Unmap(0, nullptr);
    m_MappedTerrainCB = nullptr;
    m_TerrainPSO.Reset();
    m_HeightmapTex.Reset();
    m_HeightmapUpload.Reset();
    m_SplatMapTex.Reset();
    m_PatchVB.Reset();
    m_TerrainCB.Reset();
    m_Initialized = false;
}

} // namespace MyEngine
