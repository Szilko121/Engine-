#pragma once
#include <d3d12.h>
#include <wrl.h>
#include <array>
#include <stdexcept>

namespace MyEngine {
// PSOs are immutable; create each supported MSAA variant while shader blobs
// and input-layout storage are alive. Switching never releases in-flight PSOs.
class SampledGraphicsPipeline {
public:
    HRESULT Create(ID3D12Device* device, D3D12_GRAPHICS_PIPELINE_STATE_DESC desc,
                   bool alphaToCoverage=false) {
        Reset();
        m_active=desc.SampleDesc.Count;
        for (UINT count : {1u,2u,4u,8u}) {
            bool supported=true;
            if(count>1) {
                for(UINT i=0;i<desc.NumRenderTargets;++i)
                    supported &= Supports(device,desc.RTVFormats[i],count);
                if(desc.DSVFormat!=DXGI_FORMAT_UNKNOWN)
                    supported &= Supports(device,desc.DSVFormat,count);
                // Match the native scene's normal/depth attachment even for
                // renderers that write only scene color.
                supported &= Supports(device,DXGI_FORMAT_R32G32B32A32_FLOAT,count);
            }
            if(!supported) continue;
            desc.SampleDesc={count,0};
            desc.RasterizerState.MultisampleEnable=count>1;
            desc.BlendState.AlphaToCoverageEnable=alphaToCoverage && count>1;
            HRESULT hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(m_variants[count].ReleaseAndGetAddressOf()));
            if(FAILED(hr)){Reset();return hr;}
        }
        return Get()?S_OK:E_FAIL;
    }
    void Select(UINT count) {
        if(count>=m_variants.size() || (Get() && !m_variants[count]))
            throw std::runtime_error("Missing auxiliary graphics PSO for requested MSAA count");
        m_active=count;
    }
    ID3D12PipelineState* Get() const { return m_active<m_variants.size()?m_variants[m_active].Get():nullptr; }
    explicit operator bool() const { return Get()!=nullptr; }
    void Reset(){for(auto& p:m_variants)p.Reset();}
private:
    static bool Supports(ID3D12Device* device,DXGI_FORMAT format,UINT count){
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels{format,count,D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE,0};
        return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS,&levels,sizeof(levels))) && levels.NumQualityLevels>0;
    }
    std::array<Microsoft::WRL::ComPtr<ID3D12PipelineState>,9> m_variants{};
    UINT m_active=1;
};
}
