#include "Renderer/DX12/Denoising/NRD/NRDAdapter.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/gtc/type_ptr.hpp>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{
namespace
{

constexpr nrd::Identifier kDenoiserIdentifier = 1;
constexpr uint32_t kMinQueuedFrameCount = 2;
constexpr uint32_t kMaxQueuedFrameCount = 8;

uint64_t Align(uint64_t value, uint64_t alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

DXGI_FORMAT ToDXGIFormat(nrd::Format format)
{
    switch (format)
    {
    case nrd::Format::R8_UNORM: return DXGI_FORMAT_R8_UNORM;
    case nrd::Format::R8_SNORM: return DXGI_FORMAT_R8_SNORM;
    case nrd::Format::R8_UINT: return DXGI_FORMAT_R8_UINT;
    case nrd::Format::R8_SINT: return DXGI_FORMAT_R8_SINT;
    case nrd::Format::RG8_UNORM: return DXGI_FORMAT_R8G8_UNORM;
    case nrd::Format::RG8_SNORM: return DXGI_FORMAT_R8G8_SNORM;
    case nrd::Format::RG8_UINT: return DXGI_FORMAT_R8G8_UINT;
    case nrd::Format::RG8_SINT: return DXGI_FORMAT_R8G8_SINT;
    case nrd::Format::RGBA8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case nrd::Format::RGBA8_SNORM: return DXGI_FORMAT_R8G8B8A8_SNORM;
    case nrd::Format::RGBA8_UINT: return DXGI_FORMAT_R8G8B8A8_UINT;
    case nrd::Format::RGBA8_SINT: return DXGI_FORMAT_R8G8B8A8_SINT;
    case nrd::Format::RGBA8_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case nrd::Format::R16_UNORM: return DXGI_FORMAT_R16_UNORM;
    case nrd::Format::R16_SNORM: return DXGI_FORMAT_R16_SNORM;
    case nrd::Format::R16_UINT: return DXGI_FORMAT_R16_UINT;
    case nrd::Format::R16_SINT: return DXGI_FORMAT_R16_SINT;
    case nrd::Format::R16_SFLOAT: return DXGI_FORMAT_R16_FLOAT;
    case nrd::Format::RG16_UNORM: return DXGI_FORMAT_R16G16_UNORM;
    case nrd::Format::RG16_SNORM: return DXGI_FORMAT_R16G16_SNORM;
    case nrd::Format::RG16_UINT: return DXGI_FORMAT_R16G16_UINT;
    case nrd::Format::RG16_SINT: return DXGI_FORMAT_R16G16_SINT;
    case nrd::Format::RG16_SFLOAT: return DXGI_FORMAT_R16G16_FLOAT;
    case nrd::Format::RGBA16_UNORM: return DXGI_FORMAT_R16G16B16A16_UNORM;
    case nrd::Format::RGBA16_SNORM: return DXGI_FORMAT_R16G16B16A16_SNORM;
    case nrd::Format::RGBA16_UINT: return DXGI_FORMAT_R16G16B16A16_UINT;
    case nrd::Format::RGBA16_SINT: return DXGI_FORMAT_R16G16B16A16_SINT;
    case nrd::Format::RGBA16_SFLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case nrd::Format::R32_UINT: return DXGI_FORMAT_R32_UINT;
    case nrd::Format::R32_SINT: return DXGI_FORMAT_R32_SINT;
    case nrd::Format::R32_SFLOAT: return DXGI_FORMAT_R32_FLOAT;
    case nrd::Format::RG32_UINT: return DXGI_FORMAT_R32G32_UINT;
    case nrd::Format::RG32_SINT: return DXGI_FORMAT_R32G32_SINT;
    case nrd::Format::RG32_SFLOAT: return DXGI_FORMAT_R32G32_FLOAT;
    case nrd::Format::RGB32_UINT: return DXGI_FORMAT_R32G32B32_UINT;
    case nrd::Format::RGB32_SINT: return DXGI_FORMAT_R32G32B32_SINT;
    case nrd::Format::RGB32_SFLOAT: return DXGI_FORMAT_R32G32B32_FLOAT;
    case nrd::Format::RGBA32_UINT: return DXGI_FORMAT_R32G32B32A32_UINT;
    case nrd::Format::RGBA32_SINT: return DXGI_FORMAT_R32G32B32A32_SINT;
    case nrd::Format::RGBA32_SFLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case nrd::Format::R10_G10_B10_A2_UNORM: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case nrd::Format::R10_G10_B10_A2_UINT: return DXGI_FORMAT_R10G10B10A2_UINT;
    case nrd::Format::R11_G11_B10_UFLOAT: return DXGI_FORMAT_R11G11B10_FLOAT;
    case nrd::Format::R9_G9_B9_E5_UFLOAT: return DXGI_FORMAT_R9G9B9E5_SHAREDEXP;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

uint64_t BytesPerPixel(nrd::Format format)
{
    switch (format)
    {
    case nrd::Format::R8_UNORM:
    case nrd::Format::R8_SNORM:
    case nrd::Format::R8_UINT:
    case nrd::Format::R8_SINT: return 1;
    case nrd::Format::RG8_UNORM:
    case nrd::Format::RG8_SNORM:
    case nrd::Format::RG8_UINT:
    case nrd::Format::RG8_SINT:
    case nrd::Format::R16_UNORM:
    case nrd::Format::R16_SNORM:
    case nrd::Format::R16_UINT:
    case nrd::Format::R16_SINT:
    case nrd::Format::R16_SFLOAT: return 2;
    case nrd::Format::RG16_UNORM:
    case nrd::Format::RG16_SNORM:
    case nrd::Format::RG16_UINT:
    case nrd::Format::RG16_SINT:
    case nrd::Format::RG16_SFLOAT:
    case nrd::Format::R32_UINT:
    case nrd::Format::R32_SINT:
    case nrd::Format::R32_SFLOAT:
    case nrd::Format::R10_G10_B10_A2_UNORM:
    case nrd::Format::R10_G10_B10_A2_UINT:
    case nrd::Format::R11_G11_B10_UFLOAT:
    case nrd::Format::R9_G9_B9_E5_UFLOAT: return 4;
    case nrd::Format::RGBA8_UNORM:
    case nrd::Format::RGBA8_SNORM:
    case nrd::Format::RGBA8_UINT:
    case nrd::Format::RGBA8_SINT:
    case nrd::Format::RGBA8_SRGB: return 4;
    case nrd::Format::RGBA16_UNORM:
    case nrd::Format::RGBA16_SNORM:
    case nrd::Format::RGBA16_UINT:
    case nrd::Format::RGBA16_SINT:
    case nrd::Format::RGBA16_SFLOAT:
    case nrd::Format::RG32_UINT:
    case nrd::Format::RG32_SINT:
    case nrd::Format::RG32_SFLOAT:
    case nrd::Format::RGBA32_UINT:
    case nrd::Format::RGBA32_SINT:
    case nrd::Format::RGBA32_SFLOAT: return 8;
    case nrd::Format::RGB32_UINT:
    case nrd::Format::RGB32_SINT:
    case nrd::Format::RGB32_SFLOAT: return 12;
    default: return 4;
    }
}

bool IsTexture2D(ID3D12Resource* resource)
{
    if (!resource)
        return false;

    const D3D12_RESOURCE_DESC desc = resource->GetDesc();
    return desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
           desc.DepthOrArraySize == 1 && desc.MipLevels == 1;
}

bool IsFinite(const glm::mat4& matrix)
{
    for (int column = 0; column < 4; ++column)
    {
        for (int row = 0; row < 4; ++row)
        {
            if (!std::isfinite(matrix[column][row]))
                return false;
        }
    }
    return true;
}

bool IsCameraTeleport(const glm::mat4& currentWorldToView,
                       const glm::mat4& previousWorldToView,
                       float positionThreshold,
                       float rotationThresholdDegrees)
{
    const glm::mat4 currentInverse = glm::inverse(currentWorldToView);
    const glm::mat4 previousInverse = glm::inverse(previousWorldToView);
    const glm::vec3 currentPosition(currentInverse[3]);
    const glm::vec3 previousPosition(previousInverse[3]);

    if (glm::length(currentPosition - previousPosition) > positionThreshold)
        return true;

    const glm::mat3 currentRotation(currentWorldToView);
    const glm::mat3 previousRotation(previousWorldToView);
    const glm::vec3 currentForward = glm::normalize(-glm::vec3(currentRotation[2]));
    const glm::vec3 previousForward = glm::normalize(-glm::vec3(previousRotation[2]));
    const float rotationThresholdRadians = glm::radians(rotationThresholdDegrees);
    const float minimumDot = std::cos(rotationThresholdRadians);
    return glm::dot(currentForward, previousForward) < minimumDot;
}

const char* ResultString(nrd::Result result)
{
    switch (result)
    {
    case nrd::Result::SUCCESS: return "SUCCESS";
    case nrd::Result::FAILURE: return "FAILURE";
    case nrd::Result::INVALID_ARGUMENT: return "INVALID_ARGUMENT";
    case nrd::Result::UNSUPPORTED: return "UNSUPPORTED";
    case nrd::Result::NON_UNIQUE_IDENTIFIER: return "NON_UNIQUE_IDENTIFIER";
    default: return "UNKNOWN";
    }
}

} // namespace

struct NRDAdapter::Impl
{
    struct PipelineObjects
    {
        ComPtr<ID3D12RootSignature> rootSignature;
        ComPtr<ID3D12PipelineState> pipelineState;
        uint32_t textureTableParameter = UINT32_MAX;
        uint32_t storageTableParameter = UINT32_MAX;
    };

    struct UserBinding
    {
        ID3D12Resource* resource = nullptr;
        D3D12_RESOURCE_STATES restoreState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    };

    struct TimingRequest
    {
        uint32_t slot = 0;
        uint64_t fenceValue = 0;
    };

    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    NRDAdapterSettings settings;

    nrd::Instance* instance = nullptr;
    const nrd::InstanceDesc* instanceDesc = nullptr;
    nrd::Denoiser denoiser = nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR;

    UINT width = 0;
    UINT height = 0;
    uint32_t frameCounter = 0;
    uint32_t frameSlot = 0;
    uint32_t lastTimingSlot = 0;
    bool hasPreviousFrame = false;

    glm::mat4 previousViewToClip = glm::mat4(1.0f);
    glm::mat4 previousWorldToView = glm::mat4(1.0f);
    glm::vec2 previousJitter = glm::vec2(0.0f);
    uint16_t previousRectWidth = 0;
    uint16_t previousRectHeight = 0;
    uint64_t previousLightingEpoch = 0;
    uint64_t previousSceneEpoch = 0;
    bool previousHistoryConfidence = false;
    bool previousDisocclusionMix = false;
    NRDMotionVectorKind previousMotionVectorKind = NRDMotionVectorKind::ScreenSpacePixels;

    NRDHistoryResetReason pendingResetReason = NRDHistoryResetReason::None;
    float smoothedFps = 60.0f;

    std::vector<ComPtr<ID3D12Resource>> poolResources;
    std::vector<PipelineObjects> pipelines;

    ComPtr<ID3D12DescriptorHeap> descriptorHeap;
    UINT descriptorIncrement = 0;
    uint32_t maxTextureDescriptors = 0;
    uint32_t maxStorageDescriptors = 0;
    uint32_t descriptorsPerDispatch = 0;
    uint32_t dispatchSlots = 0;

    ComPtr<ID3D12Resource> constantBuffer;
    void* mappedConstantBuffer = nullptr;
    uint64_t constantBlockSize = 0;

    std::unordered_map<ID3D12Resource*, D3D12_RESOURCE_STATES> resourceStates;

    ComPtr<ID3D12QueryHeap> timestampHeap;
    std::array<ComPtr<ID3D12Resource>, kMaxQueuedFrameCount> timestampReadbacks;
    ComPtr<ID3D12Fence> timingFence;
    uint64_t timingFenceValue = 0;
    uint64_t timestampFrequency = 0;
    std::deque<TimingRequest> timingRequests;

    NRDDiagnostics diagnostics;

    bool initialized = false;

    bool Fail(std::string message)
    {
        diagnostics.lastError = std::move(message);
        return false;
    }

    void SetError(std::string message)
    {
        diagnostics.lastError = std::move(message);
    }

    bool IsExpectedFormat(ID3D12Resource* resource, DXGI_FORMAT format) const
    {
        return resource && resource->GetDesc().Format == format;
    }

    bool ValidateResourceFormat(ID3D12Resource* resource,
                                DXGI_FORMAT format,
                                const char* name,
                                bool requireUav)
    {
        if (!IsTexture2D(resource))
        {
            SetError(std::string(name) + " must be a 2D, single-mip, single-layer texture");
            return false;
        }
        if (resource->GetDesc().Format != format)
        {
            SetError(std::string(name) + " has an unexpected DXGI format");
            return false;
        }
        if (requireUav && !(resource->GetDesc().Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))
        {
            SetError(std::string(name) + " must allow unordered access");
            return false;
        }
        return true;
    }

    bool ValidateResources(const NRDFrameResources& resources)
    {
        const nrd::LibraryDesc* library = nrd::GetLibraryDesc();
        DXGI_FORMAT normalFormat = DXGI_FORMAT_UNKNOWN;
        switch (library->normalEncoding)
        {
        case nrd::NormalEncoding::RGBA8_UNORM: normalFormat = DXGI_FORMAT_R8G8B8A8_UNORM; break;
        case nrd::NormalEncoding::RGBA8_SNORM: normalFormat = DXGI_FORMAT_R8G8B8A8_SNORM; break;
        case nrd::NormalEncoding::R10_G10_B10_A2_UNORM: normalFormat = DXGI_FORMAT_R10G10B10A2_UNORM; break;
        case nrd::NormalEncoding::RGBA16_UNORM: normalFormat = DXGI_FORMAT_R16G16B16A16_UNORM; break;
        case nrd::NormalEncoding::RGBA16_SNORM: normalFormat = DXGI_FORMAT_R16G16B16A16_SNORM; break;
        default: break;
        }
        if (normalFormat == DXGI_FORMAT_UNKNOWN)
        {
            SetError("Unsupported NRD normal encoding");
            return false;
        }

        if (!ValidateResourceFormat(resources.motionVectors, DXGI_FORMAT_R16G16B16A16_FLOAT, "motionVectors", true))
            return false;
        if (!ValidateResourceFormat(resources.normalRoughness, normalFormat, "normalRoughness", false))
            return false;
        if (resources.viewZ)
        {
            const DXGI_FORMAT viewZFormat = resources.viewZ->GetDesc().Format;
            if (viewZFormat != DXGI_FORMAT_R16_FLOAT && viewZFormat != DXGI_FORMAT_R32_FLOAT)
            {
                SetError("viewZ must use R16_FLOAT or R32_FLOAT");
                return false;
            }
            if (!IsTexture2D(resources.viewZ))
            {
                SetError("viewZ must be a 2D, single-mip, single-layer texture");
                return false;
            }
        }
        else
        {
            SetError("viewZ is required");
            return false;
        }
        if (!ValidateResourceFormat(resources.diffuseRadianceHitDistance, DXGI_FORMAT_R16G16B16A16_FLOAT, "diffuseRadianceHitDistance", false))
            return false;
        if (!ValidateResourceFormat(resources.specularRadianceHitDistance, DXGI_FORMAT_R16G16B16A16_FLOAT, "specularRadianceHitDistance", false))
            return false;
        if (!ValidateResourceFormat(resources.diffuseOutput, DXGI_FORMAT_R16G16B16A16_FLOAT, "diffuseOutput", true))
            return false;
        if (!ValidateResourceFormat(resources.specularOutput, DXGI_FORMAT_R16G16B16A16_FLOAT, "specularOutput", true))
            return false;

        if (resources.diffuseConfidence || resources.specularConfidence)
        {
            if (!resources.diffuseConfidence || !resources.specularConfidence)
            {
                SetError("diffuseConfidence and specularConfidence must be supplied together");
                return false;
            }
            if (!ValidateResourceFormat(resources.diffuseConfidence, DXGI_FORMAT_R8_UNORM, "diffuseConfidence", false) ||
                !ValidateResourceFormat(resources.specularConfidence, DXGI_FORMAT_R8_UNORM, "specularConfidence", false))
                return false;
        }

        if (resources.disocclusionThresholdMix &&
            !ValidateResourceFormat(resources.disocclusionThresholdMix, DXGI_FORMAT_R8_UNORM, "disocclusionThresholdMix", false))
            return false;

        if (settings.enableValidation)
        {
            if (!ValidateResourceFormat(resources.validationOutput, DXGI_FORMAT_R8G8B8A8_UNORM, "validationOutput", false))
                return false;
        }
        else if (resources.validationOutput &&
                 !ValidateResourceFormat(resources.validationOutput, DXGI_FORMAT_R8G8B8A8_UNORM, "validationOutput", false))
        {
            return false;
        }

        const auto validateSize = [&](ID3D12Resource* resource, const char* name) -> bool
        {
            if (!resource)
                return true;
            const D3D12_RESOURCE_DESC desc = resource->GetDesc();
            if (desc.Width != width || desc.Height != height)
            {
                SetError(std::string(name) + " size does not match the NRD resource size");
                return false;
            }
            return true;
        };

        if (!validateSize(resources.motionVectors, "motionVectors") ||
            !validateSize(resources.normalRoughness, "normalRoughness") ||
            !validateSize(resources.viewZ, "viewZ") ||
            !validateSize(resources.diffuseRadianceHitDistance, "diffuseRadianceHitDistance") ||
            !validateSize(resources.specularRadianceHitDistance, "specularRadianceHitDistance") ||
            !validateSize(resources.diffuseOutput, "diffuseOutput") ||
            !validateSize(resources.specularOutput, "specularOutput") ||
            !validateSize(resources.validationOutput, "validationOutput"))
            return false;

        if (resources.diffuseRadianceHitDistance == resources.diffuseOutput ||
            resources.specularRadianceHitDistance == resources.specularOutput)
        {
            SetError("NRD input and output radiance textures must not alias");
            return false;
        }

        return true;
    }

    bool ValidateFrameSettings(const NRDFrameSettings& frame,
                               uint16_t& rectWidth,
                               uint16_t& rectHeight)
    {
        if (!IsFinite(frame.viewToClip) || !IsFinite(frame.worldToView))
        {
            SetError("Camera matrices contain NaN or Inf");
            return false;
        }
        if (frame.cameraJitter.x < -0.5f || frame.cameraJitter.x > 0.5f ||
            frame.cameraJitter.y < -0.5f || frame.cameraJitter.y > 0.5f)
        {
            SetError("cameraJitter must be in [-0.5;0.5]");
            return false;
        }
        if (frame.frameTimeMs < 0.0f || !std::isfinite(frame.frameTimeMs))
        {
            SetError("frameTimeMs must be finite and non-negative");
            return false;
        }
        if (frame.viewZScale <= 0.0f || !std::isfinite(frame.viewZScale))
        {
            SetError("viewZScale must be greater than zero");
            return false;
        }
        if (frame.denoisingRange <= 0.0f || !std::isfinite(frame.denoisingRange))
        {
            SetError("denoisingRange must be greater than zero");
            return false;
        }

        rectWidth = frame.rectWidth ? frame.rectWidth : static_cast<uint16_t>(width);
        rectHeight = frame.rectHeight ? frame.rectHeight : static_cast<uint16_t>(height);
        if (rectWidth == 0 || rectHeight == 0 ||
            rectWidth > width || rectHeight > height)
        {
            SetError("The denoising rectangle is outside the NRD resource");
            return false;
        }
        if (uint64_t(frame.inputRectOrigin[0]) + rectWidth > width ||
            uint64_t(frame.inputRectOrigin[1]) + rectHeight > height ||
            uint64_t(frame.outputRectOrigin[0]) + rectWidth > width ||
            uint64_t(frame.outputRectOrigin[1]) + rectHeight > height)
        {
            SetError("The NRD viewport origin plus rectangle exceeds the resource size");
            return false;
        }
        return true;
    }

    bool CreatePoolResources()
    {
        poolResources.clear();
        poolResources.reserve(instanceDesc->permanentPoolSize + instanceDesc->transientPoolSize);
        diagnostics.allocatedResourceBytes = 0;

        const auto createPool = [&](const nrd::TextureDesc* textures,
                                    uint32_t count,
                                    const char* poolName) -> bool
        {
            for (uint32_t i = 0; i < count; ++i)
            {
                const DXGI_FORMAT format = ToDXGIFormat(textures[i].format);
                if (format == DXGI_FORMAT_UNKNOWN)
                {
                    SetError(std::string("Unsupported NRD texture format in ") + poolName);
                    return false;
                }

                const uint32_t factor = std::max<uint32_t>(1, textures[i].downsampleFactor);
                const UINT resourceWidth = (width + factor - 1) / factor;
                const UINT resourceHeight = (height + factor - 1) / factor;

                D3D12_RESOURCE_DESC desc{};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                desc.Width = resourceWidth;
                desc.Height = resourceHeight;
                desc.DepthOrArraySize = 1;
                desc.MipLevels = 1;
                desc.Format = format;
                desc.SampleDesc.Count = 1;
                desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
                desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_DEFAULT;

                ComPtr<ID3D12Resource> resource;
                if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&resource))))
                {
                    SetError(std::string("Failed to create an NRD ") + poolName + " texture");
                    return false;
                }

                resourceStates.emplace(resource.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                diagnostics.allocatedResourceBytes += uint64_t(resourceWidth) * resourceHeight * BytesPerPixel(textures[i].format);
                poolResources.push_back(std::move(resource));
            }
            return true;
        };

        if (!createPool(instanceDesc->permanentPool, instanceDesc->permanentPoolSize, "permanent pool"))
            return false;
        if (!createPool(instanceDesc->transientPool, instanceDesc->transientPoolSize, "transient pool"))
            return false;
        return true;
    }

