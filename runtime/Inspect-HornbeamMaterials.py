import unreal as ue
import traceback

def log(*parts):
    print("[HornbeamInspect] " + " ".join(str(p) for p in parts))

paths = [
    "/Game/Megascans/3D_Plants/EuropeanHornbeam/Materials/SimpleWind/MI_EuropeanHornbeam_TwoSided",
    "/Game/Megascans/3D_Plants/EuropeanHornbeam/Materials/SimpleWind/MI_EuropeanHornbeam_Tileable",
    "/Game/Megascans/3D_Plants/EuropeanHornbeam/Materials/SimpleWind/MI_EuropeanHornbeam_Trunk_01",
    "/Game/Megascans/3D_Plants/EuropeanHornbeam/Materials/SimpleWind/MI_EuropeanHornbeam_Decoration",
]
for path in paths:
    try:
        asset = ue.load_asset(path)
        log("ASSET", path, "=>", asset)
        if not asset:
            continue
        parent = asset.get_editor_property("parent")
        log("PARENT", parent, getattr(parent, "get_path_name", lambda: "")())
        for prop in ("blend_mode", "material_domain", "two_sided", "opacity_mask_clip_value", "dithered_lod_transition"):
            try:
                log("PROP", prop, asset.get_editor_property(prop))
            except Exception as e:
                log("PROP-UNAVAILABLE", prop, str(e).splitlines()[0])
        lib = ue.MaterialEditingLibrary
        for fn in ("get_texture_parameter_names", "get_scalar_parameter_names", "get_vector_parameter_names", "get_static_switch_parameter_names"):
            try:
                names = getattr(lib, fn)(asset)
                log("PARAMS", fn, [str(n) for n in names])
                for name in names:
                    try:
                        getter = fn.replace("get_", "get_material_instance_").replace("_names", "_value")
                        value = getattr(lib, getter)(asset, name)
                        log("PARAM", name, value)
                    except Exception:
                        pass
            except Exception as e:
                log("PARAM-UNAVAILABLE", fn, str(e).splitlines()[0])
        try:
            expressions = parent.get_editor_property("expressions")
            log("EXPRESSIONS", len(expressions))
            for expression in expressions:
                cls = expression.get_class().get_name()
                fields = []
                for prop in ("parameter_name", "texture", "sampler_type", "coordinate_index", "output_name", "const_a", "const_b", "const_c", "const_d"):
                    try:
                        val = expression.get_editor_property(prop)
                        if val is not None and str(val) != "None":
                            fields.append(prop + "=" + str(val))
                    except Exception:
                        pass
                log("EXPR", cls, expression.get_name(), ";".join(fields))
        except Exception as e:
            log("EXPR-UNAVAILABLE", str(e).splitlines()[0])
        try:
            for prop_name in ("BASE_COLOR", "OPACITY_MASK", "ROUGHNESS", "METALLIC", "NORMAL", "AMBIENT_OCCLUSION"):
                try:
                    material_prop = getattr(ue.MaterialProperty, prop_name)
                    result = lib.get_material_property_input_node(parent, material_prop)
                    log("OUTPUT", prop_name, result)
                except Exception as e:
                    log("OUTPUT-UNAVAILABLE", prop_name, str(e).splitlines()[0])
        except Exception:
            pass
    except Exception:
        log(traceback.format_exc())
