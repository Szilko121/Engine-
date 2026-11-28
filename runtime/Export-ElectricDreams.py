from pathlib import Path
import unreal as ue

output = Path(__file__).resolve().parent.parent / "Projects" / "My Project" / "Assets" / "ElectricDreams"
assets = [
    "/Game/STF/Pack03-LandscapePro/Environment/Foliage/Pines/pine05/SM_pine05",
    "/Game/Custom/RS_Assets/MossyRock_29/SM_GrassGroundPatch_01",
]

def export(asset, folder, extension, exporter):
    folder.mkdir(parents=True, exist_ok=True)
    task = ue.AssetExportTask()
    task.object = asset
    task.filename = str(folder / (asset.get_name() + extension))
    task.exporter = exporter
    task.automated = True
    task.prompt = False
    task.replace_identical = False
    if Path(task.filename).exists():
        return
    if not ue.Exporter.run_asset_export_task(task):
        raise RuntimeError("Export failed: " + asset.get_path_name())

for path in reversed(assets):
    mesh = ue.load_asset(path)
    if not isinstance(mesh, ue.StaticMesh):
        raise RuntimeError("Expected a static mesh: " + path)
    folder = output / mesh.get_name()
    export(mesh, folder, ".obj", ue.StaticMeshExporterOBJ())
    registry = ue.AssetRegistryHelpers.get_asset_registry()
    options = ue.AssetRegistryDependencyOptions()
    pending = [path]
    visited = set()
    while pending:
        dependency = str(pending.pop())
        if dependency in visited or not dependency.startswith("/Game/"):
            continue
        visited.add(dependency)
        obj = ue.load_asset(dependency)
        if isinstance(obj, ue.Texture2D):
            name = obj.get_name().lower()
            if not any(part in name for part in ("pivot", "extent", "xvector", "position")):
                export(obj, folder / "Textures", ".png", ue.TextureExporterPNG())
        elif isinstance(obj, (ue.MaterialInterface, ue.MaterialFunctionInterface, ue.StaticMesh)):
            pending.extend(registry.get_dependencies(dependency, options) or [])