    bool CreateRootSignatureAndPipeline(const nrd::PipelineDesc& pipelineDesc,
                                        PipelineObjects& objects)
    {
        std::array<D3D12_DESCRIPTOR_RANGE, 2> ranges{};
        std::array<D3D12_ROOT_PARAMETER, 3> parameters{};
        uint32_t parameterCount = 1;

        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[0].Descriptor.ShaderRegister = instanceDesc->constantBufferRegisterIndex;
        parameters[0].Descriptor.RegisterSpace = instanceDesc->constantBufferAndSamplersSpaceIndex;
        parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        for (uint32_t i = 0; i < pipelineDesc.resourceRangesNum; ++i)
        {
            const nrd::ResourceRangeDesc& sourceRange = pipelineDesc.resourceRanges[i];
            D3D12_DESCRIPTOR_RANGE& range = ranges[i];
            range.RangeType = sourceRange.descriptorType == nrd::DescriptorType::TEXTURE
                ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV
                : D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            range.NumDescriptors = sourceRange.descriptorsNum;
            range.BaseShaderRegister = instanceDesc->resourcesBaseRegisterIndex;
            range.RegisterSpace = instanceDesc->resourcesSpaceIndex;
            range.OffsetInDescriptorsFromTableStart = sourceRange.descriptorType == nrd::DescriptorType::TEXTURE
                ? 0u
                : maxTextureDescriptors;

            D3D12_ROOT_PARAMETER& parameter = parameters[parameterCount++];
            parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameter.DescriptorTable.NumDescriptorRanges = 1;
            parameter.DescriptorTable.pDescriptorRanges = &range;
            parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            if (sourceRange.descriptorType == nrd::DescriptorType::TEXTURE)
                objects.textureTableParameter = parameterCount - 1;
            else
                objects.storageTableParameter = parameterCount - 1;
        }

        std::array<D3D12_STATIC_SAMPLER_DESC, 2> samplers{};
        for (uint32_t i = 0; i < instanceDesc->samplersNum && i < samplers.size(); ++i)
        {
            D3D12_STATIC_SAMPLER_DESC& sampler = samplers[i];
            sampler.Filter = instanceDesc->samplers[i] == nrd::Sampler::NEAREST_CLAMP
                ? D3D12_FILTER_MIN_MAG_MIP_POINT
                : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            sampler.MinLOD = 0.0f;
            sampler.MaxLOD = D3D12_FLOAT32_MAX;
            sampler.MipLODBias = 0.0f;
            sampler.ShaderRegister = instanceDesc->samplersBaseRegisterIndex + i;
            sampler.RegisterSpace = instanceDesc->constantBufferAndSamplersSpaceIndex;
            sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        }

        D3D12_ROOT_SIGNATURE_DESC rootDesc{};
        rootDesc.NumParameters = parameterCount;
        rootDesc.pParameters = parameters.data();
        rootDesc.NumStaticSamplers = instanceDesc->samplersNum;
        rootDesc.pStaticSamplers = samplers.data();
        rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
                        D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                        D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                        D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS |
                        D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS;

        ComPtr<ID3DBlob> serialized;
        ComPtr<ID3DBlob> errors;
        if (FAILED(D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &errors)))
        {
            if (errors && errors->GetBufferSize())
                SetError(std::string("Failed to serialize an NRD root signature: ") +
                    static_cast<const char*>(errors->GetBufferPointer()));
            else
                SetError("Failed to serialize an NRD root signature");
            return false;
        }

