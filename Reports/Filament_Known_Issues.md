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
