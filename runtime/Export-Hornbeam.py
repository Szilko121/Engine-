from pathlib import Path
import json
import unreal as ue

root = Path(__file__).resolve().parent / "HornbeamExport"
root.mkdir(exist_ok=True)
mesh = ue.load_asset("/Game/Megascans/3D_Plants/EuropeanHornbeam/Geometry/SimpleWind/SM_EuropeanHornbeam_Field_01")
if not mesh or not ue.GLTFExporter.export_to_gltf(mesh, str(root/"Hornbeam.gltf"), ue.GLTFExportOptions(), set()):
    raise RuntimeError("Hornbeam export failed")
slots = {}
for slot in mesh.get_editor_property("static_materials"):
    material = slot.get_editor_property("material_interface")
    if not isinstance(material, ue.MaterialInstanceConstant):
        continue
    maps = {}
    for parameter in ue.MaterialEditingLibrary.get_texture_parameter_names(material):
        texture = ue.MaterialEditingLibrary.get_material_instance_texture_parameter_value(material, parameter)
        if not isinstance(texture, ue.Texture2D) or "EuropeanHornbeam" not in texture.get_name():
            continue
        name = texture.get_name()+".png"
        maps[str(parameter)] = name
        if (root/name).exists():
            continue
        task = ue.AssetExportTask()
        task.object = texture
        task.filename = str(root/name)
        task.exporter = ue.TextureExporterPNG()
        task.automated = True
        task.prompt = False
        ue.Exporter.run_asset_export_task(task)
    slots[material.get_name()] = maps
(root/"slots.json").write_text(json.dumps(slots,indent=2), encoding="utf-8")