        if (FAILED(device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(),
            IID_PPV_ARGS(&objects.rootSignature))))
        {
            SetError("Failed to create an NRD root signature");
            return false;
        }

        if (!pipelineDesc.computeShaderDXIL.bytecode || pipelineDesc.computeShaderDXIL.size == 0)
        {
            SetError("The NRD library was built without DXIL shaders");
            return false;
        }

        D3D12_COMPUTE_PIPELINE_STATE_DESC pipelineStateDesc{};
        pipelineStateDesc.pRootSignature = objects.rootSignature.Get();
        pipelineStateDesc.CS.pShaderBytecode = pipelineDesc.computeShaderDXIL.bytecode;
        pipelineStateDesc.CS.BytecodeLength = pipelineDesc.computeShaderDXIL.size;

        if (FAILED(device->CreateComputePipelineState(&pipelineStateDesc, IID_PPV_ARGS(&objects.pipelineState))))
        {
            SetError("Failed to create an NRD compute pipeline");
            return false;
        }
        return true;
    }

    bool CreatePipelines()
    {
        pipelines.clear();
        pipelines.resize(instanceDesc->pipelinesNum);
        for (uint32_t i = 0; i < instanceDesc->pipelinesNum; ++i)
        {
            if (!CreateRootSignatureAndPipeline(instanceDesc->pipelines[i], pipelines[i]))
                return false;
        }
        return true;
    }

    bool CreateDescriptorAndConstantStorage()
    {
        maxTextureDescriptors = std::max<uint32_t>(1, instanceDesc->descriptorPoolDesc.perSetTexturesMaxNum);
        maxStorageDescriptors = std::max<uint32_t>(1, instanceDesc->descriptorPoolDesc.perSetStorageTexturesMaxNum);
        descriptorsPerDispatch = maxTextureDescriptors + maxStorageDescriptors;

        // setsMaxNum includes all normal dispatches and potential clear
        // dispatches.  Keep extra headroom for future upstream permutations.
        dispatchSlots = std::max<uint32_t>(64, instanceDesc->descriptorPoolDesc.setsMaxNum * 2);

        const uint64_t descriptorCount64 = uint64_t(settings.queuedFrameCount) * dispatchSlots * descriptorsPerDispatch;
        if (descriptorCount64 > std::numeric_limits<UINT>::max())
        {
            SetError("The NRD descriptor heap is too large");
            return false;
        }

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.NumDescriptors = static_cast<UINT>(descriptorCount64);
        heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&descriptorHeap))))
        {
            SetError("Failed to create the NRD descriptor heap");
            return false;
        }
        descriptorIncrement = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        // D3D12 requires a constant-buffer view to begin on a 256-byte boundary.
        constexpr uint64_t kConstantBufferAlignment = 256;
        constantBlockSize = Align(instanceDesc->constantBufferMaxDataSize, kConstantBufferAlignment);
        if (constantBlockSize == 0)
        {
            SetError("The NRD instance reported a zero constant buffer size");
            return false;
        }

        const uint64_t constantBufferSize = uint64_t(settings.queuedFrameCount) * dispatchSlots * constantBlockSize;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = constantBufferSize;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&constantBuffer))))
        {
            SetError("Failed to create the NRD constant buffer");
            return false;
        }
        if (FAILED(constantBuffer->Map(0, nullptr, &mappedConstantBuffer)))
        {
            SetError("Failed to map the NRD constant buffer");
            return false;
        }
        std::memset(mappedConstantBuffer, 0, static_cast<size_t>(constantBufferSize));
        return true;
    }

    bool CreateTimingResources()
    {
        if (!settings.enableGpuTiming)
            return true;

        D3D12_QUERY_HEAP_DESC queryDesc{};
        queryDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        queryDesc.Count = settings.queuedFrameCount * 2;
        if (FAILED(device->CreateQueryHeap(&queryDesc, IID_PPV_ARGS(&timestampHeap))))
        {
            SetError("Failed to create the NRD timestamp query heap");
            return false;
        }

        for (uint32_t i = 0; i < settings.queuedFrameCount; ++i)
        {
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = sizeof(uint64_t) * 2;
            desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&timestampReadbacks[i]))))
            {
                SetError("Failed to create an NRD timestamp readback buffer");
                return false;
            }
        }

        if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&timingFence))))
        {
            SetError("Failed to create the NRD timing fence");
            return false;
        }
        if (queue)
        {
            UINT64 frequency = 0;
            if (FAILED(queue->GetTimestampFrequency(&frequency)) || frequency == 0)
            {
                SetError("The graphics queue does not expose a valid timestamp frequency");
                return false;
            }
            timestampFrequency = frequency;
        }
        return true;
    }

    bool Create(UINT newWidth, UINT newHeight)
    {
        width = newWidth;
        height = newHeight;
        frameCounter = 0;
        frameSlot = 0;
        hasPreviousFrame = false;
        pendingResetReason = NRDHistoryResetReason::None;

        const nrd::LibraryDesc* library = nrd::GetLibraryDesc();
        if (!library || library->versionMajor != NRD_VERSION_MAJOR || library->versionMinor != NRD_VERSION_MINOR)
        {
            SetError("The NRD library and headers have different versions");
            return false;
        }
        if (library->normalEncoding != nrd::NormalEncoding::R10_G10_B10_A2_UNORM)
        {
            SetError("This adapter requires an NRD build with R10G10B10A2 normal encoding");
            return false;
        }
        if (library->roughnessEncoding != nrd::RoughnessEncoding::LINEAR)
        {
            SetError("This adapter requires an NRD build with linear roughness encoding");
            return false;
        }

        nrd::DenoiserDesc denoiserDesc{};
        denoiserDesc.identifier = kDenoiserIdentifier;
        denoiserDesc.denoiser = settings.denoiserKind == NRDDenoiserKind::Reblur
            ? nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR
            : nrd::Denoiser::RELAX_DIFFUSE_SPECULAR;

        nrd::InstanceCreationDesc creationDesc{};
        creationDesc.denoisers = &denoiserDesc;
        creationDesc.denoisersNum = 1;

        const nrd::Result result = nrd::CreateInstance(creationDesc, instance);
        if (result != nrd::Result::SUCCESS)
        {
            SetError(std::string("nrd::CreateInstance failed: ") + ResultString(result));
            instance = nullptr;
            return false;
        }
        denoiser = denoiserDesc.denoiser;
        instanceDesc = nrd::GetInstanceDesc(*instance);

        if (!CreatePoolResources() || !CreatePipelines() ||
            !CreateDescriptorAndConstantStorage() || !CreateTimingResources())
            return false;

        initialized = true;
        return true;
    }

    void Destroy()
    {
        initialized = false;

        if (instance)
        {
            nrd::DestroyInstance(*instance);
            instance = nullptr;
        }
        instanceDesc = nullptr;

        pipelines.clear();
        poolResources.clear();
        resourceStates.clear();

        if (constantBuffer && mappedConstantBuffer)
        {
            constantBuffer->Unmap(0, nullptr);
            mappedConstantBuffer = nullptr;
        }
        constantBuffer.Reset();
        constantBlockSize = 0;

        descriptorHeap.Reset();
        maxTextureDescriptors = 0;
        maxStorageDescriptors = 0;
        descriptorsPerDispatch = 0;
        dispatchSlots = 0;

        timestampReadbacks = {};
        timestampHeap.Reset();
        timingFence.Reset();
        timingRequests.clear();
        timingFenceValue = 0;
    }

    void RegisterUserResource(ID3D12Resource* resource, D3D12_RESOURCE_STATES state)
    {
        if (!resource)
            return;
        auto found = resourceStates.find(resource);
        if (found == resourceStates.end())
            resourceStates.emplace(resource, state);
    }

    D3D12_RESOURCE_STATES GetResourceState(ID3D12Resource* resource) const
    {
        const auto found = resourceStates.find(resource);
        return found == resourceStates.end() ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : found->second;
    }

    void TransitionResource(ID3D12GraphicsCommandList* commandList,
                            ID3D12Resource* resource,
                            D3D12_RESOURCE_STATES after)
    {
        const D3D12_RESOURCE_STATES before = GetResourceState(resource);
        if (before == after)
        {
            if (after == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
            {
                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                barrier.UAV.pResource = resource;
                commandList->ResourceBarrier(1, &barrier);
            }
            return;
        }

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = resource;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = before;
        barrier.Transition.StateAfter = after;
        commandList->ResourceBarrier(1, &barrier);
        resourceStates[resource] = after;
    }

    ID3D12Resource* ResolveResource(const nrd::ResourceDesc& desc,
                                    const std::array<UserBinding, static_cast<size_t>(nrd::ResourceType::MAX_NUM)>& userBindings) const
    {
        if (desc.type == nrd::ResourceType::PERMANENT_POOL)
            return poolResources[desc.indexInPool].Get();
        if (desc.type == nrd::ResourceType::TRANSIENT_POOL)
            return poolResources[instanceDesc->permanentPoolSize + desc.indexInPool].Get();
        return userBindings[static_cast<size_t>(desc.type)].resource;
    }

    void WriteDescriptor(ID3D12GraphicsCommandList* commandList,
                         D3D12_CPU_DESCRIPTOR_HANDLE destination,
                         ID3D12Resource* resource,
                         nrd::DescriptorType descriptorType)
    {
        const D3D12_RESOURCE_DESC desc = resource->GetDesc();
        if (descriptorType == nrd::DescriptorType::TEXTURE)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = desc.Format;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            device->CreateShaderResourceView(resource, &srv, destination);
        }
        else
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.Format = desc.Format;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            device->CreateUnorderedAccessView(resource, nullptr, &uav, destination);
        }
        (void)commandList;
    }

    void UpdateHistoryLengths()
    {
        if (!settings.adaptHistoryLengthToFrameRate || smoothedFps <= 0.0f)
            return;

        const uint32_t reblurMax = std::clamp(
            nrd::GetMaxAccumulatedFrameNum(settings.reblurAccumulationTime, smoothedFps),
            1u, nrd::REBLUR_MAX_HISTORY_FRAME_NUM);
        settings.reblur.maxAccumulatedFrameNum = reblurMax;
        settings.reblur.maxFastAccumulatedFrameNum = std::min(settings.reblur.maxFastAccumulatedFrameNum, reblurMax);
        settings.reblur.maxStabilizedFrameNum = std::min(settings.reblur.maxStabilizedFrameNum, reblurMax);

        const uint32_t relaxDiffuseMax = std::clamp(
            nrd::GetMaxAccumulatedFrameNum(settings.relaxDiffuseAccumulationTime, smoothedFps),
            1u, nrd::RELAX_MAX_HISTORY_FRAME_NUM);
        const uint32_t relaxSpecularMax = std::clamp(
            nrd::GetMaxAccumulatedFrameNum(settings.relaxSpecularAccumulationTime, smoothedFps),
            1u, nrd::RELAX_MAX_HISTORY_FRAME_NUM);
        settings.relax.diffuseMaxAccumulatedFrameNum = relaxDiffuseMax;
        settings.relax.specularMaxAccumulatedFrameNum = relaxSpecularMax;
        settings.relax.diffuseMaxFastAccumulatedFrameNum = std::min(settings.relax.diffuseMaxFastAccumulatedFrameNum, relaxDiffuseMax);
        settings.relax.specularMaxFastAccumulatedFrameNum = std::min(settings.relax.specularMaxFastAccumulatedFrameNum, relaxSpecularMax);
    }

    nrd::CommonSettings MakeCommonSettings(const NRDFrameSettings& frame,
                                           uint16_t rectWidth,
                                           uint16_t rectHeight,
                                           bool resetHistory,
                                           bool historyConfidence,
                                           bool disocclusionMix) const
    {
        nrd::CommonSettings common{};
        std::memcpy(common.viewToClipMatrix, glm::value_ptr(frame.viewToClip), sizeof(common.viewToClipMatrix));
        std::memcpy(common.viewToClipMatrixPrev, glm::value_ptr(previousViewToClip), sizeof(common.viewToClipMatrixPrev));
        std::memcpy(common.worldToViewMatrix, glm::value_ptr(frame.worldToView), sizeof(common.worldToViewMatrix));
        std::memcpy(common.worldToViewMatrixPrev, glm::value_ptr(previousWorldToView), sizeof(common.worldToViewMatrixPrev));

        common.resourceSize[0] = static_cast<uint16_t>(width);
        common.resourceSize[1] = static_cast<uint16_t>(height);
        common.resourceSizePrev[0] = static_cast<uint16_t>(width);
        common.resourceSizePrev[1] = static_cast<uint16_t>(height);
        common.rectSize[0] = rectWidth;
        common.rectSize[1] = rectHeight;
        common.rectSizePrev[0] = resetHistory ? rectWidth : previousRectWidth;
        common.rectSizePrev[1] = resetHistory ? rectHeight : previousRectHeight;

        common.cameraJitter[0] = frame.cameraJitter.x;
        common.cameraJitter[1] = frame.cameraJitter.y;
        common.cameraJitterPrev[0] = resetHistory ? frame.cameraJitter.x : previousJitter.x;
        common.cameraJitterPrev[1] = resetHistory ? frame.cameraJitter.y : previousJitter.y;

        glm::vec3 scale = frame.motionVectorScale;
        if (scale == glm::vec3(0.0f))
        {
            switch (frame.motionVectorKind)
            {
            case NRDMotionVectorKind::ScreenSpacePixels:
                scale = glm::vec3(1.0f / rectWidth, 1.0f / rectHeight, 0.0f);
                break;
            case NRDMotionVectorKind::ScreenSpaceNormalizedUv:
                scale = glm::vec3(1.0f, 1.0f, 0.0f);
                break;
            case NRDMotionVectorKind::ScreenSpace2_5DPixels:
                scale = glm::vec3(1.0f / rectWidth, 1.0f / rectHeight, 1.0f);
                break;
            case NRDMotionVectorKind::WorldSpace:
                scale = glm::vec3(1.0f, 1.0f, 1.0f);
                break;
            }
        }
        common.motionVectorScale[0] = scale.x;
        common.motionVectorScale[1] = scale.y;
        common.motionVectorScale[2] = scale.z;
        common.motionVectorBias[0] = frame.motionVectorBias.x;
        common.motionVectorBias[1] = frame.motionVectorBias.y;
        common.motionVectorBias[2] = frame.motionVectorBias.z;

        common.viewZScale = frame.viewZScale;
        common.timeDeltaBetweenFrames = frame.frameTimeMs;
        common.denoisingRange = frame.denoisingRange;
        common.disocclusionThreshold = frame.disocclusionThreshold;
        common.disocclusionThresholdAlternate = frame.disocclusionThresholdAlternate;
        common.cameraAttachedReflectionMaterialID = frame.cameraAttachedReflectionMaterialID;
        common.strandMaterialID = frame.strandMaterialID;
        common.historyFixAlternatePixelStrideMaterialID = frame.historyFixAlternatePixelStrideMaterialID;
        common.strandThickness = frame.strandThickness;
        common.inputRectOrigin[0] = frame.inputRectOrigin[0];
        common.inputRectOrigin[1] = frame.inputRectOrigin[1];
        common.outputRectOrigin[0] = frame.outputRectOrigin[0];
        common.outputRectOrigin[1] = frame.outputRectOrigin[1];
        common.frameIndex = frameCounter;
        common.accumulationMode = resetHistory ? nrd::AccumulationMode::CLEAR_AND_RESTART : nrd::AccumulationMode::CONTINUE;
        common.isMotionVectorInWorldSpace = frame.motionVectorKind == NRDMotionVectorKind::WorldSpace;
        common.isHistoryConfidenceAvailable = historyConfidence;
        common.isDisocclusionThresholdMixAvailable = disocclusionMix;
        common.enableValidation = settings.enableValidation;
        common.splitScreen = frame.splitScreen >= 0.0f ? frame.splitScreen : std::max(0.0f, settings.splitScreen);
        common.debug = frame.debug;
        return common;
    }

    NRDHistoryResetReason DetermineResetReason(const NRDFrameSettings& frame,
                                                bool historyConfidence,
                                                bool disocclusionMix) const
    {
        if (pendingResetReason != NRDHistoryResetReason::None)
            return pendingResetReason;
        if (!hasPreviousFrame)
            return NRDHistoryResetReason::FirstFrame;
        if (frame.forceHistoryReset)
            return frame.forceHistoryResetReason == NRDHistoryResetReason::None
                ? NRDHistoryResetReason::Manual
                : frame.forceHistoryResetReason;
        if (previousLightingEpoch != frame.lightingEpoch)
            return NRDHistoryResetReason::DayNight;
        if (previousSceneEpoch != frame.sceneEpoch)
            return NRDHistoryResetReason::SceneChanged;
        if (previousHistoryConfidence != historyConfidence || previousDisocclusionMix != disocclusionMix)
            return NRDHistoryResetReason::InvalidInput;
        if (previousMotionVectorKind != frame.motionVectorKind)
            return NRDHistoryResetReason::InvalidInput;
        if (settings.autoDetectCameraTeleport &&
            IsCameraTeleport(frame.worldToView, previousWorldToView,
                settings.cameraTeleportPositionThreshold,
                settings.cameraTeleportRotationThresholdDegrees))
            return NRDHistoryResetReason::CameraTeleport;
        return NRDHistoryResetReason::None;
    }
};

