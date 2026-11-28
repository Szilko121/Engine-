"""Build the four viewport meshes from Unreal's full-detail source export."""
from array import array
import json
from pathlib import Path
import struct


root = Path(__file__).resolve().parent
source = root / "HornbeamSource"
destination = root.parent / "Projects/My Project/Assets/ElectricDreams/Hornbeam"
doc = json.loads((source / "Hornbeam.gltf").read_text())
data = memoryview((source / doc["buffers"][0]["uri"]).read_bytes())


def channel(index, width):
    acc = doc["accessors"][index]
    view = doc["bufferViews"][acc["bufferView"]]
    assert view.get("byteStride", width) == width
    start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    return data[start:start + width * acc["count"]]


def smoothstep(low, high, value):
    t = max(0, min(1, (value - low) / (high - low)))
    return t * t * (3 - 2 * t)


for section in doc["meshes"][0]["primitives"]:
    attrs = section["attributes"]
    positions = channel(attrs["POSITION"], 12)
    normals = channel(attrs["NORMAL"], 12)
    uv = channel(attrs["TEXCOORD_0"], 8)
    colors = channel(attrs["COLOR_0"], 4)
    index_type = {5123: "H", 5125: "I"}[doc["accessors"][section["indices"]]["componentType"]]
    unique = {}
    vertices = bytearray()
    indices = array("I")
    for i in channel(section["indices"], struct.calcsize(index_type)).cast(index_type):
        vertex = bytes(positions[i*12:i*12+12]) + normals[i*12:i*12+12] + uv[i*8:i*8+8] + colors[i*4:i*4+4]
        # Bake this mesh's collar overlap into the renderer's vertex coverage input.
        slot = section["material"]
        if slot in (1, 2):
            height = struct.unpack_from("<f", vertex, 4)[0]
            weight = smoothstep(1.43, 1.67, height) if slot == 1 else 1 - smoothstep(1.98, 2.23, height)
            vertex = vertex[:-1] + bytes([round(vertex[-1] * weight)])
        index = unique.setdefault(vertex, len(unique))
        if index * 36 == len(vertices):
            vertices.extend(vertex)
        indices.append(index)
    assert len(unique) <= 1000000 and len(indices) <= 3000000
    path = destination / f"HornbeamSection{section['material']}.szmesh"
    with path.with_suffix(".tmp").open("wb") as out:
        out.write(struct.pack("<4sII", b"MEM2", len(unique), len(indices)))
        out.write(vertices)
        indices.tofile(out)
    path.with_suffix(".tmp").replace(path)
    print(path.name, len(unique), len(indices) // 3)
