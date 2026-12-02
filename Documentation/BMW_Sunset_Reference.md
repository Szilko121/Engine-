# BMW 2002 - Sunset Reference

Visual target: the user-supplied side-profile reference (2026-11-30), with a warm low sun left of frame, cool partly cloudy sky, beige car paint, wet rough asphalt, clear windows, chrome, black tyres and no parking fixtures. This is a new editable scene, not a replacement of BMW Daylight or Palm Showcase.

## Implementation
- Reuse the existing multi-material BMW mesh; body paint override only, original glass/chrome/tyres retained.
- Plain 1500 m asphalt surface; remove stripes, poles and other background props from the copied scene.
- Sun elevation 9 degrees and authored yaw 75 degrees, near-white RGB, physically sized 0.5357 degree disc. The atmosphere produces the low-angle warm direct light; independent sky/IBL chroma is preserved.
- Side camera yaw -90, pitch -1.97, vertical FOV 30, position (6.75,0.65,-0.2). Matching camera object for Play mode. The BMW parent has a 1.10 vertical scale to bring its silhouette closer to the supplied image.
- Reference viewport profile: exposure -0.65, coverage .68, bloom .12, no headlight emission or motion blur. Existing editable sun and camera components retained. Select physical sky and AgX in the editor for the intended look.
- The reference sky and wet-surface reflections use one shared animation clock. Procedural clouds are static by default; enable **Atmosphere > Animate procedural clouds** to make them drift over the world-anchored layout. The visible sun follows the directional light. The sun disc, glare and direct light use cloud transmission, while the expensive diffuse/specular/GI cloud convolution keeps a fixed cloud phase to avoid periodic lighting pops. Camera-stationary TAA accumulates the animated sky with a short history.
- Run tools/ValidateBMWSunsetReference.ps1 to build, test and capture GI on/off at 1080p. The script checks that the two shader source trees match before launching the DX12 renderer. Inspect the captured images against the supplied reference. The existing model is not identical to the car in the reference image; a pixel-identical result is not claimed.

Open File > BMW Sunset Reference or Assets/Scenes/BMW 2002 - Sunset Reference.szscene. The other scenes remain unchanged.

## Full-resolution reference look (2026-12-01)
- `shaders/SunsetReference.hlsli`: per-pixel art-directed sky (cloud layout and colours matched to the 1672x941 reference), sun disc/glare, wet asphalt with water film, grain, cracks and sun glitter, and the matching reflection environment.
- Active only for the scene named `BMW 2002 - Sunset Reference` (shader mode `AtmosphereControls.x == 2`). It uses the atmosphere LUT path even if the editor sky checkbox is off, and its own display curve overrides the tone-mapping selection. Exposure stays at -0.65 EV.
- Visible sky, glossy paint/glass/chrome reflections and the diffuse/specular/GI LUTs are all built from the same function. Colours scale with the sun light intensity relative to 9.
- Sun 7.6 / 74.3 degrees, camera pitch -1.97 degrees, warmer body paint albedo.
- The cloud layout is authored for the reference view. It is a layered 2.5D sky, not a volumetric simulation, so it has no depth parallax. When enabled, it drifts at 2 reference pixels per second. The Sun object's rotation controls the sun in the interactive editor by default. The Atmosphere menu can explicitly enable a 12-minute day cycle; the animation covers daylight, sunset, night and sunrise. Automated reference captures keep the saved sun angle unless `--animate-sun` is passed. The visible sky bypasses TAA history because moving clouds have no motion vectors.
- `--render-time-offset <seconds>` selects a repeatable cloud-animation time for fixed-camera comparisons.
- The solar disc, glare and ray angles use angular distance on the sky sphere. The projected reference cloud coordinates are no longer used for the disc's radius, so raising the Sun cannot stretch it.
- Verified on Windows with a Release C++ build, the SzTests suite, and 1920x1080 DX12 captures with GI on and off, 8x MSAA, TAA and GPU validation. The renderer reported zero DX12 validation errors. The frame is closer in composition and colour, but the source car model, cloud shapes and reflection detail still differ from the supplied image.