NRDAdapter::NRDAdapter()
    : m_Impl(std::make_unique<Impl>())
{
}

NRDAdapter::~NRDAdapter()
{
    Shutdown();
}

bool NRDAdapter::Init(ID3D12Device* device,
                      ID3D12CommandQueue* queue,
                      UINT width,
                      UINT height,
                      const NRDAdapterSettings& settings)
{
    if (!m_Impl)
        return false;
    m_Impl->Destroy();
    m_Impl->device = device;
    m_Impl->queue = queue;
    m_Impl->settings = settings;

    if (!device || !queue || width == 0 || height == 0 || width > 65535 || height > 65535)
        return m_Impl->Fail("Invalid NRD initialization arguments");
    if (settings.queuedFrameCount < kMinQueuedFrameCount || settings.queuedFrameCount > kMaxQueuedFrameCount)
        return m_Impl->Fail("queuedFrameCount must be in [2;8]");

    m_Impl->Destroy();
    if (!m_Impl->Create(width, height))
    {
        m_Impl->Destroy();
        return false;
    }
    return true;
}

bool NRDAdapter::Resize(UINT width, UINT height)
{
    if (!m_Impl || !m_Impl->initialized)
        return m_Impl ? m_Impl->Fail("NRD is not initialized") : false;
    if (width == 0 || height == 0 || width > 65535 || height > 65535)
        return m_Impl->Fail("Invalid NRD resize dimensions");

    m_Impl->Destroy();
    if (!m_Impl->Create(width, height))
    {
        m_Impl->Destroy();
        return false;
    }
    m_Impl->pendingResetReason = NRDHistoryResetReason::Resize;
    m_Impl->hasPreviousFrame = false;
    return true;
}

