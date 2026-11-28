# SzEngine Next

DirectX 12 editor and 3D renderer.

On Windows, run `setup.bat` to build and launch the integrated Desktop editor.
Its executable is `build/vs2022/bin/Release/SzEngine Next.exe`.
Use **File → BMW Daylight Demo** to open the native-rendered BMW.
The root CMake build still supplies the standalone renderer and the command-line
examples documented below.

## Lighting and materials

- Linear-space metallic/roughness shading with GGX highlights, atmospheric sky lighting, roughness-dependent environment reflections, and a shared filmic SDR curve for the sky and geometry.
- An editable directional light with color, intensity, pitch and yaw.
- Three texel-snapped 2048×2048 cascades with receiver-plane PCF, plus a depth/normal-based contact occlusion pass.
- Linear FP16 scene color with MSAA resolve, followed by exposure, filmic tone mapping and sRGB output.
- Material and geometry controls in the Inspector. The Demo scene shows glossy ceramic, satin copper and matte stone.

## Features

- DX12 renderer + depth buffer
- ImGui editor (Hierarchy, Inspector, Scene, Project)
- New Scene templates (Empty / Basic / Demo / Time of Day)
- Built-in cube and smooth sphere meshes with real-time shadows
- Scene camera with fly, orbit, pan, zoom and orthographic views
- Native first-person Play mode with walking, sprinting, jumping and collision

## Build

On Windows, install Visual Studio 2022 with the Desktop development with C++
workload and a Windows SDK. Make CMake and Git available on your PATH. The first
build downloads GLFW, GLM, and Dear ImGui.

```bat
setup.bat
```

MyEngine opens scenes in its own DX12 viewport. Play spawns the native first-person
character in the current scene. Use WASD and the mouse to move and look, Space
to jump, Shift to sprint, and Esc or F8 to return to the editor camera. Launch
`SzEngine Next.exe --native-time-of-day --play` to play that scene directly.

The native Time of Day scene imports the original Unreal ground
and material showcase meshes, and uses the source light transform and player
start. Open it from the Project panel or with `--native-time-of-day`. Lighting,
sky and reflections use MyEngine's DX12 pipeline. The original material graphs,
world-space label and volumetric clouds are not imported.

## BMW sunset demo

Open **Project → Scenes → BMW 2002 - Sunset** or run
`SzEngine Next.exe --bmw-sunset`. The scene uses the BMW geometry from the Unity
Lighting Sky snapshot and asphalt albedo, normal and roughness maps from the
Unity project. The parking lot starts dry. Wetness blends in darker albedo
and lowers roughness in patches.
**Project → Materials** lists shared assets with color previews and a search
filter. Create or select a material to edit it in **Inspector**, then use
**Save Material** to write its settings under `assets/Materials`. Assign a
material under **Mesh Renderer**, or drag it from Project onto a material slot
or a compatible object in the Hierarchy. BMW instances support per-slot
overrides. Edit **Wet Asphalt** to change the parking lot material and select
**Sun** to adjust the directional light. The BMW model is also available
under **Project → Models**.

**BMW 2002 - Daylight Reference** is a second BMW scene with blue daytime sky,
parking lights, a concrete perimeter and localized wet patches. The HDR
panorama from the Unity project supplies the visible clouds, roughness-filtered
environment reflections and cosine-convolved diffuse irradiance. The **View**
menu can switch to the adjustable 3D procedural clouds. The puddles ray-march
the visible depth buffer for nearby geometry
and retain the analytic sky reflection when a ray misses. Open the template
with `--bmw-daylight` or the saved version with `--bmw-daylight-saved`.

**View** exposes the exposure, MSAA level, window dimensions, and graphics
profile. In the BMW scene it also exposes cloud coverage, time presets and
headlights. **File → Save BMW Scene** stores the camera, scene objects, material
references and lighting settings in `assets/Scenes/BMW 2002.scene`. Reopen it
with **File → Open Saved BMW Scene** or `SzEngine Next.exe --bmw-saved`.

The main scene, sky, shadow and postprocessing shaders compile with DXC using
Shader Model 6.0. The build copies the matching SDK DLLs next to the executable.
Set the CMake cache variable `MYENGINE_DXC_BIN` when the SDK is installed in a
custom location. Set `MYENGINE_DX12_VALIDATION=1` to request the Debug Layer in
a Release test run. `MYENGINE_MSAA=1` or `2` selects the initial sample count for
validation.

