# Standalone SzEngine GI replacement

## Requested outcome

The user chose to keep SzEngine standalone and build its own GI. Unreal Lumen
remains an architectural reference, not a linked or copied renderer.

## Source dependencies checked

The local Unreal tree at
`C:\Users\cseke\Documents\unreal\UnrealEngine-release\Engine` contains
64 C++/header files in `Source/Runtime/Renderer/Private/Lumen` and 95 files in
`Shaders/Private/Lumen`. `LumenDiffuseIndirect.cpp` uses Unreal's
`FRDGBuilder`, scene textures, radiance cache, screen probe gather, global
distance field, and view state. `LumenSceneLighting.cpp` uses
`FLumenSceneData`, mesh cards, deferred shading, and Unreal's shader
parameter/pipeline infrastructure. The hardware tracing path also includes
Nanite ray tracing. These are parts of the Unreal renderer, not an isolated
library with an API compatible with `DX12DDGI`.

SzEngine's GI integration points are `src/Renderer/DX12/DX12DDGI.hpp/.cpp`,
`src/Core/Application.cpp`, `shaders/Scene.hlsl`, and the editor GI settings
in `editor/Engine/SzRenderer/NativeViewport.cpp`. The former
`cmake/RTXGI.cmake` SDK integration was removed.

## Selected implementation

The NVIDIA SDK build and shader includes were removed. The existing
`DX12DDGI` interface now runs original SzEngine code: 16×8×16 diffuse
probes, deterministic ray directions, TLAS intersection, hit material
albedo/emission, shadowed Sun and local lights, and first-order directional
radiance. Two buffers alternate between tracing and scene shading. One eighth
of the probes refreshes per frame after an initial full update; unchanged
probes retain their previous value. The scene keeps analytic sky fill and adds
the bounced component, so a cache reset cannot turn the car black for one
frame. This is a local diffuse GI implementation, not a Lumen port.

The active Unreal EULA permits private use and modification of Engine Code,
but distribution of a product containing it has explicit conditions. Before
shipping Unreal code inside another editor, verify the applicable license and
distribution route. No Unreal source has been copied into SzEngine here.

## Validation and limits

Release `SzEditorApp` and `SzTests` build, CTest passes, and a 12-frame BMW
scene run with DX12 GPU validation reported zero errors. In a separate
30-frame static capture, excluding the initial load frame, the mean
frame-to-frame RGB change in the central viewport remained below 0.06/255.
A 60-frame Sun transform sweep went from lit sunset to dark night without a
later bright flash. This validates the tested path, not every editor
interaction or the exact user video.

The implementation provides one diffuse bounce approximation. It does not
include Lumen's surface cards, screen probes, multi-bounce radiance cache,
reflection tracing, or its full occlusion and disocclusion handling. Matching
the supplied photograph 1:1 needs additional work in atmosphere, reflections,
materials, assets and camera framing.

## 2026-12-01 update: full Lumen-style GI

The request to "completely replace RTXGI with what Unreal has" is now
implemented to the extent the engine architecture allows:

* All RTXGI remnants were removed: `cmake/RTXGI.cmake` and
  `ThirdParty/RTXGI-DDGI` were deleted, the dependency manifest no longer
  references the SDK, and `tools/ValidateDDGI.ps1` became
  `tools/ValidateGI.ps1`.
* The probe pass (`shaders/DDGITrace.hlsl`) now lays probes onto surfaces
  (surface alignment) and evaluates direct sun plus local lights per hit with
  one cosine-weighted secondary bounce (expanded, since HLSL forbids
  recursion).
* A new screen-space gather (`shaders/GIScreen.hlsl`, host-pass
  `DX12DDGI::CompositeGI`) runs after the surface pass and before the TAA
  resolve, mirroring Lumen's screen probes: short-range hemisphere rays from
  each G-buffer pixel, motion-vector temporal denoising with luminance
  clipping, and an additive composite that replaces the far probe irradiance
  near the camera. Single-sample and MSAA permutations are used.
* Shader helpers were factored into `shaders/GITraceCommon.hlsli`.

Editor labels moved from "RTXGI DDGI" to "Global Illumination - Lumen-style
GI" / "Dynamic GI"; the serialized camera property keys (`ddgiEnabled`, …)
were kept so existing scenes keep working, and CLI flags moved from
`--ddgi-*` to `--gi-*`. GPU timings are "GI irradiance probes" and
"GI screen gather".

Remaining limits: not a 1:1 Lumen port (no surface cache/mesh cards, no
radiance cache interleaving, reflections unchanged); validations cover the
capture paths only.
