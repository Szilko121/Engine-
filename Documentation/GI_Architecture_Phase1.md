# SzEngine GI — correctness first

Reference reviewed: user-supplied Engine_Code_Training_500MB_split(1)(1).zip,
two JSONL corpus parts. Relevant source entries include
LumenScreenProbeFiltering.usf (screen depth, scene normal, hit distance),
LumenScreenProbeGatherTemporal.usf (temporal history),
LumenIrradianceFieldInterpolation.ush (irradiance, occlusion and validity),
LumenScreenProbeImportanceSampling.usf (normalized PDF),
LumenRadianceCacheUpdate.usf (priority and update budgets).
These are architectural reference concepts, not imported Unreal shader code.
This patch implements original SzEngine HLSL/C++ against its existing DX12 API.

- True triangle hit normals with inverse transpose, shared textured albedo and alpha
  evaluation in both passes, linear local light colors, proper cosine PDF and
  secondary bounce throughput; shadowed secondary direct lighting.
- 2048 fixed-grid probes, first-order directional radiance moments plus six
  normalized hit-distance moment records per probe, backface classification
  and geometry-aware interpolation. Scroll overlap remaps previous grid indices.
  No relocation until offsets and visibility can be stored consistently.
- Correct signed G-buffer normal decode, viewport Y and origin, row-vector
  reconstruction, motion UV-to-pixels, depth and normal history rejection,
  initialization and resize retirement. A shared descriptor heap provides
  identical ray materials and mesh data to both passes.
- Near-field residual is positive-only as a conservative correction; exact
  signed replacement needs a dedicated diffuse-GI target. It is not a
  fully energy-conserving complete GI solution. Analytic sky remains unoccluded
  by this GI cache; misses do not add a duplicate sky term.
- 32 primary rays/probe/frame; 64–512 selects the number of interleaved
  directions, not instantaneous ray count. Full-resolution two-ray screen
  gather remains expensive. Next steps: low-resolution tiled gather, spatial
  bilateral filter and upsample, adaptive trace budget, multiple cache levels,
  exact indirect-only composite, emissive/area light sampling and reference
  comparison. No surface cards or complete Lumen port.
- Windows/DXC/DXR execution unavailable in this source-editing session.
  ValidateGI.ps1 uses the existing scene path and requires the screen pipeline
  log. A passing GPU validation does not establish photorealistic correctness.

## Half-resolution screen gather and bilateral resolve

The next change separates ray tracing/temporal accumulation from the full
resolution composite. History and normal/depth validation targets are
ceil(width/2) by ceil(height/2); 2 cosine rays are traced per tile instead of
per full-resolution pixel. A 3x3 depth-plane/normal/spatial filter reconstructs
full resolution GI and falls back to forward probe lighting on rejected
neighbors. Separate immutable per-frame descriptor tables bind previous and
current histories. There is still a full-resolution colour pass, and the
positive-only residual remains an approximation. At 1920x1080 this reduces
the screen gather's maximum primary ray count from 4,147,200 to 1,036,800;
the probe pass adds 65,536 primary rays, and shadow/bounce rays are additional.
These are mathematical counts, not measured GPU timings.

## Compact-scene coverage and validation

The existing Cornell-style room spans about 8x4x10 m and uses 0.75 m probe
spacing. Its camera is outside the opening; a camera-centred 11.25x5.25x11.25 m
volume can miss the room. When drawable bounds fit one grid, the host now
anchors the grid to their center; large worlds remain camera-relative.
Local-light data changes shorten probe history and invalidate screen history.
The test scene opens with a fixed front camera, and ValidateGI compares
matched viewport GI-on/off captures, reporting a pixel difference heuristic.
The scene still uses a point-light area approximation, not a true sampled
rectangular emitter. A nonzero difference does not prove physically correct
color bleeding; inspect the red/green reflection on neutral surfaces.
