#pragma once
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <filesystem>
#include <d3d12.h>
namespace MyEngine {
inline auto CompileShaderFile(const std::filesystem::path& path,const wchar_t* entry,const wchar_t* profile) {
    auto source=ReadShaderSource(path.filename().string().c_str());
    return CompileShader(source.c_str(),entry,profile);
}
inline D3D12_RASTERIZER_DESC DefaultRasterizer() {
    D3D12_RASTERIZER_DESC d{}; d.FillMode=D3D12_FILL_MODE_SOLID; d.CullMode=D3D12_CULL_MODE_BACK; d.DepthClipEnable=TRUE; return d;
}
inline D3D12_BLEND_DESC DefaultBlend() {
    D3D12_BLEND_DESC d{};
    for(auto& rt:d.RenderTarget) rt={FALSE,FALSE,D3D12_BLEND_ONE,D3D12_BLEND_ZERO,D3D12_BLEND_OP_ADD,D3D12_BLEND_ONE,D3D12_BLEND_ZERO,D3D12_BLEND_OP_ADD,D3D12_LOGIC_OP_NOOP,D3D12_COLOR_WRITE_ENABLE_ALL};
    return d;
}
inline D3D12_DEPTH_STENCIL_DESC DefaultDepthStencil() {
    D3D12_DEPTH_STENCIL_DESC d{}; d.DepthEnable=TRUE; d.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL; d.DepthFunc=D3D12_COMPARISON_FUNC_LESS;
    d.StencilReadMask=d.StencilWriteMask=0xff;
    d.FrontFace=d.BackFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
    return d;
}
inline D3D12_RESOURCE_BARRIER TransitionResource(ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b{}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; return b;
}
}
