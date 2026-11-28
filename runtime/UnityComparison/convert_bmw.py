"""Read the binary Unity FBX snapshot used by the native BMW demo."""
import json
import struct
import sys
import zlib
from collections import namedtuple
from pathlib import Path

Node = namedtuple("Node", "name props children")


def read_fbx(path):
    data = path.read_bytes()
    if not data.startswith(b"Kaydara FBX Binary"):
        raise ValueError(f"{path}: expected binary FBX")
    wide = struct.unpack_from("<I", data, 23)[0] >= 7500
    header = struct.Struct("<QQQB" if wide else "<IIIB")
    scalars = {"Y": "h", "C": "?", "I": "i", "F": "f", "D": "d", "L": "q"}
    arrays = {"f": "f", "d": "d", "l": "q", "i": "i", "b": "B", "c": "B"}

    def nodes(pos, end):
        result = {}
        while pos + header.size <= end:
            stop, count, size, name_len = header.unpack_from(data, pos)
            if not stop:
                break
            pos += header.size
            name = data[pos:pos + name_len].decode()
            pos += name_len
            child_start = pos + size
            props = []
            for _ in range(count):
                kind = chr(data[pos])
                pos += 1
                if kind in scalars:
                    fmt = "<" + scalars[kind]
                    props.append(struct.unpack_from(fmt, data, pos)[0])
                    pos += struct.calcsize(fmt)
                elif kind in arrays:
                    length, encoded, bytes_count = struct.unpack_from("<III", data, pos)
                    pos += 12
                    raw = data[pos:pos + bytes_count]
                    props.append(struct.unpack(f"<{length}{arrays[kind]}", zlib.decompress(raw) if encoded else raw))
                    pos += bytes_count
                elif kind in {"S", "R"}:
                    length = struct.unpack_from("<I", data, pos)[0]
                    pos += 4
                    raw = data[pos:pos + length]
                    props.append(raw.decode(errors="replace") if kind == "S" else None)
                    pos += length
                else:
                    raise ValueError(f"{path}: unknown FBX property {kind}")
            result.setdefault(name, []).append(Node(name, props, nodes(child_start, stop)))
            pos = stop
        return result

    return nodes(27, len(data))


def field(node, name):
    return node.children[name][0].props[0]



from collections import defaultdict


def vec(value):
    return tuple(value[k] for k in "xyz")


