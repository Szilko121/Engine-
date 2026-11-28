"""Generate the editor-controlled PBR material in the content preparation project."""
import unreal

asset_path = "/Game/Materials/M_MyEngine"
if unreal.EditorAssetLibrary.does_asset_exist(asset_path):
    material = unreal.EditorAssetLibrary.load_asset(asset_path)
else:
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        "M_MyEngine", "/Game/Materials", unreal.Material, unreal.MaterialFactoryNew()
    )
    if not material:
        raise RuntimeError("Cannot create MyEngine material")
    editor = unreal.MaterialEditingLibrary
    for name, expression, output, pin, y in [
        ("BaseColor", unreal.MaterialExpressionVectorParameter, "RGB", unreal.MaterialProperty.MP_BASE_COLOR, 0),
        ("Roughness", unreal.MaterialExpressionScalarParameter, "", unreal.MaterialProperty.MP_ROUGHNESS, 160),
        ("Metallic", unreal.MaterialExpressionScalarParameter, "", unreal.MaterialProperty.MP_METALLIC, 320),
    ]:
        node = editor.create_material_expression(material, expression, -300, y)
        node.set_editor_property("parameter_name", name)
        if not editor.connect_material_property(node, output, pin):
            raise RuntimeError(f"Cannot connect {name}")
    editor.recompile_material(material)
if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
    raise RuntimeError("Cannot save MyEngine material")
unreal.log("MYENGINE_MATERIAL_SAVED")
