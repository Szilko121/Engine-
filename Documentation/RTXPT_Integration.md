# RTXPT integration branch — stage 1 (not a completed backend)

## Source baseline
- SzEngine feature/renderer2 base: e48491db14cdee591967c03f75917630738dcf76.
- NVIDIA RTXPT 1.9.0: 303b408ab81790a5051abd7573830b7a4112eb8e.
- Upstream [README](https://github.com/NVIDIA-RTX/RTXPT/blob/303b408ab81790a5051abd7573830b7a4112eb8e/README.md), [design](https://github.com/NVIDIA-RTX/RTXPT/blob/303b408ab81790a5051abd7573830b7a4112eb8e/Docs/Design.md), [Intro Sample](https://github.com/NVIDIA-RTX/RTXPT/blob/303b408ab81790a5051abd7573830b7a4112eb8e/Docs/intro-sample.md).
- Current Advanced Sample uses NEE-AT + SHaRC + DLSS Ray Reconstruction; ReSTIR DI/GI and NRD are an alternative/fallback route. Do not simultaneously add every estimator's output to the same lighting term.
- NVIDIA sources and assets are local dependencies, not republished here. Review upstream LICENSE.txt and each submodule license before use/distribution.

## Run on Windows (Visual Studio 2022 x64, CMake >= 4.1)
From repository root, after reviewing SDK licenses:
```powershell
powershell -ExecutionPolicy Bypass -File tools/SetupRTXPT.ps1 -Action Setup
powershell -ExecutionPolicy Bypass -File tools/SetupRTXPT.ps1 -Action Build
powershell -ExecutionPolicy Bypass -File tools/SetupRTXPT.ps1 -Action Run -Mode Ultra
powershell -ExecutionPolicy Bypass -File tools/SetupRTXPT.ps1 -Action Capture -Mode Reference
```
The setup selects the exact upstream commit, recursively initializes NRD, RTXDI-Library, SHaRC, Donut/NVRHI, NVAPI, OMM, RTXTF, cxxopts and Assets. Upstream CMake fetches the pinned DXC, Agility SDK, Streamline and other build dependencies. These commands require internet and a supported driver. Use -WithoutAgility only if the GPU/driver lacks required DXR 1.2/SM 6.9 support. Do not manually mix SDK versions. Build and runtime are independent of SzEngine; the tool does not silently activate RTXPT in the editor.

Reference modes: Ultra (Advanced RTXPT, SHaRC + DLSS-RR quality), NRD (ReSTIR DI/GI requested, NRD standalone, TAA), Reference (512 spp requested), Intro (IntroSample). The script checks exact scene names and writes reference captures in Reports/RTXPT. Confirm actual active settings in the upstream UI; driver support and upstream mode restrictions may override requests.

## Demo
tools/RTXPTDemo contains a self-contained glTF representation of the existing RTXGI DDGI Color Bounce.szscene (blob 1cef31fd1e1d679a711254eb13ff0cdc79668892). Seven primitive geometry nodes, seven metallic/roughness materials, the original point light (lumens divided by 4pi, CCT applied), and a camera. Z is reflected to match glTF camera coordinates, colors are converted from sRGB to linear factors. Camera uses original scene camera, not the editor's special fixed orbit camera. No separate HDR environment or identical exposure/tonemap is guaranteed; use as a structural/reference test, not a pixel-identical comparison. Other SzEngine scenes and FBX/material graphs are not converted.

## Native changes: signed indirect diffuse replacement
- Main forward PSO now writes seven MRTs. SV_Target5 records the already applied forward probe RGB and full-precision device depth; SV_Target6 stores linear diffuse response, including AO, Fresnel/metallic term, GI intensity, temporal confidence and atmospheric transmission, with a validity flag.
- New resources are allocated, cleared, retired across offscreen view resize, transitioned and bound in single-sample/MSAA variants. Legacy ocean uses its previous five MRTs.
- Composite uses original - recordedProbe + filteredRadiance * response, not positive-only residual; invalid, stale or mixed-surface MSAA samples preserve forward color. Thin leaves, automotive clear coat, wet films, translucent materials and the custom sunset ground retain their old forward probe contribution pending a layered BSDF integration. Analytic sky remains unoccluded; this is not yet a unified path tracer.
- Original material asset schema and the existing GI settings stay intact. The new targets increase memory by 24 bytes per pixel per MSAA sample per allocated view (about 47.5 MiB at 1080p 1x; ~380 MiB at 8x, before allocation padding). Profile on target hardware.
- Main and editor Scene.hlsl mirrors match. The older project-local Scene.hlsl is not the native runtime compiler input; do not use it as the canonical shader.

## Validation
```powershell
python tools/TestGIMath.py
python tools/TestRTXPTIntegration.py
cmake -S editor -B build/vs2022 -G "Visual Studio 17 2022" -A x64
powershell -ExecutionPolicy Bypass -File tools/ValidateGI.ps1
```
The Python tests check math and source contracts, not actual GPU execution. Windows, DXC, DXR, NVIDIA SDK acquisition and rendering were not available in the editing environment. Do not merge before Debug/Release and GPU validation pass; inspect Cornell GI ON/OFF, moving light and camera, and BMW water/foliage/car paint at 1x/2x/4x/8x MSAA. Check signed negative contributions and direct/specular preservation in HDR, not just displayed pixels.

## Required to finish native RTXPT
1. Port or bridge the upstream RtxptCore device/resource abstraction with one authoritative D3D12 device, descriptor allocation, fences, resize, frame synchronization and rendering lifetime; separate native backend selection, no silent fallback.
2. Export full SzScene mesh/instance data, skinned geometry, alpha-test textures, UV transforms and light records to shared bindless scene/material buffers; build the RTXPT-compatible BLAS/TLAS and light tables.
3. Define a versioned linear PBR BSDF contract for metallic-roughness, texture and normal maps, clear coat, anisotropy, IOR/transmission, emissive triangles, foliage/two-sided and layered water. Preserve import/serialization compatibility; use matching BSDF evaluation and sampling on primary and secondary rays.
4. Implement a unified path-transport pass, SHaRC cache update/query/reset, NEE-AT or alternative ReSTIR sampling with matching PDFs, visibility and MIS. Disable old GI/IBL/reflection contributions on this backend to avoid energy duplication. Add sky/environment importance sampling and dynamic lights.
5. Produce actual denoiser guides: linear depth, world normal, roughness, diffuse/specular albedo and radiance, hit distance, motion vectors, disocclusion and reset flags; integrate DLSS-RR or NRD (not blindly both). Handle camera cuts, resize, animated geometry and lighting edits.
6. Connect native HDR output to the existing editor viewport and runtime, GPU profiling, scene save/load, quality settings and build packaging with SDK redistribution obligations. Validate against the same original reference scene, matched camera/exposure/lighting, no GI double counting, and measured GPU performance.
Only these steps plus real GPU verification establish a completed RTXPT backend. No claim of GTA VI's proprietary algorithm or pixel-identical Rockstar lighting is made.
