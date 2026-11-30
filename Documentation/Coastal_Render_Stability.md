# Coastal water and render stability fixes

The supplied BMW Palm Showcase video shows water intermittently above the parking surface. The old sea level (-0.34 m) plus 2.33 m summed Gerstner amplitudes and vertex FBM allowed flooding. The coastal preset now uses -1.15 m, 25% swell amplitude, a seaward half-plane and a smooth shore fade. Even the full unfiltered crest is below the parking surface. The GTA open-ocean preset retains the original swell and a -3 m sea level.

Ocean now writes all five surface MRTs, including its own device depth and invalid (zero) motion, so post-processing cannot mistake submerged opaque geometry for visible water. Pixel ripples are world-space and footprint filtered, sub-grid vertex noise is removed, roughness accounts for normal variance, the duplicated solar glint is removed, and foam depends on wave compression rather than uniform noise. The optical depth remains an approximation: this is not screen-space refraction, a bathymetry solver, or FFT ocean.

DDGI history changes are tracked per view instead of resetting every view when the previous camera differed. The first update is unaccumulated, subsequent updates use hysteresis; probe feedback outside the valid volume fades out. Surface root SRVs are explicitly restored after the SDK pass. Wet asphalt detail and local reflection cone are footprint filtered. Palm preview motion blur is disabled until temporal reconstruction is validated.

Validation required on Windows: run ValidateDDGI.ps1, capture BMW at 1x and 4x MSAA, observe several seconds from fixed and moving cameras, compare GI on/off, check the seawall and car never flood. Test GTA ocean independently. No Windows, DXC or GPU execution in this source-editing session. This change does not add TAA or guarantee all possible shimmer is eliminated.

## Coastal regression gate

Run `powershell -ExecutionPolicy Bypass -File tools/ValidateDDGI.ps1 -CoastalOnly` for BMW on/off at 1x and 4x MSAA, after 12 and 60 frames. These are capture and DX12-error checks, not a continuous flicker metric. Compare the same camera visually and reproduce the original moving-camera video after the checks. The general Filament validation also checks the Ocean shader mirror hash.
