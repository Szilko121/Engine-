"""Convert Unreal's indexed *_Internal.obj export to a MyEngine demo mesh."""
import struct
import sys
from pathlib import Path


def convert(source, destination):
    positions, normals, uvs, indices = [], [], [], []
    for line in source.read_text(encoding="utf-8-sig").splitlines():
        fields = line.split()
        if not fields:
            continue
        kind, *values = fields
        if kind in {"v", "vn"}:
            x, y, z = map(float, values)
            if kind == "v":
                positions.append((z * 0.01, y * 0.01, -x * 0.01))
            else:
                normals.append((z, y, -x))
        elif kind == "vt":
            u, v = map(float, values)
            uvs.append((u, 1.0 - v))
        elif kind == "f":
            a, b, c = [tuple(int(i) - 1 for i in value.split("/")) for value in values]
            if any(p != uv or p != n or not 0 <= p < len(positions) for p, uv, n in (a, b, c)):
                raise ValueError("Expected the Unreal indexed OBJ layout")
            indices.extend((a[0], b[0], c[0]))

    vertices = list(zip(positions, normals, uvs, strict=True))
    with destination.open("wb") as out:
        out.write(struct.pack("<4sII", b"MEM1", len(vertices), len(indices)))
        for p, n, uv in vertices:
            out.write(struct.pack("<8f", *p, *n, *uv))
        out.write(struct.pack(f"<{len(indices)}I", *indices))
    print(f"{destination.name}: {len(vertices)} vertices, {len(indices) // 3} triangles")


if __name__ == "__main__":
    convert(Path(sys.argv[1]), Path(sys.argv[2]))
