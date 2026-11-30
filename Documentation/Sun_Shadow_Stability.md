# Sun shadow stability
The 8x MSAA report implicates directional shadows, which use a separate single-sample depth texture. MSAA alone cannot fix their temporal instability.
- Replace sparse blocker-driven PCF radius with deterministic 5x5 tent PCF.
- Use triangle-plane analytical receiver depth correction with a grazing-angle bound, not camera derivatives or bump-mapped normals.
- Snap light-space depth as well as XY; use matching 8% guard bands in CPU and shader; bound raster slope bias.
- Sun shadow disable now bypasses CSM shading. Keep CSM enabled by default; the experimental FORCE_OPAQUE DXR sun contact pass is independently opt-in, because it can self-occlude and shadow masked leaf holes. GI, direct CSM shadows and other DXR paths are not removed.
- Validate 1/2/4/8x, DDGI off/on, sun shadows off and contact pass separately. Run tools/ValidateSunShadows.ps1. Captures are separate runs, not a continuous sequence or proof of flicker elimination. No Windows, DXC or GPU run performed here. Fixed PCF trades adaptive sun penumbra for stability.
