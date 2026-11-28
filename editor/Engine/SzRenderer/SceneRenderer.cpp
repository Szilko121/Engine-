#include "Core/Application.hpp"
#include "SzRenderer/SceneRenderer.h"
#include <unordered_set>
#include <cstring>

namespace sz {
using namespace rhi;
namespace {
struct FrameConstants { float viewProj[16]; float cameraPos[4], lightDir[4], lightColor[4], ambientSky[4], ambientGround[4]; };
struct ObjectConstants { float world[16], normal[16], color[4]; };
static_assert(sizeof(ObjectConstants) == 36 * 4, "root constant count mismatch");

D3D12_GRAPHICS_PIPELINE_STATE_DESC BasePso(ID3D12RootSignature* rs, const std::vector<u8>& vs, const std::vector<u8>& ps,
                                           const D3D12_INPUT_ELEMENT_DESC* il, UINT ilCount, D3D12_FILL_MODE fill, D3D12_CULL_MODE cull,
                                           INT bias, FLOAT slopeBias, bool depthWrite, D3D12_PRIMITIVE_TOPOLOGY_TYPE topo) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = rs;
    d.VS = {vs.data(), vs.size()}; d.PS = {ps.data(), ps.size()};
    d.InputLayout = {il, ilCount};
    d.RasterizerState = {fill, cull, FALSE, bias, 0.0f, slopeBias, TRUE, FALSE, FALSE, 0, D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF};
    D3D12_RENDER_TARGET_BLEND_DESC rt{FALSE, FALSE, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_BLEND_ONE, D3D12_BLEND_ZERO,
                                      D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, D3D12_COLOR_WRITE_ENABLE_ALL};
    d.BlendState.RenderTarget[0] = rt;
    D3D12_DEPTH_STENCILOP_DESC so{D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
    d.DepthStencilState = {TRUE, depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO, D3D12_COMPARISON_FUNC_LESS_EQUAL, FALSE, 0xFF, 0xFF, so, so};
    d.SampleMask = UINT_MAX; d.PrimitiveTopologyType = topo; d.NumRenderTargets = 1;
    d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; d.DSVFormat = DXGI_FORMAT_D32_FLOAT; d.SampleDesc.Count = 1;
    return d;
}
}

void SceneRenderer::SetMaterialPreview(const std::string& assetPath, const MyEngine::MaterialAsset& material) {
    m_previewMaterialPath = assetPath;
    m_previewMaterial = std::make_shared<MyEngine::MaterialAsset>(material);
    m_hasMaterialPreview = true;
}

SceneRenderer::SceneRenderer(Device& dev, ShaderCompiler& sc, const fs::path& shaderDir) : m_dev(dev) {
    fs::path file = shaderDir / "Mesh.hlsl";
    auto vsMesh = sc.CompileFile(file, "VSMesh", ShaderStage::Vertex), psMesh = sc.CompileFile(file, "PSMesh", ShaderStage::Pixel),
         psColor = sc.CompileFile(file, "PSColor", ShaderStage::Pixel), vsLine = sc.CompileFile(file, "VSLine", ShaderStage::Vertex),
         psLine = sc.CompileFile(file, "PSLine", ShaderStage::Pixel);
    for (const std::string* e : {vsMesh ? nullptr : &vsMesh.error(), psMesh ? nullptr : &psMesh.error(), psColor ? nullptr : &psColor.error(),
                                 vsLine ? nullptr : &vsLine.error(), psLine ? nullptr : &psLine.error()})
        if (e) throw RhiError(*e);

    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; params[0].Descriptor = {0, 0}; params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; params[1].Constants = {1, 0, 36}; params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rsd{2, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &err)))
        throw RhiError(std::string("Root signature serialization failed: ") + (err ? (const char*)err->GetBufferPointer() : "?"));
    SZ_HR(dev.Get()->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_rootSig)));

    D3D12_INPUT_ELEMENT_DESC meshIl[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
    D3D12_INPUT_ELEMENT_DESC lineIl[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
    auto make = [&](D3D12_GRAPHICS_PIPELINE_STATE_DESC d, ComPtr<ID3D12PipelineState>& out, const wchar_t* name) {
        SZ_HR(dev.Get()->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&out))); out->SetName(name);
    };
    auto tri = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    make(BasePso(m_rootSig.Get(), vsMesh.value(), psMesh.value(), meshIl, 3, D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_BACK, 0, 0, true, tri), m_psoSolid, L"SzPsoSolid");
    make(BasePso(m_rootSig.Get(), vsMesh.value(), psColor.value(), meshIl, 3, D3D12_FILL_MODE_WIREFRAME, D3D12_CULL_MODE_NONE, 0, 0, true, tri), m_psoWire, L"SzPsoWire");
    make(BasePso(m_rootSig.Get(), vsMesh.value(), psColor.value(), meshIl, 3, D3D12_FILL_MODE_WIREFRAME, D3D12_CULL_MODE_NONE, -2000, -2.0f, false, tri), m_psoOutline, L"SzPsoOutline");
    auto linePso = BasePso(m_rootSig.Get(), vsLine.value(), psLine.value(), lineIl, 2, D3D12_FILL_MODE_SOLID,
        D3D12_CULL_MODE_NONE, 0, 0, false, D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE);
    auto& lineBlend = linePso.BlendState.RenderTarget[0];
    lineBlend.BlendEnable = TRUE;
    lineBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    lineBlend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    lineBlend.BlendOp = D3D12_BLEND_OP_ADD;
    lineBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
    lineBlend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    lineBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    make(linePso, m_psoLines, L"SzPsoLines");
}

