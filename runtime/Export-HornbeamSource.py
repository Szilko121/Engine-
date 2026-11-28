from pathlib import Path

import unreal


directory = Path(__file__).resolve().parent / "HornbeamSource"
directory.mkdir(exist_ok=True)
mesh = unreal.load_asset("/Game/Megascans/3D_Plants/EuropeanHornbeam/Geometry/SimpleWind/SM_EuropeanHornbeam_Field_01")
options = unreal.GLTFExportOptions()
options.set_editor_property("default_level_of_detail", 0)
options.set_editor_property("export_source_model", True)
options.set_editor_property("export_vertex_colors", True)
if not unreal.GLTFExporter.export_to_gltf(mesh, str(directory / "Hornbeam.gltf"), options, set()):
    raise RuntimeError("Could not export the Hornbeam source mesh")
