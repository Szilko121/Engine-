# Renderer 2 development and validation gate

Branch feature/renderer2, baseline 5c573a53a92330e40ed9aee2f14474e98a7c8868.

## Source changes
- Refittable spatial hierarchy and conservative camera/cascade culling, original draw order preserved; brute-force comparison tests.
- 4096 bytes of light arrays removed from every surface constant upload and written once per view.
- View-local camera history and discontinuity rejection; not object motion vectors or TAA.
- Dependency-scheduled viewport and UI passes with real RHI transitions. Native internal passes still manage their own resources.
- Per-view HDR/depth/geometry target ownership and frame-slot resource retirement.
- GPU timestamps for viewport, CSM, atmosphere, DXR, shading, auxiliary and display passes. Nested timings are inclusive.
- VSync switch, MSAA controls, draw/culling telemetry, warmup exclusion, CSV and deterministic editable stress workloads.

## Acceptance gates
1. Run tools/ValidateFilament.ps1; all builds, tests and GPU captures must pass.
2. Test two differently sized views, docking, resize, AA changes, Play, material preview. No GPU validation errors.
3. Run tools/BenchmarkRenderer2.ps1 at identical settings; compare median and p95/p99, GPU timings and memory. GPU timings refer to a previously completed frame slot; do not add nested scopes. Stress objects are synthetic, not a streamed open world.
4. Compare existing PBR/AgX/atmosphere captures.
5. Complete native render graph, transient memory, queue synchronization, full G-buffer and object velocities, temporal jitter/history, resource budgets.
6. Integrate real RTXGI/NRD, clouds, RTXDI, DLSS/FSR, meshlet hierarchy/LOD/streaming, large-world cells/jobs/I/O and precision, in validated dependency order.
7. Build editable BMW rooftop scene with actual high-resolution licensed assets and day/golden-hour lighting. No reference image as background.
8. Validate packaging, runtime/editor parity, memory and frame pacing with real game workloads.

No Windows compiler, DXC or RTX 5090 test was run by the source editing environment. Existing logs are historical. Do not merge until the branch passes validation.

## Follow-up implementation

- Real D3D12 indexed instancing for consecutive compatible opaque surface draws and same-material shadow casters. New vertex shaders consume model and inverse-transpose normal columns. Transparent and BMW multi-material surface draws keep their previous path. Rendering > GPU instancing or --no-instancing restores individual draws. Compare identical scenes using -CompareInstancing.
- CPU-built conservative 32x32 screen-tile point/spot light lists, dynamically sized raw GPU buffers and full-scan fallback when the reference budget is exceeded. Removes the legacy 64-light cap. Not RTXDI or compute-driven clustered culling. Infinite-range lights conservatively cover all tiles; budget fallback can be slow. Tests cover more than 64 lights, bounds and overflow fallback.
- ValidateFilament now checks mirrored shadow shaders and captures stress-scene instancing on/off and 128-light cases. BenchmarkRenderer2 supports -StressLights. GPU pass times remain inclusive; visually compare captures (not byte-for-byte because of timestamps and UI).
- No Windows build, DXC or real GPU validation has yet been executed for these changes.

## Rigid motion vectors

- Separate per-view RGBA16F multisampled motion target (RG: previous minus current normalized UV; B: validity). Main surface PSOs write geometry, HDR and motion together. Motion uses the closest geometry sample in the MSAA display path.
- Stable editor object IDs and monotonic native entity IDs; per-view previous transforms; invalidate on camera discontinuity, view recreation, missing history or changed mesh/car visibility. Instanced draws carry previous clip transforms in their instance records.
- Rendering > Motion vectors (debug) or --motion-debug: grey = valid stationary; RG = signed displacement, magenta = invalid geometry history, dark = background. Capture tests for 1x and 4x. Inspect moving rigid objects manually in addition to static captures.
- This is not a completed temporal reconstruction pipeline. Skinned/deforming meshes, generated terrain/HLOD, auxiliary renderers, transparent/reactive masks, camera jitter, exposure history, and temporal color rejection remain incomplete. Generated terrain/HLOD intentionally produce invalid vectors. Legacy auxiliary passes retain their old MRT binding and must migrate before SDK integration. Windows/DXC/GPU tests pending.

## Surface G-buffer channels

Main forward shading writes two additional MRTs: linear RGB base color + metalness (RGBA16F), roughness + material AO + clear coat + full precision device-depth tag (RGBA32F). The existing packed normal/depth and motion targets remain. All attachments are per view; closest-depth MSAA sample selected consistently. Depth-tag mismatch disables stale motion/material history when a legacy pass overwrites the geometry target. Surface debug exposes base color, roughness, metalness, normal, material AO, log distance, clear coat and motion. Diagnostic modes bypass tone mapping. Automated captures cover all material modes at 1x and roughness at 4x. These are actual surface outputs, not a deferred lighting conversion; emissive, material ID, reactive mask, auxiliary/deformed geometry and temporal reconstruction remain incomplete. Extra attachment memory: 24 bytes/pixel/sample before allocation alignment. Real Windows/DXC/GPU validation pending.

## History discontinuity checks
History now rejects viewport coordinate changes, FOV changes, invalid timestamps and camera cuts, and explicitly resets when loading/creating scenes and entering/leaving Play. The dependency-free policy has unit tests. Motion blur only reads the necessary depth, material depth tag and motion attachments. Orthographic size/projection changes beyond the recorded FOV/rectangle remain a future improvement. No temporal accumulation is enabled yet.
