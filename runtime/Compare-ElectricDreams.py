import unreal as ue
from pathlib import Path
import time

assets = [
    "/Game/STF/Pack03-LandscapePro/Environment/Foliage/Pines/pine05/SM_pine05",
    "/Game/Custom/RS_Assets/MossyRock_29/SM_GrassGroundPatch_01",
]
result = Path(__file__).resolve().parent / "ElectricDreams-Unreal.png"
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
levels = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
for existing in actors.get_all_level_actors():
    if isinstance(existing, ue.StaticMeshActor):
        existing.set_is_temporarily_hidden_in_editor(True)
for path in assets:
    mesh = ue.load_asset(path)
    if not mesh:
        raise RuntimeError(path)
    actors.spawn_actor_from_object(mesh, ue.Vector(0, 0, 0), transient=True)
sun = actors.spawn_actor_from_class(ue.DirectionalLight, ue.Vector(0,0,600), ue.Rotator(pitch=-45,yaw=-30,roll=0), transient=True)
sky = actors.spawn_actor_from_class(ue.SkyLight, ue.Vector(0,0,1000), transient=True)
sun.get_component_by_class(ue.DirectionalLightComponent).set_editor_property("atmosphere_sun_light", True)
actors.spawn_actor_from_class(ue.SkyAtmosphere, ue.Vector(), transient=True)
sky_component = sky.get_component_by_class(ue.SkyLightComponent)
sky_component.set_mobility(ue.ComponentMobility.MOVABLE)
sky_component.set_editor_property("real_time_capture", True)
actors.set_selected_level_actors([])
levels.set_level_viewport_camera_info(ue.Vector(-2600,0,720), ue.Rotator(pitch=0,yaw=0,roll=0))
world = levels.get_editor_world()
ue.SystemLibrary.execute_console_command(world, "r.EyeAdaptationQuality 0")
start = time.monotonic()
def capture(_):
    if time.monotonic()-start < 12:
        return
    ue.unregister_slate_post_tick_callback(handle)
    ue.AutomationLibrary.take_high_res_screenshot(1280, 720, str(result))
handle = ue.register_slate_post_tick_callback(capture)
