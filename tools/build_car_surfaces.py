#!/usr/bin/env python3
"""Build the per-layer car normal atlas and repair the tire-side albedo layers.

The BMW meshpack stores one albedo layer per material slot.  The engine's
MaterialDetail.mips already carries a mip-mapped, deduplicated albedo atlas for
the high-detail layers, but it has no normal maps: only the two tyre normal
slots exist.  This script derives a matching normal atlas from the original
BMW2002_Restorable material assets (the atlas layers were baked from those
textures) and writes assets/BMWSunset/MaterialNormal.mips.

Layout (identical to MaterialDetail.mips):
    uint2 entries[225]   {byteOffset, size}
    byte  data[]         per-layer mip chains, top mip first

It also fixes the two layers that were baked from the wrong source texture:
the tyre sidewall shared the scratched-steel layer, which is only hidden by
the very dark section tint.  Both the low-res and the HD layer are rewritten
from Tires_color.  Backups are kept as *.bak (only created once).
"""

from __future__ import annotations

import os
import re
import shlex
import struct
import sys
import glob

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, "assets", "BMWSunset")
SLOTS_TXT = os.path.join(os.environ.get("TEMP", "."), "bmw_slots.txt")
MATERIAL_DIR = os.path.join(
    ROOT, "Projects", "My Project", "Assets", "BMW2002_Restorable", "Materials"
)
TEXTURE_DIR = os.path.join(
    ROOT, "Projects", "My Project", "Assets", "BMW2002_Restorable", "Textures"
)

ALBEDO_LAYERS = 225
PAINT_LAYER = 225          # synthetic layer used for clear-coat paint normals
MAX_NORMAL_SIZE = 512      # per-layer cap; 512 is plenty for the car close-ups
TIRE_SIDE_LAYER = 115
TIRE_ALBEDO = os.path.join(TEXTURE_DIR, "Tires_color_4539_3dfcf775.png")


def read_sections() -> list[tuple[int, str, int]]:
    sections = []
    with open(SLOTS_TXT, encoding="utf-16") as handle:
        for line in handle:
            match = re.match(r"(\d+) '([^']+)' .* layer (\d+) ", line)
            if match:
                sections.append((int(match.group(1)), match.group(2), int(match.group(3))))
    return sections


def read_materials() -> dict[str, tuple[str, list[str]]]:
    materials = {}
    for path in glob.glob(os.path.join(MATERIAL_DIR, "*.mat")):
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
        if len(lines) < 13 or not lines[0].startswith("MYENGINE_MATERIAL_3"):
            continue
        try:
            maps = shlex.split(lines[12])
        except ValueError:
            continue
        materials[lines[1].strip('"')] = (path, maps)
    return materials


def load_rgb(path: str) -> Image.Image:
    return Image.open(path).convert("RGB")


def bgra_bytes(image: Image.Image) -> bytes:
    rgb = np.asarray(image, dtype=np.uint8)
    bgra = np.empty((rgb.shape[0], rgb.shape[1], 4), dtype=np.uint8)
    bgra[:, :, 0] = rgb[:, :, 2]
    bgra[:, :, 1] = rgb[:, :, 1]
    bgra[:, :, 2] = rgb[:, :, 0]
    bgra[:, :, 3] = 255
    return bgra.tobytes()


def build_mips(normal: np.ndarray) -> list[np.ndarray]:
    """Build box-filtered, renormalised mips for an RGB float normal image."""
    levels = [normal]
    while levels[-1].shape[0] > 1:
        previous = levels[-1]
        size = previous.shape[0]
        half = size // 2
        folded = previous.reshape(half, 2, half, 2, 3).mean(axis=(1, 3))
        length = np.linalg.norm(folded, axis=2, keepdims=True)
        folded = folded / np.maximum(length, 1e-6)
        levels.append(folded.astype(np.float32))
    return levels


def encode_normal(level: np.ndarray) -> bytes:
    encoded = np.clip(level * 0.5 + 0.5, 0.0, 1.0)
    rgb = np.rint(encoded * 255.0).astype(np.uint8)
    bgra = np.empty((rgb.shape[0], rgb.shape[1], 4), dtype=np.uint8)
    bgra[:, :, 0] = rgb[:, :, 2]
    bgra[:, :, 1] = rgb[:, :, 1]
    bgra[:, :, 2] = rgb[:, :, 0]
    bgra[:, :, 3] = 255
    return bgra.tobytes()


def make_normal_layer(path: str) -> tuple[int, bytes]:
    image = load_rgb(path)
    size = min(MAX_NORMAL_SIZE, 1 << (image.width.bit_length() - 1))
    size = max(64, size)
    image = image.resize((size, size), Image.LANCZOS)
    normal = np.asarray(image, dtype=np.float32) / 127.5 - 1.0
    length = np.linalg.norm(normal, axis=2, keepdims=True)
    normal = normal / np.maximum(length, 1e-6)
    payload = b"".join(encode_normal(level) for level in build_mips(normal))
    return size, payload


