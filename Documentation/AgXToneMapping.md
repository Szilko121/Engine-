# AgX tone mapping — Phase 02

## Upstream and license

The exact original reference was retrieved from Google Filament v1.81.0:
https://github.com/google/filament/blob/v1.81.0/filament/src/ToneMapper.cpp
Git blob fce8beaec3b00400f1ed6c610482c97126737815.
The unmodified reference and Apache 2.0 license are stored in ThirdParty/AgX/.
AgX design by Troy Sobotka; Filament credits Blender/Eary Chow for the Rec.2020 transforms and Benjamin Wrensch for the minimal implementation. The source reference is not compiled into the engine.

## Implementation

The native HLSL port (shaders/AgXToneMap.hlsli, mirrored for the editor) uses explicit linear Rec.709-to-Rec.2020 conversion, AgX gamut inset, log2 exposure encoding, the Filament polynomial, optional looks, inverse outset, the 2.2 reference EOTF and conversion back to linear Rec.709. Local changes: bound the tiny non-monotonic polynomial toe and remove its black floor; clamp the SDR output gamut. This is a lightweight analytic approximation, not the full Blender/OCIO LUT implementation or HDR display output.

Exposure and white balance precede the display transform. The existing UNORM target receives exactly one sRGB encoding. Existing post effects and all HDR/PBR lighting remain in place. The existing 64-DWORD post root signature is preserved by packing the tone mode with the old scene style and decoding both in HLSL. Both single-sample and MSAA display shaders call the same transform.

Modes: 0 Legacy Filmic, 1 AgX Neutral (default), 2 AgX Punchy, 3 AgX Golden. Editor: Rendering > Tone Mapping; changes apply to Scene/Game views. The editor preference persists in editor_prefs.json; the CLI can override using --tonemap legacy|agx|punchy|golden. The separate material preview uses the neutral default; the native sandbox has its own combo. The packed game defaults to neutral; per-scene or per-camera persistence is not implemented.

## Verification

A double-precision CPU numerical check of the HLSL matrices and curve was executed during integration. Neutral gray ramp: 2000 samples, from 2^-20 to 2^20; monotonic at tolerance 1e-6, maximum RGB channel spread 9.61e-7. Finite and bounded values for three AgX looks over gray, red, green, blue and negative-channel inputs at the same 2000 exposures (30,000 RGB cases). Neutral linear output approximately 0.214430 for 0.18 gray, 0.582609 for 1 gray, 0.960916 for 100 gray. This was a CPU math check, not HLSL compilation or a GPU test.

ValidateFilament.ps1 verifies mirrored includes and captures the BMW scene in all four looks at 1920x1080 with 4x MSAA; also captures the PBR laboratory in AgX Neutral. Existing 1x/4x shadow/AA regressions and PBR benchmark remain. The PBR A/B benchmark explicitly holds tone mapping at AgX Neutral.

Pending on the target machine: Debug/Release build, DXC/GPU validation, screenshot comparison, camera/preview verification and GPU timing. No new GPU results are claimed. Tone mapping cannot replace GI, atmosphere or correct geometry.
