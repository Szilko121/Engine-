#pragma once
#include "Renderer/DX12/DX12TraceScene.hpp"
#include <memory>
#include <string>
#include <vector>

namespace MyEngine {
// ---------------------------------------------------------------------------
// SzEngine dynamic global illumination (Lumen-derived design).
//
// Pass 1 - irradiance probe volume (DDGITrace.hlsl): a camera-attached grid of
//   first-order directional radiance probes with six directional distance
//   moments; trace the TLAS and gather shadowed sun, local lights and bounce.
// Pass 2 - screen-space gather (GIScreen.hlsl): short-range hemisphere rays
//   per 2x2 pixel tile from the G-buffer, motion/depth/normal history and
//   a bilateral full-resolution resolve into the scene colour.
// ---------------------------------------------------------------------------
class DX12DDGI {
public:
    struct Settings {
        bool enabled=true;
        float spacing=2.0f, hysteresis=0.95f, intensity=1.0f;
        bool relocation=true, classification=true;
        int rays=128, debug=0;
    } settings;
    // 32 fixed diagnostic rays leave no radiance rays at a 32-ray budget.
    static constexpr int NormalizeRays(int n) { return n<96?64:n<192?128:n<384?256:512; }
    DX12DDGI();
    ~DX12DDGI();
    bool Update(ID3D12Device*,ID3D12GraphicsCommandList*,UINT frame,UINT view,
        UINT64 tlas,const std::vector<TraceInstance>&,glm::vec3 center,
        glm::vec4 sun,glm::vec4 sunColor,float skyIntensity,UINT64 atmosphere,UINT64 lights,
        ID3D12Resource* shadow,UINT64 lightSignature);
    void Bind(ID3D12GraphicsCommandList*,UINT view) const;
    void End(ID3D12GraphicsCommandList*,UINT view) const;
    void Reset() { ++revision; }

    // Inputs for the screen-space gather; every resource is read only, and the
    // output colour target is owned by this class.
    struct ScreenInputs {
        ID3D12Resource* color=nullptr;
        ID3D12Resource* geometry=nullptr;
        ID3D12Resource* motion=nullptr;
        ID3D12Resource* albedo=nullptr;
        ID3D12Resource* probeContribution=nullptr;
        ID3D12Resource* diffuseResponse=nullptr;
        UINT64 tlas=0;
        D3D12_GPU_VIRTUAL_ADDRESS materials=0,lights=0,atmosphere=0;
        glm::vec4 sun{0,0,1,0};        // xyz = direction toward the sun, w = jitter seed
        glm::vec4 sunColor{1,1,1,1};   // xyz = solar radiance, w = sky fill scale
        float traceMax=2.5f,reset=0.0f,intensity=1.0f;
        UINT msaaSamples=1;
        UINT width=0,height=0;
        int left=0,top=0;
        glm::mat4 clipToWorld{1};
    };
    // Runs the gather + composite inside the current render target state and
    // leaves the composited colour in Output(); the caller copies it back.
    bool CompositeGI(ID3D12Device*,ID3D12GraphicsCommandList*,UINT frame,UINT view,const ScreenInputs&);
    ID3D12Resource* Output(UINT view) const;
    bool ScreenReady() const { return !screenFailed; }

    const std::string& Status() const { return status; }
    float HistoryConfidence(UINT view) const;
    D3D12_GPU_VIRTUAL_ADDRESS MaterialsAddress(UINT view) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    unsigned revision=0;
    bool screenFailed=false;
    std::string status="Waiting for DXR scene";
};
}