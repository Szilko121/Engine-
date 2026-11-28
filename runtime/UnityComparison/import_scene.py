"""Build the comparison level from the Unity editor snapshot using Unreal Editor Python."""
import itertools
import json
import math
import os
from pathlib import Path
import unreal as u

source = Path(os.environ["MYENGINE_LIGHTING_EXPORT"])
scene = json.loads((source / "scene.json").read_text(encoding="utf-8-sig"))
root = "/Game/LightingSky"
tools = u.AssetToolsHelpers.get_asset_tools()
assets = u.EditorAssetLibrary
materials = u.MaterialEditingLibrary


def import_asset(path, directory, name, options=None):
    target = f"{root}/{directory}/{name}"
    if assets.does_asset_exist(target):
        return assets.load_asset(target)
    task = u.AssetImportTask()
    task.filename = str(path)
    task.destination_path = f"{root}/{directory}"
    task.destination_name = name
    task.automated = True
    task.save = True
    if options:
        task.options = options
    tools.import_asset_tasks([task])
    if not task.imported_object_paths:
        raise RuntimeError(f"Could not import {path}")
    return assets.load_asset(task.imported_object_paths[0])


options = u.FbxImportUI()
options.automated_import_should_detect_type = False
options.mesh_type_to_import = u.FBXImportType.FBXIT_STATIC_MESH
options.import_materials = False
options.import_textures = False
opts = options.static_mesh_import_data
opts.combine_meshes = True
opts.auto_generate_collision = False
opts.reorder_material_to_fbx_order = True
meshes = {p.stem: import_asset(p, "Meshes", p.stem, options) for p in sorted(source.glob("Mesh_*.fbx"))
          if b"PolygonVertexIndex" in p.read_bytes()}


def parameter(master, cls, name, x, y):
    node = materials.create_material_expression(master, cls, x, y)
    node.set_editor_property("parameter_name", name)
    return node


