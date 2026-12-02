# Lumen-style GI editor controls

Rendering > Global Illumination - Lumen-style GI: status and completed per-view GPU timings, camera override for live A/B testing, GI intensity/spacing/hysteresis/relocation/classification, ray budget (64/128/256/512), reset history, GI-only/irradiance/distance/proximity-state surface diagnostics.

The camera's serialized ddgiRays property defaults to 128; non-preset values are snapped to a supported budget. Editor preview overrides are intentionally transient and excluded from standalone runtime. Camera settings are persisted in the scene. The nearest-probe diagnostics are surface views, not free-floating sphere overlays. The GI-only view isolates DDGI diffuse without IBL fallback on surfaces; sky and postprocessing remain active. Debug views are not a replacement for numerical GPU validation.

SDK variants are cached by ray count and view ID to avoid freeing in-flight resources when changing quality. Each initialized variant retains its volume until shutdown, increasing VRAM usage. 32 rays are omitted because relocation/classification reserve fixed rays. No adaptive update scheduler or multi-volume streaming is introduced.

Validation: on Windows build Release and Debug, run SzTests and open Lumen-style GI Color Bounce and BMW Palm Showcase. Test override off/on, each quality, repeated switching, resize, Play, GI on/off at identical camera, debug modes and reset. Capture with DX12 validation and compare completed DDGI pass GPU timings. No Windows/DXC/GPU execution performed by this source-editing session.

## Automated capture gate

Run `powershell -ExecutionPolicy Bypass -File tools/ValidateDDGI.ps1` after closing the editor. It builds Release and Debug, runs CTest, captures the bounce and BMW scenes with DDGI on/off, checks every ray preset and all debug modes, and checks DX12 validation plus requested SDK volume initialization. Images still require visual review. Use `--ddgi-off`, `--ddgi-on`, `--ddgi-rays 64|128|256|512`, `--ddgi-debug 0..4` for reproducible captures.
