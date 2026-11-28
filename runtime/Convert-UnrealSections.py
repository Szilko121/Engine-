"""Convert static mesh glTF sections to SzEngine mesh assets."""
import json
import struct
from pathlib import Path


def convert(source, destination, *, material_handles_two_sided=False):
    document = json.loads(source.read_text(encoding="utf-8"))
    buffers = [(source.parent / entry["uri"]).read_bytes() for entry in document["buffers"]]

    def read(index):
        accessor = document["accessors"][index]
        view = document["bufferViews"][accessor["bufferView"]]
        scalar = {5121: "B", 5123: "H", 5125: "I", 5126: "f"}[accessor["componentType"]]
        elements = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[accessor["type"]]
        fmt = struct.Struct("<" + scalar * elements)
        offset = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
        stride = view.get("byteStride", fmt.size)
        return [fmt.unpack_from(buffers[view["buffer"]], offset + i * stride)
                for i in range(accessor["count"])]

    for index, section in enumerate(document["meshes"][0]["primitives"]):
        attrs = section["attributes"]
        material = document["materials"][section["material"]]
        vertices = list(zip(read(attrs["POSITION"]), read(attrs["NORMAL"]), read(attrs["TEXCOORD_0"]), strict=True))
        triangles = [value for value, in read(section["indices"])]
        if material.get("doubleSided") and not material_handles_two_sided:
            triangles.extend([vertex for i in range(0, len(triangles), 3)
                              for vertex in reversed(triangles[i:i+3])])
        with (destination / f"{source.stem}Section{index}.szmesh").open("wb") as output:
            output.write(struct.pack("<4sII", b"MEM1", len(vertices), len(triangles)))
            for p, n, uv in vertices:
                output.write(struct.pack("<8f", *p, *n, *uv))
            output.write(struct.pack(f"<{len(triangles)}I", *triangles))


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--material-handles-two-sided", action="store_true",
                        help="Keep source indices when the renderer disables backface culling for two-sided materials.")
    args = parser.parse_args()
    convert(args.source, args.destination, material_handles_two_sided=args.material_handles_two_sided)