`SzEngine Next.exe --bmw-sunset --benchmark high` measures the BMW scene at 1920×1080
with GPU timestamps. The other profiles are `performance` and `ultra`. Each
profile changes PCF taps, screen-space contact occlusion samples and cloud
march steps. The FPS measurement includes DXGI presentation.

### Rendering audit — 2026-11-23

| Area | Verified behavior | Remaining work |
| --- | --- | --- |
| DX12 and synchronization | Fence values increase monotonically. The FP16 color, MSAA resolve, and geometry resources transition before the post pass. Both 1× and multisampled paths were captured with the Debug Layer. | Per-pass GPU timings, resource pooling, async compute and PSO caching. |
| Shading and assets | DXC SM6.0 for the main renderer, GGX/Smith/Schlick metallic-roughness lighting, layered clear coat, shared material files, albedo plus selected normal and roughness maps. | Full PBR texture import, physically based glass transmission, photometric light calibration and prefiltered IBL with a BRDF LUT. |
| Shadows and indirect light | Three 2048² cascades with texel snapping, overlap blending and PCF. Screen-space depth/normal contact AO. | Scene-dependent indirect bounce, SSGI/DDGI/DXR and denoising. |
| Sky and reflections | Atmospheric scattering and an analytic sun disk. Volumetric cloud layer with coverage, wind, and profile-dependent steps. Roughness-aware analytic environment reflections. | Atmosphere LUTs, multi-scattering, turbidity controls, probes, SSR, DXR and temporal cloud reprojection. |
| Display | FP16 HDR scene color, manual exposure, filmic tone mapping, SDR sRGB output and 1×/2×/4× sampling modes. | Histogram exposure, white balance, motion vectors, TAA and temporal history rejection. |
| BMW demo | Save/reopen, five time presets, switchable headlight emission and light cones, dry/wet asphalt, and tire contact aligned to the floor. | Full-resolution PBR material maps, finer cloud structure and stronger reflection fidelity. |

RTX 5090 measurement at 1920×1080, 4× MSAA, 120 GPU samples per row:

| Profile | Submitted FPS | Average GPU time |
| --- | ---: | ---: |
| Performance | 180.0 | 2.46 ms |
| High | 180.0 | 2.67 ms |
| Ultra | 180.0 | 2.94 ms |

Presented throughput was near 180 FPS for all three runs. The GPU timestamp
interval shows the differences between profiles independently of presentation.
The five BMW lighting presets and the existing Time of Day scene rendered
with zero Debug Layer errors in the captured frames.

## Lumen compute experiment

The full Unreal Engine 5.8.4 shader tree is in
`external/UnrealEngine/Engine/Shaders`. The native build reads its GGX
shading, sky irradiance and atmosphere routines from this shader tree.

Run the Lumen compute test against that copy:

```powershell
& ".\build\bin\Release\SzEngine Next.exe" --lumen-clear-test
```

Append an Unreal source root to test a different copy of the shaders.

MyEngine loads the original `ClearTracesCS` and `EncodeProbeRayDistance` bodies
from the local source and supplies their DirectX 12 bindings. The test dispatches
the shader against two prefilled 16×16 textures and checks the GPU readback of
both textures. It runs inside SzEngine Next.exe without launching Unreal Editor.
This validates the trace-buffer initialization stage. Scene tracing, indirect
lighting and reflections still require additional renderer passes and inputs.

## Controls

| Input | Action |
|-------|--------|
| RMB + Mouse | Look in perspective mode |
| RMB + WASD / Q E | Fly in perspective mode |
| Shift / Mouse wheel while flying | Move faster / adjust fly speed |
| Alt + LMB drag | Orbit around the camera pivot |
| MMB drag | Pan |
| Mouse wheel / Alt + RMB drag | Zoom |
| F over the Scene panel | Frame the selected object |
| Scene toolbar | Toggle projection or align to a preset view |
| Play / Esc / F8 | Enter or exit first-person Play |
| WASD, mouse, Space, Shift | Move, look, jump and sprint in Play |

## Next

- Cascaded shadow maps
- PBR materials
- SSAO / simple GI

## AgricultureTerrainDemo

