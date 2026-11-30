# Corpus-based lighting and water, phase 1

Source basis: user-provided Engine_Code_Training.zip, manifest generated 2026-11-25, 154894 JSONL records. Reference only: Epic source is not redistributed by this change. Independently implement rendering principles, retaining the existing Filament and NVIDIA SDK integrations.

Relevant corpus paths:
- Shaders/Private/BRDF.ush: rough diffuse and microfacet energy behavior.
- Shaders/Private/ReflectionEnvironmentShared.ush: roughness-filtered environment lighting.
- Shaders/Private/SingleLayerWaterShading.ush and Source/Runtime/Renderer/Private/SingleLayerWaterRendering.cpp: extinction, scattering, phase function, separation of reflection and underwater contribution.
- Shaders/Private/SkyAtmosphere.usf and SkyAtmosphereCommon.ush: consistent atmosphere and aerial perspective.
- Shaders/Private/Lumen/LumenScreenProbeGatherTemporal.usf and TemporalAA.usf: history validation reference for future temporal phase, not implemented here.

Implementation: bounded rough diffuse response, unified indirect energy split from preintegrated GGX, DDGI contribution blend without divide-by-near-zero albedo, fix double albedo in dielectric pane, finite HDR guard. Ocean uses the same atmosphere LUT as opaque surfaces, solar transmittance and finite source radius, Beer-Lambert and a single-scattering approximation, Fresnel energy partition, physical aerial perspective. Keep existing shoreline and stable CSM changes.

Limitations: underwater depth is a characteristic path approximation, no scene-color refraction or bathymetry, no full Lumen/TSR/temporal reconstruction. Existing local DXR reflection is still an approximate color hit. No actual Windows or GPU execution in this session. ValidateFilament.ps1 adds day/sunset/night captures; ValidateSunShadows.ps1 checks 8x and GI A/B.

## Shared directional shadow pass
Ocean now consumes the same CSM depth texture, comparison sampler, cascade matrices and fixed receiver-plane PCF function as opaque geometry. Water uses the geometric wave normal before capillary perturbation for shadow lookup. The common SunShadow.hlsli replaces duplicated shader logic; the sun-shadow toggle also controls the water direct solar contribution. This is reception of opaque caster shadows, not water caustics or volumetric shadowing.