def backup(path: str) -> None:
    if not os.path.exists(path + ".bak"):
        import shutil
        shutil.copy2(path, path + ".bak")


def patch_material_detail() -> None:
    path = os.path.join(ASSETS, "MaterialDetail.mips")
    data = bytearray(open(path, "rb").read())
    # Layer 115 originally shared the scratched-steel layer at offset 1800.
    # Anything else means this atlas has already been repaired; re-running
    # would otherwise append the tyre mip chain again and again.
    current, current_size = struct.unpack_from("<II", data, (TIRE_SIDE_LAYER - 1) * 8)
    if current_size == 512 and current != 1800:
        print(f"MaterialDetail.mips: layer {TIRE_SIDE_LAYER} already patched (offset {current})")
        return
    backup(path)
    size = 512
    image = load_rgb(TIRE_ALBEDO).resize((size, size), Image.LANCZOS)
    payload = build_albedo_payload(image)
    offset = (len(data) + 15) & ~15
    data.extend(b"\0" * (offset - len(data)))
    data.extend(payload)
    struct.pack_into("<II", data, (TIRE_SIDE_LAYER - 1) * 8, offset, size)
    open(path, "wb").write(data)
    print(f"MaterialDetail.mips: layer {TIRE_SIDE_LAYER} -> offset {offset} size {size}")


def srgb_to_linear(value: np.ndarray) -> np.ndarray:
    return np.where(value <= 0.04045, value / 12.92, ((value + 0.055) / 1.055) ** 2.4)


def linear_to_srgb(value: np.ndarray) -> np.ndarray:
    return np.where(value <= 0.0031308, value * 12.92, 1.055 * value ** (1.0 / 2.4) - 0.055)


def build_albedo_payload(image: Image.Image) -> bytes:
    """sRGB-aware box mips matching the engine's SurfaceFor packer."""
    levels = []
    current = srgb_to_linear(np.asarray(image.convert("RGB"), dtype=np.float32) / 255.0)
    while True:
        levels.append(current)
        if current.shape[0] <= 1:
            break
        half = current.shape[0] // 2
        current = current.reshape(half, 2, half, 2, 3).mean(axis=(1, 3))
    payload = b""
    for level in levels:
        encoded = np.rint(np.clip(linear_to_srgb(level), 0.0, 1.0) * 255.0).astype(np.uint8)
        payload += bgra_bytes(Image.fromarray(encoded).convert("RGB"))
    return payload


def patch_low_albedo() -> None:
    path = os.path.join(ASSETS, "MaterialAlbedo.bgra")
    backup(path)
    data = bytearray(open(path, "rb").read())
    layer_bytes = 128 * 128 * 4
    start = (TIRE_SIDE_LAYER - 1) * layer_bytes
    image = load_rgb(TIRE_ALBEDO).resize((128, 128), Image.LANCZOS)
    data[start:start + layer_bytes] = bgra_bytes(image)
    open(path, "wb").write(data)
    print(f"MaterialAlbedo.bgra: layer {TIRE_SIDE_LAYER} replaced with Tires_color")


def build_normal_atlas() -> None:
    sections = read_sections()
    materials = read_materials()
    layer_normals: dict[int, str] = {}
    for _, name, layer in sections:
        if layer <= 0 or layer > ALBEDO_LAYERS or name not in materials:
            continue
        _, maps = materials[name]
        if len(maps) > 1 and maps[1]:
            layer_normals[layer] = os.path.normpath(os.path.join(MATERIAL_DIR, maps[1]))
    layer_normals[PAINT_LAYER] = os.path.join(TEXTURE_DIR, "carpaint_noise_2649_normal_395e1952.png")

    entries = [(0, 0)] * ALBEDO_LAYERS
    payload = bytearray()
    table_bytes = ALBEDO_LAYERS * 8
    cursor = (table_bytes + 15) & ~15
    report = []
    for layer in sorted(layer_normals):
        path = layer_normals[layer]
        if not os.path.exists(path):
            print(f"  missing normal for layer {layer}: {path}")
            continue
        size, data = make_normal_layer(path)
        entries[layer - 1] = (cursor, size)
        payload.extend(b"\0" * (cursor - (table_bytes + len(payload))))
        payload.extend(data)
        cursor += len(data)
        report.append((layer, size, os.path.basename(path)))

    header = b"".join(struct.pack("<II", offset, size) for offset, size in entries)
    output = bytearray(header)
    output.extend(b"\0" * (((table_bytes + 15) & ~15) - len(output)))
    output.extend(payload)
    out_path = os.path.join(ASSETS, "MaterialNormal.mips")
    open(out_path, "wb").write(output)
    print(f"MaterialNormal.mips: {len(report)} layers, {len(output)/1048576:.1f} MiB")
    for layer, size, name in report:
        print(f"  layer {layer:3d}  {size:4d}  {name}")


def main() -> int:
    if not os.path.exists(SLOTS_TXT):
        print(f"section list not found: {SLOTS_TXT}", file=sys.stderr)
        return 1
    build_normal_atlas()
    patch_material_detail()
    patch_low_albedo()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