SceneRenderer::~SceneRenderer() { m_targets.clear(); for (auto& m : m_meshes) { m.vb.reset(); m.ib.reset(); } }

ViewTarget& SceneRenderer::AcquireTarget(u32 id, UINT w, UINT h) {
    w = std::max(w, 16u); h = std::max(h, 16u);
    ViewTarget& t = m_targets[id];
    t.id = id;
    if (t.color && t.color->Width() == w && t.color->Height() == h) return t;
    TextureDesc c; c.width = w; c.height = h; c.format = DXGI_FORMAT_R8G8B8A8_UNORM; c.renderTarget = true; c.shaderResource = true;
    c.initialState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE; c.name = L"SzViewColor";
    for (int i = 0; i < 4; ++i) c.clearColor[i] = kClear[i];
    TextureDesc d; d.width = w; d.height = h; d.format = DXGI_FORMAT_D32_FLOAT; d.depthStencil = true; d.shaderResource = false;
    d.initialState = D3D12_RESOURCE_STATE_DEPTH_WRITE; d.name = L"SzViewDepth";
    t.color = m_dev.CreateTexture(c);        // previous textures are released via the deferred queue
    t.depth = m_dev.CreateTexture(d);
    // ImGui may sample a newly allocated view before its first queued render.
    // Initialize the entire color subresource even when D3D12MA reuses heap memory.
    auto* cmd = m_dev.Cmd();
    t.color->Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->ClearRenderTargetView(t.color->rtv.cpu, kClear, 0, nullptr);
    t.color->Transition(cmd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    t.rendered = false;
    return t;
}

SceneRenderer::GpuMesh& SceneRenderer::GetMesh(BuiltinMesh type) {
    GpuMesh& m = m_meshes[(int)type];
    if (m.vb) return m;
    MeshData data = MakeBuiltinMesh(type);
    m.vb = m_dev.CreateStaticBuffer(data.vertices.data(), data.vertices.size() * sizeof(Vertex), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, L"SzBuiltinVB");
    m.ib = m_dev.CreateStaticBuffer(data.indices.data(), data.indices.size() * sizeof(u32), D3D12_RESOURCE_STATE_INDEX_BUFFER, L"SzBuiltinIB");
    m.vbv = {m.vb->GpuAddress(), (UINT)(data.vertices.size() * sizeof(Vertex)), sizeof(Vertex)};
    m.ibv = {m.ib->GpuAddress(), (UINT)(data.indices.size() * sizeof(u32)), DXGI_FORMAT_R32_UINT};
    m.indexCount = (UINT)data.indices.size();
    return m;
}

void SceneRenderer::Render(const Scene& scene, const RenderView& v, ViewTarget& t) {
    ID3D12GraphicsCommandList* cmd = m_dev.Cmd();
    m_stats = {};
    t.color->Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET);
    t.depth->Transition(cmd, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = t.color->rtv.cpu, dsv = t.depth->dsv.cpu;
    cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    cmd->ClearRenderTargetView(rtv, kClear, 0, nullptr);
    if (!v.wireframe) RenderNative(scene,v,t);
    cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    D3D12_VIEWPORT vp{0, 0, (float)t.color->Width(), (float)t.color->Height(), 0.0f, 1.0f};
    D3D12_RECT sr{0, 0, (LONG)t.color->Width(), (LONG)t.color->Height()};
    cmd->RSSetViewports(1, &vp); cmd->RSSetScissorRects(1, &sr);

    // First enabled directional light (default: Unity-like 50/-30 rotation).
    Vec3 lightDir = Normalize(-TransformVector(RotationEuler({50, -30, 0}), {0, 0, 1}));
    Vec3 lightColor{1.0f, 0.96f, 0.9f}; float intensity = 1.0f; bool found = false;
    std::function<void(const GameObject*)> findLight = [&](const GameObject* o) {
        if (found || !o->active) return;
        if (auto* l = o->Get<Light>(); l && l->enabled && l->type == LightType::Directional) {
            Mat4 w = o->GetTransform().WorldMatrix();
            lightDir = Normalize(-TransformVector(w, {0, 0, 1}));
            lightColor = {std::pow(l->color.x, 2.2f), std::pow(l->color.y, 2.2f), std::pow(l->color.z, 2.2f)}; intensity = l->intensity; found = true; return;
        }
        for (auto* c : o->children) findLight(c);
    };
    for (auto* r : scene.Roots()) findLight(r);

    FrameConstants fc{};
    Mat4 vpm = v.proj * v.view; std::memcpy(fc.viewProj, vpm.m, 64);
    float cam[4] = {v.cameraPos.x, v.cameraPos.y, v.cameraPos.z, 1}; std::memcpy(fc.cameraPos, cam, 16);
    float ld[4] = {lightDir.x, lightDir.y, lightDir.z, 0}; std::memcpy(fc.lightDir, ld, 16);
    float lc[4] = {lightColor.x * intensity, lightColor.y * intensity, lightColor.z * intensity, 1}; std::memcpy(fc.lightColor, lc, 16);
    float sky[4] = {0.18f, 0.24f, 0.34f, 1}, gnd[4] = {0.10f, 0.09f, 0.08f, 1};
    std::memcpy(fc.ambientSky, sky, 16); std::memcpy(fc.ambientGround, gnd, 16);
    UploadAllocation up = m_dev.AllocateUpload(sizeof(fc));
    std::memcpy(up.cpu, &fc, sizeof(fc));

    cmd->SetGraphicsRootSignature(m_rootSig.Get());
    cmd->SetGraphicsRootConstantBufferView(0, up.gpu);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->SetPipelineState(v.wireframe ? m_psoWire.Get() : m_psoSolid.Get());

    std::unordered_set<u64> sel; if (v.selected) sel.insert(v.selected->begin(), v.selected->end());
    struct Overlay { GpuMesh* mesh; Mat4 world; };
    std::vector<Overlay> overlays;
    auto draw = [&](GpuMesh& m, const Mat4& world, const float* color) {
        ObjectConstants oc; Mat4 nm = NormalMatrix(world);
        std::memcpy(oc.world, world.m, 64); std::memcpy(oc.normal, nm.m, 64); std::memcpy(oc.color, color, 16);
        cmd->SetGraphicsRoot32BitConstants(1, 36, &oc, 0);
        cmd->IASetVertexBuffers(0, 1, &m.vbv); cmd->IASetIndexBuffer(&m.ibv);
        cmd->DrawIndexedInstanced(m.indexCount, 1, 0, 0, 0);
        ++m_stats.drawCalls; m_stats.triangles += m.indexCount / 3;
    };
    const float wireColor[4] = {0.78f, 0.80f, 0.82f, 1.0f};
    std::function<void(const GameObject*, const Mat4&)> visit = [&](const GameObject* o, const Mat4& parentWorld) {
        if (!o->active || o->editorHidden) return;                   // hides the whole subtree
        Mat4 world = parentWorld * o->GetTransform().LocalMatrix();
        auto* mf = o->Get<MeshFilter>(); auto* mr = o->Get<MeshRenderer>();
        if (mf && mr && mf->enabled && mr->enabled) {
            GpuMesh& m = GetMesh(mf->mesh);
            float color[4] = {mr->baseColor.x, mr->baseColor.y, mr->baseColor.z, mr->baseColor.w};
            draw(m, world, v.wireframe ? wireColor : color);
            ++m_stats.objects;
            if (sel.count(o->id)) overlays.push_back({&m, world});
        }
        for (auto* c : o->children) visit(c, world);
    };
    if (v.wireframe) for (auto* r : scene.Roots()) visit(r, Mat4::Identity());

    if (!overlays.empty()) {
        cmd->SetPipelineState(m_psoOutline.Get());
        const float orange[4] = {1.0f, 0.62f, 0.12f, 1.0f};
        for (auto& o : overlays) draw(*o.mesh, o.world, orange);
    }
    if (v.lines && !v.lines->empty()) {
        u64 bytes = v.lines->size() * sizeof(LineVertex);
        if (bytes <= kUploadRingSize / 4) {
            UploadAllocation lu = m_dev.AllocateUpload(bytes, 16);
            std::memcpy(lu.cpu, v.lines->data(), bytes);
            D3D12_VERTEX_BUFFER_VIEW lv{lu.gpu, (UINT)bytes, sizeof(LineVertex)};
            cmd->SetPipelineState(m_psoLines.Get());
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
            cmd->IASetVertexBuffers(0, 1, &lv);
            cmd->DrawInstanced((UINT)v.lines->size(), 1, 0, 0);
            ++m_stats.drawCalls;
        } else SZ_WARN("Renderer", "Too many debug lines ({}), skipped", v.lines->size());
    }
    t.color->Transition(cmd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    t.rendered = true;
}
} // namespace sz
