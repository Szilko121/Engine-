#pragma once

// Native DirectX 12 adapter for NVIDIA Real-Time Denoisers (NRD).
//
// The adapter drives the genuine NRD library and its embedded DXIL shaders.  It
// does not implement a blur substitute.  Diffuse and specular radiance are
// supplied and consumed as separate signals through NRD's
// REBLUR_DIFFUSE_SPECULAR / RELAX_DIFFUSE_SPECULAR denoisers; NRD keeps a
// separate temporal history for each lobe.

#include "NRD.h"

#include <cstdint>
#include <memory>
#include <string>

#include <d3d12.h>
#include <glm/glm.hpp>
#include <wrl/client.h>

namespace MyEngine
{

enum class NRDDenoiserKind : uint32_t
{
    Reblur,
    Relax,
};

enum class NRDMotionVectorKind : uint32_t
{
    // IN_MV.xy is in pixels.  NRD receives 1/width and 1/height scales.
    ScreenSpacePixels,
    // IN_MV.xy is already normalized UV.  NRD receives unit scales.
    ScreenSpaceNormalizedUv,
    // IN_MV.xy is in pixels and IN_MV.z is viewZPrev-viewZ.
    ScreenSpace2_5DPixels,
    // IN_MV.xyz is world-space motion.  Camera motion must not be included.
    WorldSpace,
};

enum class NRDHistoryResetReason : uint32_t
{
    None,
    FirstFrame,
    CameraTeleport,
    Resize,
    DayNight,
    SceneChanged,
    Manual,
    InvalidInput,
};

struct NRDAdapterSettings
{
    NRDDenoiserKind denoiserKind = NRDDenoiserKind::Reblur;

    // These are passed directly to nrd::SetDenoiserSettings.  The selected
    // structure is used; the other one is ignored.
    nrd::ReblurSettings reblur{};
    nrd::RelaxSettings relax{};

    // Number of command lists that may be in flight.  Descriptor and constant
    // buffer slots are rotated using this value.  It must be at least the
    // renderer's number of queued frames.
    uint32_t queuedFrameCount = 3;

    // Enables NRD's built-in RGBA8 validation/debug layer.  The application
    // must provide NRDFrameResources::validationOutput and preserve its
    // contents between frames.
    bool enableValidation = false;

    // 0 disables split screen, 1 shows noisy input, values in (0;1) split it.
    // A negative value means "use NRDFrameSettings::splitScreen".
    float splitScreen = -1.0f;

    // Enables the adapter-owned timestamp query/readback path.  Call
    // NotifyCommandListSubmitted after ExecuteCommandLists to make the
    // result available.
    bool enableGpuTiming = false;

    // Automatic camera teleport detection.  Explicit resets are always
    // honored, so camera-relative renderers should use forceHistoryReset.
    bool autoDetectCameraTeleport = true;
    float cameraTeleportPositionThreshold = 10.0f;
    float cameraTeleportRotationThresholdDegrees = 30.0f;

    // Convert NRD's frame-count history limits to time-based limits using a
    // low-pass-filtered frame rate.  Call SetSmoothedFps once per frame.
    bool adaptHistoryLengthToFrameRate = true;
    float reblurAccumulationTime = nrd::REBLUR_DEFAULT_ACCUMULATION_TIME;
    float relaxDiffuseAccumulationTime = nrd::RELAX_DEFAULT_ACCUMULATION_TIME;
    float relaxSpecularAccumulationTime = nrd::RELAX_DEFAULT_ACCUMULATION_TIME;
};

struct NRDFrameSettings
{
    // Current, non-jittered camera matrices.  glm's default storage is
    // column-major, which is the layout required by NRD.
    glm::mat4 viewToClip = glm::mat4(1.0f);
    glm::mat4 worldToView = glm::mat4(1.0f);

    // Normalized sample offset in [-0.5;0.5].  Use sampleUv = pixelUv+jitter.
    // The adapter retains the previous frame's value and passes both to NRD.
    glm::vec2 cameraJitter = glm::vec2(0.0f);

    // Immediate frame time.  Use 0 only when NRD should measure it internally.
    float frameTimeMs = 16.666667f;

    // Active denoising rectangle.  Zero means the full resource size.
    uint16_t rectWidth = 0;
    uint16_t rectHeight = 0;

    // Optional viewport origins.  These require the NRD build to enable
    // NRD_SUPPORTS_VIEWPORT_OFFSET.
    uint32_t inputRectOrigin[2] = {0, 0};
    uint32_t outputRectOrigin[2] = {0, 0};

    NRDMotionVectorKind motionVectorKind = NRDMotionVectorKind::ScreenSpacePixels;

    // Optional override of the scale applied by NRD.  A zero vector selects
    // the scale implied by motionVectorKind.
    glm::vec3 motionVectorScale = glm::vec3(0.0f);

    // Applied after scaling: mv = IN_MV * motionVectorScale + motionVectorBias.
    glm::vec3 motionVectorBias = glm::vec3(0.0f);

