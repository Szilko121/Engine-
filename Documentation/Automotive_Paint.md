# Automotive paint correction
The supplied BMW Daylight screenshots show broad flat reflection bands, overly dark painted sides, and weak varnish highlights. The source stock Slot-1 material was 0.58 metallic, 0.18 roughness, 0.16 coat roughness; project material resolution could bypass the native loader's dielectric defaults. The stock and two showcase paints now use solid pigment, metallic 0, roughness .34, coat 1 and coat roughness .065, keeping existing RGB. Artist overrides remain editable.
- Meshpack section semantics are retained independently of the chosen material's name. Paint receives a distinct shader tag even after replacement in the Inspector.
- Separate neutral IOR 1.5 coat with correlated GGX visibility, finite light radius, and two-interface base energy transmission. Object-space orange peel has analytic gradients and footprint fade. No random frame seed.
- Cubemap bilinear taps cross face boundaries instead of clamping at the seam.
- The previous DXR local reflection is an albedo lookup, not hit lighting. Exclude it from automotive pigment; leave actual DXR shadow and DDGI ray tracing intact.
- Coat SSR now replaces its environment contribution using actual HDR hit radiance minus the matching environment sample, weighted by Fresnel, AO and hit confidence. No wholesale blend of the pigment/direct/diffuse color. Coat normal and roughness are encoded in existing geometry data; no new full-resolution render target. Post root uses 62/64 DWORDs; unused previous matrix removed. SSR still has screen-space coverage limits; misses retain the sky. It is not full ray-traced specular GI and post SSR is still after TAA. Approximate subtraction at silhouettes or during temporal history transitions remains possible.
- The original meshpack positions and indices are unchanged. Normalize paint-section normals, repair invalid normals from geometric face sums, and smooth only coincident UV-split normals within 15 degrees. Hard creases remain separate. Unit tests cover compatible duplicates and invalid normals. If faceting persists, inspect actual source topology; this is not subdivision.
- The near-mirror legacy varnish now samples the same rotated weather panorama as the visible sky. Rougher coats blend into the prefiltered cube. No duplicate environment fetch for automotive coats.
- Run tools/ValidateAutomotivePaint.ps1 for four 1080p captures (legacy/physical, full car/close-up). The close-up camera is a diagnostic estimate, not a reconstruction of the screenshot.
- Validate on Windows: run ValidateBMWSunsetReference.ps1, then open BMW Daylight and move from full-car view to door close-up; test 1x and 8x MSAA, GI/TAA on/off, material color changes, legacy and physical sky. No Windows, DXC or GPU execution in this edit environment. No claim of photorealistic match before actual screenshots.
## Photo-look pass

The sunset reference and showcase use fixed, editable ISO 100, f/8, 1/125 s
camera settings. Exposure compensation is -0.24 EV in the sunset reference
and +0.22 EV in the showcase, not a filter baked into a texture. Neutral AgX
remains available as the display transform. The display bloom threshold
follows exposed luminance with a soft knee; extreme highlights are bounded
in the halo, not in the source. The optional cinematic vignette, color
fringing and grain are reduced.

The active native HDR screen-space ray now tests the refined point against
the hit surface, rejects depth discontinuities and averages rough hits
using world-space surface distance and normal alignment. Clear coat uses
the real visible HDR hit instead of the corresponding environment term:
direct lighting, base pigment and diffuse GI remain in the result. The
screen-space limitations still apply: off-screen hits, disocclusion and
transparent surfaces can fall back to the environment.

The paint keeps separate solid pigments and dielectric top coats. The BMW
tread and sidewall use their existing separate atlas layers again in the
editor material presets; they do not share the same roughness. The bare
wheel alloy has its own satin metallic response instead of the black plastic
or clear-lacquer settings.
