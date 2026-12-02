#!/usr/bin/env python3
"""Import image-based PBR assets into a SzEngine project's Assets/Materials."""
import argparse
import json
import re
import shutil
import sys
import tempfile
import unicodedata
from pathlib import Path
from PIL import Image, ImageOps

EXTS = {".png", ".jpg", ".jpeg", ".tif", ".tiff", ".webp", ".bmp", ".tga"}
ALIASES = {
    "albedo": ("basecolor", "basecolour", "albedo", "diffuse", "color", "colour", "col"),
    "normal": ("normal", "normalgl", "normaldx", "nrm", "nor", "nordx", "norgl"),
    "roughness": ("roughness", "rough"),
    "smoothness": ("smoothness", "glossiness", "gloss"),
    "metallic": ("metallic", "metalness", "metal"),
    "occlusion": ("ambientocclusion", "occlusion", "ao"),
}
OUT_NAMES = {k: k + ".png" for k in ("albedo", "normal", "roughness", "metallic", "occlusion")}
LAYOUTS = {
    "orm": {"occlusion": ("R", False), "roughness": ("G", False), "metallic": ("B", False)},
    "unity-hdrp": {"metallic": ("R", False), "occlusion": ("G", False), "roughness": ("A", True)},
    "unity-metallic-gloss": {"metallic": ("R", False), "roughness": ("A", True)},
}


def safe_name(name):
    name = unicodedata.normalize("NFKC", name).strip()
    if not name or len(name.encode("utf-8")) > 100 or any(c in name for c in '<>:"/\\|?*'):
        raise ValueError("Invalid material name")
    if name[-1] in ". " or any(ord(c) < 32 for c in name) or re.match(
        r"^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$)", name, re.I
    ):
        raise ValueError("Invalid Windows material name")
    return name


def discover(folder):
    found = {kind: [] for kind in ALIASES}
    for path in sorted(folder.iterdir()):
        if not path.is_file() or path.suffix.casefold() not in EXTS:
            continue
        tokens = [x for x in re.findall(r"[a-z0-9]+", path.stem.casefold())
                  if not re.fullmatch(r"(?:[1248]k|16bit|8bit)", x)]
        if not tokens:
            continue
        # The map kind must be a suffix; avoid matching asset names like Metal_Stone.
        for kind, aliases in ALIASES.items():
            if any("".join(tokens[-n:]) in aliases for n in range(1, min(3, len(tokens)) + 1)):
                found[kind].append(path)
    return found


def select_map(kind, override, found):
    if override is not None:
        return override
    if len(found[kind]) > 1:
        raise ValueError(f"Multiple {kind} maps: {[str(p) for p in found[kind]]}. Use --{kind}.")
    return found[kind][0] if found[kind] else None


def source_pixels(path, max_size):
    if path.suffix.casefold() not in EXTS:
        raise ValueError(f"Unsupported image extension: {path}")
    with Image.open(path) as im:
        if im.width > 8192 or im.height > 8192:
            raise ValueError(f"Source exceeds the supported 8192-pixel edge: {path}")
        if getattr(im, "n_frames", 1) != 1:
            raise ValueError(f"Animated/multi-page files are unsupported: {path}")
        if im.mode in {"I", "F"} or im.mode.startswith("I;"):
            raise ValueError(f"Convert high precision images to 8-bit before importing: {path}")
        alpha = "A" in im.getbands() or "transparency" in im.info
        src = im.convert("RGBA" if alpha else "RGB")
        if max(src.size) > max_size:
            src.thumbnail((max_size, max_size), Image.Resampling.BOX)
        return src


def infer_normal(path):
    if re.search(r"(?:normal|nor|normalmap)[_ .-]?(?:dx|directx)(?:$|[_ .-])", path.stem, re.I):
        return "dx"
    return "gl"


def mat_payload(name, maps, opts):
    refs = " ".join(f'"{OUT_NAMES[k]}"' if k in maps else '""' for k in OUT_NAMES)
    # Runtime extracts each scalar map from red and repacks to ORM; choose
    # roughness channel G (2), and 0.5-centered unit contrast in the shader.
    return ("MYENGINE_MATERIAL_3\n"
            f'"{name}"\n'
            "1 1 1\n"
            f"{0.5 if 'roughness' in maps else opts.roughness_factor} {opts.metalness} 1\n"
            "0 0 0\n0 0.16 0\n"
            f"0 {opts.tile} 1\n"
            "1 1 0 0\n0\n"
            f"{opts.alpha_cutoff} 0 {2 if 'roughness' in maps else 0} {1 if 'occlusion' in maps else 0}\n"
            f"{int(opts.double_sided)} 0\n"
            f'"" 0 0 {opts.normal_strength} 1 0.06\n'
            f"{refs}\n0\n"
            'FILAMENT_PBR_1\n0.5 1 1 0 0 1 0 0 0 "" "" ""\n')