    float viewZScale = 1.0f;
    float denoisingRange = 500000.0f;
    float disocclusionThreshold = 0.01f;
    float disocclusionThresholdAlternate = 0.05f;

    // Material IDs require the recommended R10G10B10A2 normal encoding.
    float cameraAttachedReflectionMaterialID = 999.0f;
    float strandMaterialID = 999.0f;
    float historyFixAlternatePixelStrideMaterialID = 999.0f;
    float strandThickness = 80e-6f;

    // Increments only when the lighting state changes discontinuously (for
    // example, a day/night preset switch).  A change invalidates history.
    uint64_t lightingEpoch = 0;
    uint64_t sceneEpoch = 0;

    // Explicit history invalidation.  This is required for teleports in
    // camera-relative renderers where automatic position detection is not
    // meaningful.
    bool forceHistoryReset = false;
    NRDHistoryResetReason forceHistoryResetReason = NRDHistoryResetReason::Manual;

    // Negative means "use NRDAdapterSettings::splitScreen".
    float splitScreen = -1.0f;

    // NRD's optional diagnostic scalar.
    float debug = 0.0f;
};

struct NRDFrameResources
{
    // RGBA16_FLOAT.  NRD's temporal stabilization pass writes motion data,
    // therefore this resource must allow unordered access.
    ID3D12Resource* motionVectors = nullptr;

    // Must match nrd::GetLibraryDesc()->normalEncoding.  The recommended
    // build uses R10G10B10A2_UNORM.
    ID3D12Resource* normalRoughness = nullptr;

    // Linear view-space Z, R16_FLOAT or R32_FLOAT.  It must use the same
    // world-to-view space as worldToView in NRDFrameSettings.
    ID3D12Resource* viewZ = nullptr;

    // Separate noisy diffuse/specular signals.  REBLUR expects normalized
    // hit distance in .w; RELAX expects raw in-lobe hit distance.
    ID3D12Resource* diffuseRadianceHitDistance = nullptr;
    ID3D12Resource* specularRadianceHitDistance = nullptr;

    // Denoised outputs.  RGBA16_FLOAT and unordered-access capable.
    ID3D12Resource* diffuseOutput = nullptr;
    ID3D12Resource* specularOutput = nullptr;

    // Optional R8_UNORM confidence inputs.  Both must be supplied together.
    ID3D12Resource* diffuseConfidence = nullptr;
    ID3D12Resource* specularConfidence = nullptr;

    // Optional R8_UNORM disocclusion-threshold selector.
    ID3D12Resource* disocclusionThresholdMix = nullptr;

    // Optional RGBA8_UNORM NRD validation/debug target.  Required when
    // validation is enabled and must persist between frames.
    ID3D12Resource* validationOutput = nullptr;

    // Expected states before Execute().  The adapter restores these states
    // after recording the NRD work.
    D3D12_RESOURCE_STATES inputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES outputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
};

struct NRDDiagnostics
{
    uint64_t frameIndex = 0;
    uint32_t dispatchCount = 0;
    uint64_t allocatedResourceBytes = 0;
    double cpuRecordMilliseconds = 0.0;
    double gpuMilliseconds = 0.0;
    nrd::AccumulationMode accumulationMode = nrd::AccumulationMode::CLEAR_AND_RESTART;
    NRDHistoryResetReason lastHistoryResetReason = NRDHistoryResetReason::None;
    std::string lastError;
};

class NRDAdapter
{
public:
    NRDAdapter();
    ~NRDAdapter();

    NRDAdapter(const NRDAdapter&) = delete;
    NRDAdapter& operator=(const NRDAdapter&) = delete;

    bool Init(ID3D12Device* device,
              ID3D12CommandQueue* queue,
              UINT width,
              UINT height,
              const NRDAdapterSettings& settings);

    // Recreates NRD's permanent/transient pools for a new resource size.
    // The caller must ensure that no command list using this adapter is in
    // flight.  History is reset and the first subsequent frame is a
    // CLEAR_AND_RESTART frame.
    bool Resize(UINT width, UINT height);

    void Shutdown();

    // Records one NRD frame.  The camera matrices and jitter must describe
    // the current frame; the adapter supplies the matching previous frame.
    bool Execute(ID3D12GraphicsCommandList* commandList,
                 const NRDFrameResources& resources,
                 const NRDFrameSettings& settings);

    // Call after the command list has been submitted to the queue.  This is
    // only required when GPU timing is enabled.
    void NotifyCommandListSubmitted(ID3D12CommandQueue* queue);

    // Attempts to collect a completed GPU timestamp.  Safe to call every
    // frame; it does not block.
    void PollGpuTiming();

    void SetSmoothedFps(float smoothedFps);
    float GetSmoothedFps() const;

    nrd::ReblurSettings& GetReblurSettings();
    nrd::RelaxSettings& GetRelaxSettings();

    const NRDDiagnostics& GetDiagnostics() const;
    const std::string& GetLastError() const;
    bool IsInitialized() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

} // namespace MyEngine
