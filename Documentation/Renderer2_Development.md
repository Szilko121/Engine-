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
