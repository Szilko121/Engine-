from pathlib import Path
import json
import unreal as ue

root = Path(__file__).resolve().parent / "HornbeamBaked"
root.mkdir(exist_ok=True)
mesh = ue.load_asset("/Game/Megascans/3D_Plants/EuropeanHornbeam/Geometry/SimpleWind/SM_EuropeanHornbeam_Field_01")
if not mesh or not ue.GLTFExporter.export_to_gltf(mesh, str(root/"Hornbeam.gltf"), ue.GLTFExportOptions(), set()):
    raise RuntimeError("Hornbeam export failed")