void NRDAdapter::Shutdown()
{
    if (m_Impl)
        m_Impl->Destroy();
}

bool NRDAdapter::Execute(ID3D12GraphicsCommandList* commandList,
                         const NRDFrameResources& resources,
                         const NRDFrameSettings& frame)
{
    if (!m_Impl || !m_Impl->initialized || !commandList)
        return m_Impl ? m_Impl->Fail("NRD is not initialized") : false;

    const auto cpuStart = std::chrono::steady_clock::now();
    m_Impl->diagnostics.lastError.clear();

    uint16_t rectWidth = 0;
    uint16_t rectHeight = 0;
    if (!m_Impl->ValidateFrameSettings(frame, rectWidth, rectHeight) ||
        !m_Impl->ValidateResources(resources))
        return false;

    const bool historyConfidence = resources.diffuseConfidence && resources.specularConfidence;
    const bool disocclusionMix = resources.disocclusionThresholdMix != nullptr;
    const NRDHistoryResetReason resetReason = m_Impl->DetermineResetReason(frame, historyConfidence, disocclusionMix);
    const bool resetHistory = resetReason != NRDHistoryResetReason::None;

    m_Impl->UpdateHistoryLengths();
    const nrd::CommonSettings common = m_Impl->MakeCommonSettings(
        frame, rectWidth, rectHeight, resetHistory, historyConfidence, disocclusionMix);

    nrd::Result result = nrd::SetCommonSettings(*m_Impl->instance, common);
    if (result != nrd::Result::SUCCESS)
        return m_Impl->Fail(std::string("nrd::SetCommonSettings failed: ") + ResultString(result));

    const void* denoiserSettings = m_Impl->settings.denoiserKind == NRDDenoiserKind::Reblur
        ? static_cast<const void*>(&m_Impl->settings.reblur)
        : static_cast<const void*>(&m_Impl->settings.relax);
    result = nrd::SetDenoiserSettings(*m_Impl->instance, kDenoiserIdentifier, denoiserSettings);
    if (result != nrd::Result::SUCCESS)
        return m_Impl->Fail(std::string("nrd::SetDenoiserSettings failed: ") + ResultString(result));

    const nrd::DispatchDesc* dispatches = nullptr;
    uint32_t dispatchCount = 0;
    result = nrd::GetComputeDispatches(*m_Impl->instance, &kDenoiserIdentifier, 1, dispatches, dispatchCount);
    if (result != nrd::Result::SUCCESS || !dispatches || dispatchCount == 0)
        return m_Impl->Fail(std::string("nrd::GetComputeDispatches failed: ") + ResultString(result));
    if (dispatchCount > m_Impl->dispatchSlots)
        return m_Impl->Fail("The NRD dispatch count exceeds the preallocated descriptor slots");

    std::array<Impl::UserBinding, static_cast<size_t>(nrd::ResourceType::MAX_NUM)> userBindings{};
    const auto setUserBinding = [&](nrd::ResourceType type, ID3D12Resource* resource, D3D12_RESOURCE_STATES state)
    {
        userBindings[static_cast<size_t>(type)].resource = resource;
        userBindings[static_cast<size_t>(type)].restoreState = state;
        m_Impl->RegisterUserResource(resource, state);
    };
    setUserBinding(nrd::ResourceType::IN_MV, resources.motionVectors, resources.inputState);
    setUserBinding(nrd::ResourceType::IN_NORMAL_ROUGHNESS, resources.normalRoughness, resources.inputState);
    setUserBinding(nrd::ResourceType::IN_VIEWZ, resources.viewZ, resources.inputState);
    setUserBinding(nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST, resources.diffuseRadianceHitDistance, resources.inputState);
    setUserBinding(nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST, resources.specularRadianceHitDistance, resources.inputState);
    setUserBinding(nrd::ResourceType::IN_DIFF_CONFIDENCE, resources.diffuseConfidence, resources.inputState);
    setUserBinding(nrd::ResourceType::IN_SPEC_CONFIDENCE, resources.specularConfidence, resources.inputState);
    setUserBinding(nrd::ResourceType::IN_DISOCCLUSION_THRESHOLD_MIX, resources.disocclusionThresholdMix, resources.inputState);
    setUserBinding(nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST, resources.diffuseOutput, resources.outputState);
    setUserBinding(nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST, resources.specularOutput, resources.outputState);
    setUserBinding(nrd::ResourceType::OUT_VALIDATION, resources.validationOutput, resources.outputState);

    ID3D12DescriptorHeap* descriptorHeaps[] = {m_Impl->descriptorHeap.Get()};
    commandList->SetDescriptorHeaps(1, descriptorHeaps);

    if (m_Impl->settings.enableGpuTiming && m_Impl->timestampHeap)
    {
        commandList->BeginQuery(m_Impl->timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
            m_Impl->frameSlot * 2);
    }

    const D3D12_CPU_DESCRIPTOR_HANDLE heapStart = m_Impl->descriptorHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_GPU_DESCRIPTOR_HANDLE gpuHeapStart = m_Impl->descriptorHeap->GetGPUDescriptorHandleForHeapStart();
    const uint64_t dispatchBase = uint64_t(m_Impl->frameSlot) * m_Impl->dispatchSlots;

    for (uint32_t dispatchIndex = 0; dispatchIndex < dispatchCount; ++dispatchIndex)
    {
        const nrd::DispatchDesc& dispatch = dispatches[dispatchIndex];
        const nrd::PipelineDesc& pipelineDesc = m_Impl->instanceDesc->pipelines[dispatch.pipelineIndex];
        const Impl::PipelineObjects& pipelineObjects = m_Impl->pipelines[dispatch.pipelineIndex];

        const uint64_t blockIndex = dispatchBase + dispatchIndex;
        const uint64_t blockDescriptorIndex = blockIndex * m_Impl->descriptorsPerDispatch;
        const D3D12_CPU_DESCRIPTOR_HANDLE blockStart{
            heapStart.ptr + blockDescriptorIndex * m_Impl->descriptorIncrement
        };

        // Transition each unique resource once for this dispatch.  If NRD
        // aliases an input as an output (IN_MV is the known case), the UAV
        // state is used and a UAV hazard barrier is emitted when needed.
        std::vector<std::pair<ID3D12Resource*, D3D12_RESOURCE_STATES>> transitions;
        transitions.reserve(dispatch.resourcesNum);
        for (uint32_t resourceIndex = 0; resourceIndex < dispatch.resourcesNum; ++resourceIndex)
        {
            const nrd::ResourceDesc& resourceDesc = dispatch.resources[resourceIndex];
            ID3D12Resource* resource = m_Impl->ResolveResource(resourceDesc, userBindings);
            if (!resource)
            {
                m_Impl->SetError(std::string("Missing NRD resource: ") + nrd::GetResourceTypeString(resourceDesc.type));
                return false;
            }

            const D3D12_RESOURCE_STATES target = resourceDesc.descriptorType == nrd::DescriptorType::TEXTURE
                ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                : D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            auto found = std::find_if(transitions.begin(), transitions.end(),
                [resource](const auto& entry) { return entry.first == resource; });
            if (found == transitions.end())
                transitions.emplace_back(resource, target);
            else if (target == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
                found->second = target;
        }
        for (const auto& transition : transitions)
            m_Impl->TransitionResource(commandList, transition.first, transition.second);

        uint32_t resourceIndex = 0;
        uint32_t textureIndex = 0;
        uint32_t storageIndex = 0;
        for (uint32_t rangeIndex = 0; rangeIndex < pipelineDesc.resourceRangesNum; ++rangeIndex)
        {
            const nrd::ResourceRangeDesc& range = pipelineDesc.resourceRanges[rangeIndex];
            for (uint32_t descriptorIndex = 0; descriptorIndex < range.descriptorsNum; ++descriptorIndex, ++resourceIndex)
            {
                const nrd::ResourceDesc& resourceDesc = dispatch.resources[resourceIndex];
                ID3D12Resource* resource = m_Impl->ResolveResource(resourceDesc, userBindings);
                const uint32_t localIndex = range.descriptorType == nrd::DescriptorType::TEXTURE
                    ? textureIndex++
                    : m_Impl->maxTextureDescriptors + storageIndex++;
                const D3D12_CPU_DESCRIPTOR_HANDLE destination{
                    blockStart.ptr + localIndex * m_Impl->descriptorIncrement
                };
                m_Impl->WriteDescriptor(commandList, destination, resource, range.descriptorType);
            }
        }

        uint64_t constantOffset = blockIndex * m_Impl->constantBlockSize;
        if (dispatch.constantBufferDataSize)
        {
            if (dispatch.constantBufferDataSize > m_Impl->constantBlockSize || !dispatch.constantBufferData)
            {
                m_Impl->SetError("Invalid NRD dispatch constant data");
                return false;
            }
            std::memcpy(static_cast<uint8_t*>(m_Impl->mappedConstantBuffer) + constantOffset,
                dispatch.constantBufferData, dispatch.constantBufferDataSize);
        }

        commandList->SetComputeRootSignature(pipelineObjects.rootSignature.Get());
        commandList->SetPipelineState(pipelineObjects.pipelineState.Get());
        commandList->SetComputeRootConstantBufferView(0,
            m_Impl->constantBuffer->GetGPUVirtualAddress() + constantOffset);

        if (pipelineObjects.textureTableParameter != UINT32_MAX)
        {
            const D3D12_GPU_DESCRIPTOR_HANDLE handle{
                gpuHeapStart.ptr + blockDescriptorIndex * m_Impl->descriptorIncrement
            };
            commandList->SetComputeRootDescriptorTable(pipelineObjects.textureTableParameter, handle);
        }
        if (pipelineObjects.storageTableParameter != UINT32_MAX)
        {
            const D3D12_GPU_DESCRIPTOR_HANDLE handle{
                gpuHeapStart.ptr + (blockDescriptorIndex + m_Impl->maxTextureDescriptors) * m_Impl->descriptorIncrement
            };
            commandList->SetComputeRootDescriptorTable(pipelineObjects.storageTableParameter, handle);
        }

        commandList->Dispatch(dispatch.gridWidth, dispatch.gridHeight, 1);
    }

    // Restore application-owned resources to the states promised by the API.
    for (uint32_t typeIndex = 0; typeIndex < static_cast<uint32_t>(nrd::ResourceType::MAX_NUM); ++typeIndex)
    {
        const Impl::UserBinding& binding = userBindings[typeIndex];
        if (binding.resource)
            m_Impl->TransitionResource(commandList, binding.resource, binding.restoreState);
    }

    if (m_Impl->settings.enableGpuTiming && m_Impl->timestampHeap)
    {
        commandList->EndQuery(m_Impl->timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
            m_Impl->frameSlot * 2);
        commandList->ResolveQueryData(m_Impl->timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
            m_Impl->frameSlot * 2, 2, m_Impl->timestampReadbacks[m_Impl->frameSlot].Get(), 0);
    }

    m_Impl->previousViewToClip = frame.viewToClip;
    m_Impl->previousWorldToView = frame.worldToView;
    m_Impl->previousJitter = frame.cameraJitter;
    m_Impl->previousRectWidth = rectWidth;
    m_Impl->previousRectHeight = rectHeight;
    m_Impl->previousLightingEpoch = frame.lightingEpoch;
    m_Impl->previousSceneEpoch = frame.sceneEpoch;
    m_Impl->previousHistoryConfidence = historyConfidence;
    m_Impl->previousDisocclusionMix = disocclusionMix;
    m_Impl->previousMotionVectorKind = frame.motionVectorKind;
    m_Impl->hasPreviousFrame = true;
    m_Impl->pendingResetReason = NRDHistoryResetReason::None;

    ++m_Impl->frameCounter;
    m_Impl->lastTimingSlot = m_Impl->frameSlot;
    m_Impl->frameSlot = m_Impl->frameCounter % m_Impl->settings.queuedFrameCount;
    m_Impl->diagnostics.frameIndex = m_Impl->frameCounter;
    m_Impl->diagnostics.dispatchCount = dispatchCount;
    m_Impl->diagnostics.accumulationMode = common.accumulationMode;
    m_Impl->diagnostics.lastHistoryResetReason = resetReason;

    const auto cpuEnd = std::chrono::steady_clock::now();
    m_Impl->diagnostics.cpuRecordMilliseconds =
        std::chrono::duration<double, std::milli>(cpuEnd - cpuStart).count();
    return true;
}

void NRDAdapter::NotifyCommandListSubmitted(ID3D12CommandQueue* queue)
{
    if (!m_Impl || !m_Impl->settings.enableGpuTiming || !m_Impl->timingFence || !queue)
        return;

    const uint64_t value = ++m_Impl->timingFenceValue;
    if (FAILED(queue->Signal(m_Impl->timingFence.Get(), value)))
        return;
    m_Impl->timingRequests.push_back({m_Impl->lastTimingSlot, value});
}

void NRDAdapter::PollGpuTiming()
{
    if (!m_Impl || !m_Impl->timingFence || m_Impl->timingRequests.empty())
        return;

    const uint64_t completed = m_Impl->timingFence->GetCompletedValue();
    while (!m_Impl->timingRequests.empty() && m_Impl->timingRequests.front().fenceValue <= completed)
    {
        const Impl::TimingRequest request = m_Impl->timingRequests.front();
        m_Impl->timingRequests.pop_front();

        void* mapped = nullptr;
        if (FAILED(m_Impl->timestampReadbacks[request.slot]->Map(0, nullptr, &mapped)) || !mapped)
            continue;
        const uint64_t* timestamps = static_cast<const uint64_t*>(mapped);
        const uint64_t begin = timestamps[0];
        const uint64_t end = timestamps[1];
        m_Impl->timestampReadbacks[request.slot]->Unmap(0, nullptr);
        if (end >= begin && m_Impl->timestampFrequency)
        {
            m_Impl->diagnostics.gpuMilliseconds =
                double(end - begin) / double(m_Impl->timestampFrequency) * 1000.0;
        }
    }
}

void NRDAdapter::SetSmoothedFps(float smoothedFps)
{
    if (m_Impl && smoothedFps > 0.0f && std::isfinite(smoothedFps))
        m_Impl->smoothedFps = smoothedFps;
}

float NRDAdapter::GetSmoothedFps() const
{
    return m_Impl ? m_Impl->smoothedFps : 0.0f;
}

nrd::ReblurSettings& NRDAdapter::GetReblurSettings()
{
    return m_Impl->settings.reblur;
}

nrd::RelaxSettings& NRDAdapter::GetRelaxSettings()
{
    return m_Impl->settings.relax;
}

const NRDDiagnostics& NRDAdapter::GetDiagnostics() const
{
    static const NRDDiagnostics empty{};
    return m_Impl ? m_Impl->diagnostics : empty;
}

const std::string& NRDAdapter::GetLastError() const
{
    static const std::string empty;
    return m_Impl ? m_Impl->diagnostics.lastError : empty;
}

bool NRDAdapter::IsInitialized() const
{
    return m_Impl && m_Impl->initialized;
}

} // namespace MyEngine