def master_material(mode):
    name = {"glass":"M_GlassUV","cutout":"M_CutoutUV","opaque":"M_OpaqueUV","paint":"M_AutomotivePaint"}[mode]
    path = f"{root}/Materials/{name}"
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    mat = tools.create_asset(name, root+"/Materials", u.Material, u.MaterialFactoryNew())
    if mode == "paint":
        mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_CLEAR_COAT)
    if mode == "glass":
        mat.set_editor_property("blend_mode", u.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property("translucency_lighting_mode", u.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    if mode == "cutout":
        mat.set_editor_property("blend_mode", u.BlendMode.BLEND_MASKED)
        mat.set_editor_property("two_sided", True)
    tint = parameter(mat, u.MaterialExpressionVectorParameter, "Tint", -700, 0)
    tex = parameter(mat, u.MaterialExpressionTextureSampleParameter2D, "Albedo", -700, 220)
    tex.texture = assets.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    uv = materials.create_material_expression(mat,u.MaterialExpressionTextureCoordinate,-1200,400)
    transform = parameter(mat,u.MaterialExpressionVectorParameter,"UVTransform",-1200,600)
    uv_result = uv
    for cls,channels in [(u.MaterialExpressionMultiply,(True,True,False,False)),(u.MaterialExpressionAdd,(False,False,True,True))]:
        mask = materials.create_material_expression(mat,u.MaterialExpressionComponentMask,-950,600)
        for key,val in zip("rgba",channels): mask.set_editor_property(key,val)
        materials.connect_material_expressions(transform,"RGBA",mask,"")
        op = materials.create_material_expression(mat,cls,-900,410)
        materials.connect_material_expressions(uv_result,"",op,"A")
        materials.connect_material_expressions(mask,"",op,"B")
        uv_result = op
    materials.connect_material_expressions(uv_result,"",tex,"UVs")
    mult = materials.create_material_expression(mat, u.MaterialExpressionMultiply, -360, 20)
    materials.connect_material_expressions(tint, "RGB", mult, "A")
    materials.connect_material_expressions(tex, "RGB", mult, "B")
    materials.connect_material_property(mult, "", u.MaterialProperty.MP_BASE_COLOR)
    for y, (n, pin) in enumerate([("Roughness", u.MaterialProperty.MP_ROUGHNESS), ("Metallic", u.MaterialProperty.MP_METALLIC)]):
        node = parameter(mat, u.MaterialExpressionScalarParameter, n, -330, 200+y*130)
        materials.connect_material_property(node, "", pin)
    emit = parameter(mat, u.MaterialExpressionVectorParameter, "Emission", -350, 520)
    materials.connect_material_property(emit, "RGB", u.MaterialProperty.MP_EMISSIVE_COLOR)
    if mode in ("glass","cutout"):
        opacity = materials.create_material_expression(mat,u.MaterialExpressionMultiply,-330,720)
        materials.connect_material_expressions(tint,"A",opacity,"A")
        materials.connect_material_expressions(tex,"A",opacity,"B")
        pin = u.MaterialProperty.MP_OPACITY if mode=="glass" else u.MaterialProperty.MP_OPACITY_MASK
        materials.connect_material_property(opacity,"",pin)
    materials.recompile_material(mat)
    assets.save_loaded_asset(mat)
    return mat


def color(c):
    return u.LinearColor(c["r"], c["g"], c["b"], c["a"])


parents = {mode:master_material(mode) for mode in ("opaque","glass","cutout","paint")}
surfaces = {}
textures = {}
for s in scene["materials"]:
    name = s["id"]
    path = f"{root}/Materials/{name}"
    mi = assets.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(
        name, root+"/Materials", u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew())
    mode = "cutout" if s["cutout"] else "glass" if s["color"]["a"] < 0.995 else "opaque"
    if mode == "opaque" and s["name"].startswith("body_paint_global"):
        mode = "paint"
    materials.set_material_instance_parent(mi, parents[mode])
    scale, offset = s["tiling"], s["offset"]
    materials.set_material_instance_vector_parameter_value(mi,"UVTransform",
        u.LinearColor(scale["x"],scale["y"],offset["x"],1-scale["y"]-offset["y"]))
    for key, field in [("Tint","color"), ("Emission","emission")]:
        materials.set_material_instance_vector_parameter_value(mi, key, color(s[field]))
    for key in ["Roughness", "Metallic"]:
        materials.set_material_instance_scalar_parameter_value(mi, key, s[key.lower()])
    filename = s["texture"]
    if filename:
        if filename not in textures:
            textures[filename] = import_asset(filename, "Textures", f"T_{len(textures):04d}")
        materials.set_material_instance_texture_parameter_value(mi, "Albedo", textures[filename])
    assets.save_loaded_asset(mi)
    surfaces[name] = mi


def vec(v):
    return [v[k] for k in "xyz"]


def world(v, scale=1):
    return u.Vector(v[2]*scale, v[0]*scale, v[1]*scale)


def cross(a,b):
    return [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]]


# Calibrate the FBX axis permutation against the original BMW body mesh's local AABB.
body = meshes[next(o["mesh"] for o in scene["objects"] if o["name"]=="body")]
bounds = body.get_bounds()
center = [bounds.origin.x,bounds.origin.y,bounds.origin.z]
extent = [bounds.box_extent.x,bounds.box_extent.y,bounds.box_extent.z]
unity_extent = [81.566656,207.70006,60.785604]
unity_center = [0,-5.1575303,61.351466]
order = min(itertools.permutations(range(3)), key=lambda p: sum(abs(extent[j]-unity_extent[p[j]]) for j in range(3)))
if max(abs(extent[j]-unity_extent[order[j]]) for j in range(3))>2:
    raise ValueError(f"Unexpected FBX mesh axes or units: {extent}")
sign = [1 if center[j]*unity_center[order[j]]>=0 else -1 for j in range(3)]
parity = (-1)**sum(order[a]>order[b] for a in range(3) for b in range(a+1,3))
unknown = order.index(0)
sign[unknown] = parity * math.prod(sign[j] for j in range(3) if j!=unknown)
u.log(f"MyEngine FBX axes {order} {sign}")

level_path = root+"/LightingSkyDemo"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
if assets.does_asset_exist(level_path):
    levels.load_level(level_path)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    for actor in actors.get_all_level_actors():
        if "MyEngineImport" in [str(tag) for tag in actor.tags]:
            actors.destroy_actor(actor)
else:
    levels.new_level(level_path, is_partitioned_world=False)
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
for o in scene["objects"]:
    if not o["active"] or o["mesh"] not in meshes:  # Clamp pivots have no polygons.
        continue
    forward, up = vec(o["forward"]), vec(o["up"])
    axes = [cross(up,forward),up,forward]
    basis = [world(axes[order[j]],sign[j]) for j in range(3)]
    rot = u.MathLibrary.make_rot_from_xz(basis[0],basis[2])
    actor = actors.spawn_actor_from_class(u.StaticMeshActor,world(vec(o["position"]),100),rot)
    actor.static_mesh_component.set_static_mesh(meshes[o["mesh"]])
    actor.tags = ["MyEngineImport"]
    actor.set_actor_label(o["name"])
    scale = vec(o["scale"])
    actor.set_actor_scale3d(u.Vector(*[scale[k] for k in order]))
    comp = actor.static_mesh_component
    for i, mat in enumerate(o["materials"]):
        if mat: comp.set_material(i,surfaces[mat])

for light in scene["lights"]:
    cls = {"Spot":u.SpotLight,"Point":u.PointLight,"Directional":u.DirectionalLight}.get(light["type"])
    if not cls: continue
    actor = actors.spawn_actor_from_class(cls,world(vec(light["position"]),100),world(vec(light["forward"])).rotator())
    actor.tags = ["MyEngineImport"]
    actor.set_actor_label(light["name"])
    c = actor.light_component
    c.set_mobility(u.ComponentMobility.MOVABLE)
    c.set_light_color(color(light["color"]))
    if light["type"]!="Directional":
        c.set_editor_property("intensity_units",u.LightUnits.LUMENS if light["unit"]=="Lumen" else u.LightUnits.CANDELAS)
        c.set_attenuation_radius(100*light["range"])
    if light["type"]=="Spot":
        c.set_outer_cone_angle(light["angle"]/2)
    c.set_intensity(light["intensity"])

# The Unity background is an HDRP cubemap. Render the same environment image
# on an Unreal sky mesh, allowing the movable Sky Light to capture it.
sky_tex = import_asset(source/"Panorama.exr", "Textures", "UnityPanorama")
sky_path = root+"/Materials/M_UnitySky"
if assets.does_asset_exist(sky_path):
    sky_mat = assets.load_asset(sky_path)
else:
    sky_mat = tools.create_asset("M_UnitySky", root+"/Materials", u.Material, u.MaterialFactoryNew())
    sky_mat.set_editor_property("two_sided", True)
    sky_mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
    sky_mat.set_editor_property("is_sky", True)
    direction = materials.create_material_expression(sky_mat, u.MaterialExpressionCameraVectorWS, -700, 0)
    uv = materials.create_material_expression(sky_mat, u.MaterialExpressionCustom, -500, 0)
    pin = u.CustomInput()
    pin.set_editor_property("input_name", "ToCamera")
    uv.set_editor_property("inputs", [pin])
    uv.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT2)
    uv.set_editor_property("code", "float3 d = normalize(-ToCamera); return float2(0.5 + atan2(d.y,d.x)/6.2831853, 0.5 - asin(clamp(d.z,-1,1))/3.14159265);")
    materials.connect_material_expressions(direction, "", uv, "ToCamera")
    tex = materials.create_material_expression(sky_mat, u.MaterialExpressionTextureSample, -200, 0)
    tex.texture = sky_tex
    tex.sampler_type = u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
    materials.connect_material_expressions(uv, "", tex, "UVs")
    brightness = materials.create_material_expression(sky_mat, u.MaterialExpressionMultiply, 0, 0)
    brightness.set_editor_property("const_b", 100.0)
    materials.connect_material_expressions(tex, "RGB", brightness, "A")
    materials.connect_material_property(brightness, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
    materials.recompile_material(sky_mat)
    assets.save_loaded_asset(sky_mat)
sky = actors.spawn_actor_from_class(u.StaticMeshActor, u.Vector(), u.Rotator())
sky.tags = ["MyEngineImport"]
sky.set_actor_label("Unity HDRI Sky")
sky.static_mesh_component.set_static_mesh(assets.load_asset("/Engine/BasicShapes/Sphere"))
sky.static_mesh_component.set_material(0,sky_mat)
sky.static_mesh_component.set_cast_shadow(False)
sky.static_mesh_component.set_editor_property("affect_distance_field_lighting", False)
sky.static_mesh_component.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
sky.set_actor_scale3d(u.Vector(6000,6000,6000))
exposure = actors.spawn_actor_from_class(u.PostProcessVolume, u.Vector(), u.Rotator())
exposure.tags = ["MyEngineImport"]
exposure.set_actor_label("Lighting Sky Demo daylight exposure")
exposure.set_editor_property("unbound", True)
settings = exposure.get_editor_property("settings")
# Meter the imported outdoor set consistently while orbiting the car.
for prop, value in [("auto_exposure_min_brightness",9.0),("auto_exposure_max_brightness",9.0),
                    ("auto_exposure_bias",0.0),("motion_blur_amount",0.0)]:
    settings.set_editor_property("override_"+prop,True)
    settings.set_editor_property(prop,value)
exposure.set_editor_property("settings",settings)
if not levels.save_current_level(): raise RuntimeError("Comparison map save failed")
assets.save_directory(root)
u.log(f"MYENGINE_IMPORTED {len(scene['objects'])} renderers, {len(meshes)} meshes, {len(surfaces)} materials, {len(scene['lights'])} lights")
