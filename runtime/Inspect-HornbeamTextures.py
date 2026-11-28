from pathlib import Path
import json
import unreal as ue

out = Path(r"C:\Users\cseke\Downloads\MyEngine\runtime\HornbeamTextureInspection.json")
materials = [
    "/Game/Megascans/3D_Plants/EuropeanHornbeam/Materials/SimpleWind/MI_EuropeanHornbeam_TwoSided",
    "/Game/Megascans/3D_Plants/EuropeanHornbeam/Materials/SimpleWind/MI_EuropeanHornbeam_Tileable",
    "/Game/Megascans/3D_Plants/EuropeanHornbeam/Materials/SimpleWind/MI_EuropeanHornbeam_Trunk_01",
    "/Game/Megascans/3D_Plants/EuropeanHornbeam/Materials/SimpleWind/MI_EuropeanHornbeam_Decoration",
]
result = {"materials": [], "png_exporter": []}
exporter = ue.TextureExporterPNG()
for name in dir(exporter):
    if not name.startswith("_"):
        result["png_exporter"].append(name)
for path in materials:
    material = ue.load_asset(path)
    if not material:
        continue
    slot = {"path": path, "parent": str(material.get_editor_property("parent")), "textures": []}
    for parameter in ue.MaterialEditingLibrary.get_texture_parameter_names(material):
        texture = ue.MaterialEditingLibrary.get_material_instance_texture_parameter_value(material, parameter)
        if not isinstance(texture, ue.Texture2D):
            continue
        data = {"parameter": str(parameter), "name": texture.get_name(), "path": texture.get_path_name()}
        for prop in ("size_x", "size_y", "max_texture_size", "lod_bias", "compression_settings", "srgb", "mip_gen_settings", "filter"):
            try:
                value = texture.get_editor_property(prop)
                data[prop] = str(value)
            except Exception as e:
                data[prop + "_error"] = str(e).splitlines()[0]
        slot["textures"].append(data)
    result["materials"].append(slot)
out.write_text(json.dumps(result, indent=2), encoding="utf-8")
ue.log("Hornbeam texture inspection saved to " + str(out))
