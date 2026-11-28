from pathlib import Path
import unreal as ue

folder = Path(__file__).resolve().parent / "UnrealPbrExport"
folder.mkdir(exist_ok=True)
paths = [
    "/Game/STF/Pack03-LandscapePro/Environment/Foliage/Pines/pine05/SM_pine05",
    "/Game/Custom/RS_Assets/MossyRock_29/SM_GrassGroundPatch_01",
]
options = ue.GLTFExportOptions()
for path in paths:
    mesh = ue.load_asset(path)
    if not mesh:
        raise RuntimeError("Missing mesh: " + path)
    output = str(folder / (mesh.get_name() + ".gltf"))
    if not ue.GLTFExporter.export_to_gltf(mesh, output, options, set()):
        raise RuntimeError("glTF export failed: " + path)
