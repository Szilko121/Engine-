# BMW 2002 - Sunset Reference

Visual target: the user-supplied side-profile reference (2026-11-30), with a warm low sun left of frame, cool partly cloudy sky, beige car paint, wet rough asphalt, clear windows, chrome, black tyres and no parking fixtures. This is a new editable scene, not a replacement of BMW Daylight or Palm Showcase.

## Implementation
- Reuse the existing multi-material BMW mesh; body paint override only, original glass/chrome/tyres retained.
- Plain 1500 m asphalt surface; remove stripes, poles and other background props from the copied scene.
- Sun elevation 9 degrees and authored yaw 75 degrees, near-white RGB, physically sized 0.5357 degree disc. The atmosphere produces the low-angle warm direct light; independent sky/IBL chroma is preserved.
- Side camera yaw -90, pitch -1.9, vertical FOV 30, position (6,0.83,-0.2). Matching camera object for Play mode. Values are initial estimates from the reference, not calibrated photography.
- Reference viewport profile: exposure -0.65, coverage .68, bloom .12, no headlight emission or motion blur. Existing editable sun and camera components retained. Select physical sky and AgX in the editor for the intended look.
- Improve cached volumetric sky: weather-cell distribution, edge erosion, 28 integration steps, five self-shadow samples, directional scattering and a broad approximate multiple-scattering term. Sky LUT 256x144 (was 192x108), with matching allocation and dispatch; diffuse and specular LUTs read the same sky. The cloud update is more expensive on sun/medium changes; profile on GPU. This is not a full-resolution temporal volumetric renderer.
- Run tools/ValidateBMWSunsetReference.ps1 to build, test and capture GI on/off at 1080p. Inspect actual image and compare composition, sky, car paint, shadow and wet ground. No Windows, shader compiler or GPU execution in this edit environment. The existing model is not guaranteed to match every detail of the reference car. No pixel-identical result claimed.

Open File > BMW Sunset Reference or Assets/Scenes/BMW 2002 - Sunset Reference.szscene. The other scenes remain unchanged.

## Full-resolution reference look (2026-12-01)
- `shaders/SunsetReference.hlsli`: per-pixel art-directed sky (cloud layout and colours matched to the 1672x941 reference), sun disc/glare, wet asphalt with water film, grain, cracks and sun glitter, and the matching reflection environment.
- Active only for the scene named `BMW 2002 - Sunset Reference` (shader mode `AtmosphereControls.x == 2`). It uses the atmosphere LUT path even if the editor sky checkbox is off, and its own display curve overrides the tone-mapping selection. Exposure stays at -0.65 EV.
- Visible sky, glossy paint/glass/chrome reflections and the diffuse/specular/GI LUTs are all built from the same function. Colours scale with the sun light intensity relative to 9.
- Sun 7.6 / 74.3 degrees, camera pitch -1.97 degrees, warmer body paint albedo.
- The cloud layout is authored for the reference view. It is a layered 2.5D sky, not a volumetric simulation: clouds do not move or show parallax, and outside the front view a generic field is used.
- Checked outside Windows only: DXC SPIR-V compilation (with stand-ins for the RTXGI and generated lighting headers missing from the export) and a software-GPU preview of the sky and ground functions. No C++ build, D3D12 run or in-engine capture. Run `tools/ValidateBMWSunsetReference.ps1` and compare.