def process(args):
    folder, project = args.source.resolve(), args.project.resolve()
    assets = project / "Assets"
    if not folder.is_dir() or not assets.is_dir():
        raise ValueError("Source must be a texture folder and --project a project root containing Assets.")
    if not (0 <= args.roughness_factor <= 1 and 0 <= args.metalness <= 1 and
            0 <= args.alpha_cutoff <= 1 and 0 <= args.normal_strength <= 4 and 0 < args.tile <= 128):
        raise ValueError("Invalid roughness, metallic, alpha cutoff, normal strength, or tile.")
    name = safe_name(args.name or folder.name)
    found = discover(folder)
    selected = {k: select_map(k, getattr(args, k), found) for k in ALIASES}
    if selected["roughness"] and selected["smoothness"]:
        raise ValueError("Both roughness and smoothness found; choose a source set with only one.")
    packed = LAYOUTS.get(args.layout, {})
    if args.packed_map is None and packed or args.packed_map is not None and not packed:
        raise ValueError("--packed-map and --layout must be provided together.")
    if not selected["albedo"]:
        raise ValueError("Supply a BaseColor/Albedo map. This avoids applying an unrelated fallback atlas.")
    assets = assets.resolve()
    materials = assets / "Materials"
    if materials.resolve().parent != assets or materials.is_symlink():
        raise ValueError("Assets/Materials cannot be redirected outside Assets.")
    materials.mkdir(exist_ok=True)
    target = materials / name
    # Reserve the destination atomically; an existing material is never overwritten.
    target.mkdir()
    try:
        with tempfile.TemporaryDirectory(prefix=".pbr-", dir=materials) as temp:
            stage = Path(temp)
            uses = {}
            packed_image = source_pixels(args.packed_map, args.max_size) if packed else None
            for kind, filename in OUT_NAMES.items():
                source = selected[kind]
                invert = False
                if kind == "roughness" and not source and selected["smoothness"]:
                    source, invert = selected["smoothness"], True
                if source:
                    img = source_pixels(source, args.max_size)
                    uses[kind] = str(source.resolve())
                    if kind == "normal":
                        orientation = infer_normal(source) if args.normal_convention == "auto" else args.normal_convention
                        r, g, b = img.convert("RGB").split()
                        img = Image.merge("RGB", (r, ImageOps.invert(g) if orientation == "dx" else g, b))
                    elif kind not in {"albedo", "normal"}:
                        img = img.getchannel("R")
                        if invert:
                            img = ImageOps.invert(img)
                    elif args.alpha_cutoff > 0 and img.mode != "RGBA":
                        raise ValueError("Alpha cutoff requires an albedo image with alpha.")
                elif kind in packed:
                    channel, invert = packed[kind]
                    if channel not in packed_image.getbands():
                        raise ValueError(f"{args.layout} requires an original {channel} channel.")
                    img = packed_image.getchannel(channel)
                    if invert:
                        img = ImageOps.invert(img)
                    uses[kind] = f"{args.packed_map.resolve()} ({channel}{', inverted' if invert else ''})"
                else:
                    continue
                img.save(stage / filename, "PNG", compress_level=3)
            mat = stage / f"{name}.mat"
            mat.write_text(mat_payload(name, uses, args), encoding="utf-8", newline="\n")
            # Write maps first and the material last so a scanner never sees unresolved paths.
            for path in stage.iterdir():
                if path != mat:
                    path.replace(target / path.name)
            mat.replace(target / mat.name)
        return target, uses
    except BaseException:
        shutil.rmtree(target)
        raise


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path, help="directory with material image maps")
    p.add_argument("--project", required=True, type=Path, help="SzEngine project root containing Assets")
    p.add_argument("--name", help="material name, default source folder name")
    for kind in ALIASES:
        p.add_argument("--" + kind, type=Path, help=f"explicit {kind} image")
    p.add_argument("--layout", choices=tuple(LAYOUTS))
    p.add_argument("--packed-map", type=Path)
    p.add_argument("--normal-convention", choices=("auto", "gl", "dx"), default="auto")
    p.add_argument("--normal-strength", type=float, default=1)
    p.add_argument("--roughness-value", type=float, dest="roughness_factor", default=.5)
    p.add_argument("--metalness", type=float, default=0)
    p.add_argument("--alpha-cutoff", type=float, default=0)
    p.add_argument("--double-sided", action="store_true")
    p.add_argument("--tile", type=float, default=1)
    p.add_argument("--max-size", type=int, choices=(1024, 2048, 4096), default=4096)
    return p


def main():
    args = parser().parse_args()
    try:
        path, maps = process(args)
    except (ValueError, OSError, Image.DecompressionBombError) as err:
        print(f"Import failed: {err}", file=sys.stderr)
        return 2
    print(json.dumps({"material": str(path / (path.name + ".mat")), "maps": maps}, indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
