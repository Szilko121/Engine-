#pragma once
#include "SzCore/Math.h"
#include "SzCore/Types.h"

namespace sz {
enum class BuiltinMesh : int { Cube = 0, Sphere, Plane, Cylinder, PalmTrunk, PalmCrown, Hedge, Count };

struct Vertex { float px, py, pz, nx, ny, nz, u, v; };   // 32 bytes, matches the renderer input layout
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<u32> indices;
    AABB bounds;
};

// Procedural primitives, Unity-sized (Cube 1x1x1, Sphere d=1, Plane 10x10, Cylinder d=1 h=2).
// Triangles are wound clockwise when seen from outside (D3D default front face, left-handed).
MeshData MakeBuiltinMesh(BuiltinMesh type);
const char* BuiltinMeshName(BuiltinMesh type);
} // namespace sz
