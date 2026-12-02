# SzEngine GI controls

Standalone DXR diffuse GI; the original camera property names and DX12DDGI class
are retained for compatibility. No RTXGI SDK is used by these passes.
Rendering > Global Illumination: intensity, probe spacing, temporal hysteresis,
classification, ray direction presets (64/128/256/512), reset and diagnostics.
Relocation is currently not implemented: probes use their actual grid positions.
Classification rejects probes with high backface fractions. Debug distance and
state modes remain approximate surface diagnostics, not visualization of all
probe visibility moments.

Run tools/ValidateGI.ps1 after closing the editor; -SkipBuild uses the existing
Release executable. The actual scene filename is RTXGI DDGI Color Bounce.szscene
for compatibility. --gi-on, --gi-off, --gi-rays and --gi-debug control captures.
The script checks pipeline initialization and GPU validation; inspect images for
color bleeding, shadows, black leaks and stability. See GI_Architecture_Phase1.md.
