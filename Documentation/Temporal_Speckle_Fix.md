# Temporal speckle and flicker correction

Baseline 11e666d. User reports small moving dots and a noisy image. No new capture was supplied. Source-level findings: projection jitter was applied even to 8x MSAA; the post AO/SSR pass runs after TAA, so the jittered geometry buffer reintroduces instability. The TAA history had no depth validation and treated invalid motion as stationary even during camera motion. Strong one-frame changes caused an immediate history reset. Wet-film sun highlights were sharper than the filtered substrate.

Changes:
- Fixed raster grid at 2/4/8x MSAA, retaining temporal accumulation. 1x retains reduced Halton jitter (except explicit frozen comparison mode).
- Current surface depth and previous projected depth tag are validated against FP16 history alpha, encoded as sqrt(1-deviceDepth). Motion.w is no longer reserved. Reject out-of-range reprojection, sky/geometry transitions and missing motion on moving cameras. Preserve existing HDR format and lifetime barriers.
- Neighborhood variance clipping, bounded luminance response, bilinear history on static pixels and Catmull-Rom on moving pixels.
- SSR hit confidence accounts for sample coverage and incidence; wet dielectric highlights receive derivative-based specular filtering. Existing physical sun, GI and scene values retained.

Limitations: the post AO/SSR still runs after TAA; a future render-graph reordering and full temporal denoiser are needed for animated high-quality reflections. The 1x path still uses ordered alpha coverage. This is not a full NRD integration. No Windows build or GPU test performed here. Verify with the actual GPU and the existing ValidateTAA/ValidateCoastalLook scripts.

`tools/ValidateTemporalSpeckle.ps1` measures all pixels in consecutive GPU captures, counts per-pair pixels with at least 12 and 32 code values of maximum RGB-channel change, and saves amplified peak-change heatmaps. Separately tests GI and TAA on/off with frozen animation, plus an animated capture. No thresholds are claimed to prove artifact-free rendering. GPU capture readback is not a performance benchmark. Water roughness uses precomputed quad-safe variance rather than derivatives inside a divergent puddle branch.
