# Reflection Room Reference

Open **File > Reflection Room Reference**. The first run of `setup.bat`
expands the two bundled model archives and prepares the twelve 4K material maps; for a direct CMake build run
`tools/PrepareReflectionRoom.ps1` once first.

The fixed camera is fitted to the visible reference frame; launch the
standalone at 1500x800. It is a reconstruction from a single view, not an
asset extraction or a verified pixel match. Models are Blender-generated
native MEM1 meshes: individual beveled boards and modular beveled wall
panels, recesses, column diffusers, frames and plinth. The 4K maps describe
wood color, roughness and micro-normal, without baked lighting or
reflections. Warm recesses and the cooler column use separate emissive
materials and real editable point lights. The existing screen-space
reflection path supplies the glossy reflection; it can miss off-screen
sources and is not full ray-traced specular.

`tools/BuildReflectionRoom.ps1` prepares assets, builds the editor, exports
the current demo scene via `--export-windows` and verifies the resulting
player and content vault exist. It then starts the player unless
`-NoLaunch` is set. Requires CMake, VS 2022 and the Windows SDK.
The directory printed as PLAYER contains the EXE, DXC DLLs and SzContent;
keep them together. Existing exports are not overwritten. The editor's
export now copies map dependencies inside project Assets without reaching
outside that tree.

Comparison: preserve framing/exposure; toggle the warm or cool light group
and check that its floor highlight changes. To remove an entire source,
toggle both the light entity and its emissive mesh. No Windows/DX12 viewer
or packaging execution was available when authoring this scene.

Material controls: select a dedicated material in Project > Assets > Reflection Reference.
Base color, normal strength, roughness floor/contrast, clear coat,
coat roughness and emission remain editable. Tint white on the two wood
materials means that their base-color textures supply the initial color.

## Materials pass 2

The new floor maps use longitudinal grain and a quieter independent normal and
roughness response. The entry and staggered cladding have separate dark
walnut and lighter oak material maps. Graphite panels have shallower offsets,
a fine matte grain and faint diagonal marks, all reconstructed from the visible
reference. The diffuser keeps a white core with a cooler light wash. V2 maps
have new filenames so old generated textures never shadow the revised assets.

## Compare with the original photo

**File > Open Reflection Room Reference Photo** opens the original 1501×800
JPEG in the system image viewer. The build script copies the same JPEG next
to the packaged EXE for side-by-side comparison. The photo is not loaded as a
material or used to produce lighting. The scene and its fixed camera are
unchanged; no palm has been added.

## Dynamic GI history

The native renderer now reduces the probe radiance history weight smoothly
when sun direction, color, intensity, or sky intensity changes between renders.
The probe grid, ray phase and accumulated confidence are no longer reset at
a fixed sun angle. Explicit resets, grid changes and screen-history rejection
remain intact. Compare a slow sun sweep through dusk at fixed exposure
before and after the change; the portable history test does not measure DXR
flicker or verify that the final scene matches the photo.

## Fluorescent column and photo exposure

The cool column groups the two emissive diffusers with their corresponding
light sources. Disable **Fluorescent column (emitters and lights)** to
compare the room with the whole source off. The oak's varnish can reflect
the visible HDR diffuser without blending out the lit wood, when using
physical atmosphere with the native reflection pass. This is screen-space
clear-coat replacement, not a planar probe or a baked reflection.
The fixed camera uses f/8, 1/125 s, ISO 100, -0.40 EV compensation and a
6000 K white balance; its framing and lens FOV are unchanged.

## If checkout or preparation runs out of disk space

The room does not require the 4K hornbeam or the other large demo LFS assets.
For a fresh, **unmodified** room clone whose first checkout failed, run this
from that clone's root in PowerShell. This reuses the already downloaded Git
objects rather than cloning again:

```powershell
$env:GIT_LFS_SKIP_SMUDGE = '1'
git restore --source=HEAD --staged --worktree -- .
git pull --ff-only
Remove-Item Env:GIT_LFS_SKIP_SMUDGE
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\BuildReflectionRoom.ps1
```

Check that each Git command succeeds before continuing. Do not use the restore
command in a checkout with uncommitted changes. Do not run `git lfs pull` for
a room-only trial. Without LFS assets, other demos such as the BMW or forest
may look incomplete.

The build script checks available space before model extraction, and does not
bake the separate GI Window Room textures unless `-IncludeGIWindowRoom` is set.
With all paths on one drive, leave at least 7 GiB free before a game export;
leave extra if using a full, hydrated checkout. The editor-only trial is
`-EditorOnly`. To direct large build intermediates and the export to a drive
with space, use e.g. `-BuildDirectory D:\SzEngineBuild -OutputDirectory D:\SzEngineExports`.
The source drive still needs space for generated scene files, and Windows
may also need free space on the system drive for temporary files.