def cross(a, b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def transform(axes, value):
    return tuple(sum(axis[k] * v for axis, v in zip(axes, value)) for k in range(3))


def geometry(path):
    geo = read_fbx(path)["Objects"][0].children["Geometry"][0]
    positions = field(geo, "Vertices")
    normals = field(geo.children["LayerElementNormal"][0], "Normals")
    uv_layer = geo.children.get("LayerElementUV", [])
    uvs = field(uv_layer[0], "UV") if uv_layer else None
    uv_indices = field(uv_layer[0], "UVIndex") if uv_layer else None
    mat = geo.children.get("LayerElementMaterial", [])
    slots = field(mat[0], "Materials") if mat else (0,)
    triangle = []
    polygon = 0
    for i, j in enumerate(field(geo, "PolygonVertexIndex")):
        end = j < 0
        vertex = ~j if end else j
        uv = uv_indices[i] if uv_indices else i
        triangle.append((positions[3*vertex:3*vertex+3], normals[3*i:3*i+3],
                         (uvs[2*uv], 1-uvs[2*uv+1]) if uvs else (0, 0)))
        if end:
            if len(triangle) != 3:
                raise ValueError(f"{path}: expected triangles")
            yield slots[polygon] if len(slots) > 1 else slots[0], triangle
            triangle = []
            polygon += 1


def convert(source, destination):
    data = json.loads((source / "scene.json").read_text(encoding="utf-8-sig"))
    objects = data["objects"]
    first = next(i for i,o in enumerate(objects) if o["name"] == "body")
    end = next(i for i,o in enumerate(objects[first:], first) if o["name"] == "Lane marking 1")
    origin = vec(objects[first]["position"])
    materials = {m["id"]:m for m in data["materials"]}
    parsed, groups = {}, defaultdict(list)
    lo = [float("inf")]*3
    hi = [-float("inf")]*3
    for item in objects[first:end]:
        if not item["active"]:
            continue
        name = item["mesh"]
        if name not in parsed:
            parsed[name] = list(geometry(source / (name+".fbx")))
        forward, up = vec(item["forward"]), vec(item["up"])
        scale = vec(item["scale"])
        axes = [cross(up, forward), up, forward]
        position = vec(item["position"])
        for slot, triangle in parsed[name]:
            slots = item["materials"]
            key = slots[min(slot, len(slots) - 1)] if slots else ""
            if not key:
                continue
            vertices = []
            for p, n, uv in triangle:
                lp = (-p[0]*scale[0]*.01, p[1]*scale[1]*.01, p[2]*scale[2]*.01)
                normal = (-n[0]/scale[0], n[1]/scale[1], n[2]/scale[2])
                p = tuple(a+b-c for a,b,c in zip(transform(axes, lp), position, origin))
                normal = transform(axes, normal)
                p, normal = (p[0],p[1],-p[2]), (normal[0],normal[1],-normal[2])
                length = sum(x*x for x in normal)**.5
                normal = tuple(x/length for x in normal) if length > 0 else (0,1,0)
                for k in range(3):
                    lo[k],hi[k]=min(lo[k],p[k]),max(hi[k],p[k])
                vertices.append((*p,*normal,*uv))
            a,b,c=vertices
            winding=cross(tuple(y-x for x,y in zip(a[:3],b[:3])),tuple(y-x for x,y in zip(a[:3],c[:3])))
            if sum(w*(a[k+3]+b[k+3]+c[k+3]) for k,w in enumerate(winding)) < 0:
                b,c=c,b
            groups[key].extend((a,b,c))

    destination.mkdir(parents=True, exist_ok=True)
    with (destination / "BMW.meshpack").open("wb") as out:
        out.write(struct.pack("<4sI", b"BMW2", len(groups)))
        out.write(struct.pack("<6f",lo[0],0,lo[2],hi[0],hi[1]-lo[1],hi[2]))
        for key, group in sorted(groups.items()):
            material = materials[key]
            label = material["name"].encode("utf-8")
            color = [material["color"][c] for c in "rgb"]
            emission = [material["emission"][c] for c in "rgb"]
            metallic, roughness = material["metallic"], material["roughness"]
            if "body_paint" in material["name"]:
                color, metallic, roughness = [.32,.41,.52], .58, .18
            elif material["name"].startswith("Tire_"):
                color, metallic, roughness = [.12,.115,.11], 0.0, .83
            elif material["name"].startswith(("body_light_glass_old_", "body_lights_")):
                color, metallic, roughness = [.88,.82,.69], .05, .26
                emission = [1.35,.84,.36]
            elif "glass" in material["name"] and material["color"]["a"] < .85:
                color, metallic, roughness = [.19,.25,.31], .6, .08
            # The native material uses one tint per slot. Keep textured black
            # defaults legible while the original texture is absent.
            elif material["texture"] and max(color) < .01:
                color = [.10,.10,.10]
            compact = {}
            indices = []
            for vertex in group:
                p = (vertex[0], vertex[1]-lo[1], *vertex[2:])
                indices.append(compact.setdefault(p,len(compact)))
            texture = int(key.split("_")[-1]) + 1 if material["texture"] else 0
            out.write(struct.pack("<IIII12f",len(label),len(compact),len(indices),texture,
                                  *color,roughness,metallic,*emission,
                                  *(material["tiling"][k] for k in "xy"),
                                  *(material["offset"][k] for k in "xy")))
            out.write(label)
            for vertex in compact:
                out.write(struct.pack("<8f",*vertex))
            out.write(struct.pack(f"<{len(indices)}I",*indices))
    print(f"BMW: {len(groups)} slots, {sum(len(g) for g in groups.values())//3} triangles, bounds {lo} .. {hi}")


if __name__ == "__main__":
    convert(Path(sys.argv[1]), Path(sys.argv[2]))
