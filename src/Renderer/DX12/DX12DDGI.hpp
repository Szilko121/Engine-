#pragma once
#include "Renderer/DX12/DX12TraceScene.hpp"
#include <memory>
#include <string>

namespace MyEngine {
// Each view owns its temporal probe textures; uploads and mesh descriptors are frame-buffered.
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
        ID3D12Resource* shadow);
    void Bind(ID3D12GraphicsCommandList*,UINT view) const;
    void End(ID3D12GraphicsCommandList*,UINT view) const;
    void Reset() { ++revision; }
    const std::string& Status() const { return status; }
    float HistoryConfidence(UINT view) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    unsigned revision=0;
    std::string status="Waiting for DXR scene";
};
}