In the integrated editor, open the My Project project and double-click
`Assets/Scenes/AgricultureTerrainDemo.szscene`. Select **Field** in the
Hierarchy to edit its Agricultural Terrain component. Play starts a walk-behind
three-body test plow at the boundary between stubble and turned soil. Use WASD
to drive, the mouse to look, and P to raise or lower the implement. Stop Play
to transfer changed soil samples into the editor scene. Save the scene to keep
them. The transfer is one undoable edit per field.

**Agricultural Terrain** covers 256 × 256 metres in 16-metre tiles. The origin
is the minimum X/Z corner. Use translation and leave rotation and scale at their
defaults for player and implement contact. The base profile is deterministic.
The initial 38.4-metre strip and later tool passes use the same surface.
The native DX12 viewport renders the soil, stalks, straw fragments, stones and
clods with the scene's lighting and shadow passes. The Inspector exposes
moisture, stubble density, height limits, loose straw amount, clod density and
initial plow depth.

**AgriculturalPlowComponent** belongs on the playable camera with a
CharacterController. Depth is in metres and ranges from 0.10 to 0.40.
Width is the lateral working width of one body. The enabled, lowered tool
sweeps three adjacent strips according to actual player travel. Wheel loads
compact the outer tracks. The CPU heightfield supplies player ground height
by interpolating the same triangles used by the finest terrain mesh.

**Scene brushes.** Select Field, choose a brush in the Scene toolbar, set
its radius and click the terrain to stamp. Stubble and Plow change the
surface. Moisture paints local water content, Soil state changes the stored
classification, Direction reorients plowed ridges, and Reset restores the
generated sample. Use the editor's Undo and Redo commands for individual
stamps. The versioned soilChunks section of the .szscene stores only changed
samples grouped by tile, including height offset, direction, moisture override,
state, compaction, rut depth and residue.

**Implementation and validation status.** Both Release CMake builds and the
25 editor unit tests passed on Windows. Agricultural tests cover a sweep across
tile boundaries, scene serialization, wheel compaction, moisture response,
plowing over wheel tracks and zero travel. The editor opened the demo in Play
on an RTX 5090 and captured it with GPU validation enabled (zero DX12 validation
errors in the capture run). Interactive brush gestures, prolonged GPU memory
use, AMD hardware, LOD transitions during travel and 1080p frame rate still
need dedicated validation.

This implementation builds changed tile meshes on the CPU and uploads them
to DX12. Production work remaining includes compute deformation, instanced
wind-animated vegetation, indirect submission, asynchronous world streaming,
smooth LOD transitions, complete 4K soil material sets and their import UI,
particle effects, implement force feedback, advanced Inspector/debug settings
and measured quality profiles. Soil classes are stored individually, while
several currently share the same shading. Wheel resistance, slip, dust and
adhesion estimates are available to code; vehicle dynamics and particles
still need to consume them.

### Farming realism update (2026-11-24)

The default field material now uses the image-derived LoamRuntime atlas (2048 x
2048; two 1024 x 1024 periodic layers). The **High resolution soil textures (4K
atlas)** checkbox on Agricultural Terrain selects the 4096 x 4096 atlas (two
2048 x 2048 layers). The original generated 4096 x 4096 soil image is retained in
SourceTextures. Albedo is partially de-lit; normal, roughness, AO and 16-bit height
are image-derived approximations, not measured PBR scans. Height is provided as
an asset; physical terrain elevation is still calculated by the CPU heightfield.

Changes: asymmetric mouldboard furrow profile, rolled shoulder, tapered ends,
residue-weighted edge mixing, world-stable vegetation and clod placement,
reduced distant geometry, shared height samples for normals, stitched LOD tile
edges, atlas-local periodic mip sampling, single-layer sampling away from
transition zones, corrected roughness-channel mask in material upload, and
out-of-field contact rejection. Geometry still uses CPU patch rebuilds and
DX12 buffer uploads, not GPU compute/indirect rendering.

Validation on Linux: portable Release build and 29 unit tests passed, including
new asymmetric furrow/bounds and texture-quality serialization tests. The
Windows editor, DX12 shader compilation, visual quality, AMD/NVIDIA performance
and interactive frame pacing could not be tested here. No FPS result is claimed.
The source/asset bundle still requires the original engine's dependencies and
shared assets, as noted in FARMING-UTMUTATO.txt.
