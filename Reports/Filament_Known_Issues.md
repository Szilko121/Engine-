# Filament Phase 01.1 – validation status

The logs in this directory are historical measurements. Do not treat them as validation of newer commits.

## Changes awaiting Windows/GPU verification

- The native multi-material BMW path now avoids a whole-object material override and resolves explicit per-section slots before falling back to the original source material. The same resolver is used by the raster, shadow and ray tracing passes.
- The isolated material preview uses a neutral environment, key and fill lights, no scene-specific sunlight tint and no motion blur, bloom or DXR. The preview still uses the native PBR shader.
- Legacy parking reflection and hand-tuned diffuse fill are restricted to legacy mode. The new path must be assessed visually, especially the low-sun exposure, dark surfaces and chrome.
- The unit tests cover RGB serialization, paint slot selection and slot precedence with missing/out-of-range overrides.
- Validation checks the mirrored shader includes and fails on failed process exits or GPU validation errors.

## Required acceptance tests

1. Debug and Release build, CTest, and tools/ValidateFilament.ps1. Record real Windows/DXC/GPU results.
2. Select BMW_2002_Body and edit the assigned paint to red, blue, black and white. Confirm chrome, grille, tyres, glass and lamps are unchanged in Scene View and Game View. Save and reopen the project; confirm persistence. Test discard as well.
3. Inspect the preview for ivory paint, polished metal and rough rubber; rotate the sphere and verify it is not black and responds to edits. GPU validation alone does not verify visible appearance.
4. Compare fixed-camera captures and repeat warmed benchmarks. Inspect shadow acne, overlapping shell geometry, MSAA/alpha coverage and exposure; do not claim that the screenshot artifacts are resolved until reproduced and verified.

## Remaining scope

A generic imported-mesh submesh/material-slot editor, single canonical shader source (mirrors currently checked for equality), fully calibrated physically based IBL, independent coat local reflection, pixel-level GPU numerical regression tests, and shadow/aliasing and environment asset quality improvements remain open. AgX and additional SDK integration are outside this fix.

No new Windows build, GPU capture or performance result was produced by the GitHub-side source edits.

## Phase 01.2 — shadow and spatial AA source changes

- CSM: stable existing camera-centred cascade snapping preserved. Gaussian PCF uses 3x3/5x5/7x7 taps by graphics quality. Five-tap blocker search at high/ultra estimates finite-sun penumbra; filter footprint capped at five shadow texels. Receiver normal offset is 0.05–0.30 texels; comparison depth bias is 0.00004 plus capped receiver gradient. Shadow raster bias is 16, slope 0.75, clamp 0.0005. Main raster bias retains the shell workaround with a 0.00005 clamp.
- DXR directional contact uses a 0.60 m ray with near-hit rejection and distance fade, combined by minimum visibility rather than multiplying the CSM result. Shadow toggle also controls direct DXR contact and point occlusion. Reflection tracing remains independent.
- 1x path: local directional spatial edge filtering in HDR with compressed exposure-adjusted luminance. MSAA path retains hardware resolve and weights post AO/SSR by matching sample coverage. Base and coat specular filtering use the final normal/reflection derivatives independently. Full-color post AO strength reduced from 0.65 to 0.40; this remains an approximation, not indirect-only AO or GI.
- ValidateFilament.ps1 includes separate 1x and 4x captures. Inspect fixed-camera stills, camera motion, glass coverage, thin chrome, cascade transitions and contact edges; compare frame times with the previous revision. No TAA or motion-vector history has been added. The original mesh shell issues may need asset repairs. GPU execution and DXC/MSVC validation remain pending.
