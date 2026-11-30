#pragma once
#include "SzScene/AgriculturalTerrain.h"
#include "SzScene/Reflection.h"
#include "SzScene/Primitives.h"

namespace sz {
// Transform stores Euler angles (degrees) as the source of truth, like the Inspector shows them:
// no quaternion<->Euler flipping while the user edits values.
class Transform : public Component {
public:
    Vec3 localPosition{0, 0, 0}, localEuler{0, 0, 0}, localScale{1, 1, 1};
    Mat4 LocalMatrix() const { return TRS(localPosition, localEuler, localScale); }
    Mat4 ParentWorldMatrix() const;
    Mat4 WorldMatrix() const;
    Vec3 WorldPosition() const;
    void SetWorldPosition(Vec3 p);
    void SetWorldMatrix(const Mat4& world);   // converts to local TRS through the parent's inverse
};
class MeshFilter : public Component { public: std::string meshAsset; BuiltinMesh mesh = BuiltinMesh::Cube; };
class MeshRenderer : public Component { public: std::string materialAsset; Vec4 baseColor{0.8f, 0.8f, 0.8f, 1.0f}; };
class CharacterController : public Component { public:
    float walk = 5;
    float sprint = 7.5f;
    float groundAccel = 20;
    float airAccel = 7;
    float gravity = 9.81f;
    float jumpSpeed = 5;
    float eye = 1.65f;
    float height = 1.8f;
    float radius = 0.3f;
    float look = 0.16f;
};
class GameScript : public Component { public: std::string className="Spin"; bool native=false; };
class Camera : public Component {
public:
    float fov = 60.0f, nearClip = 0.1f, farClip = 1000.0f, orthoSize = 5.0f;
    bool orthographic = false;
    bool physicalExposure = false;
    float iso = 100, aperture = 8, shutterSeconds = 0.008f, exposureCompensation = 0;
    float whiteBalanceKelvin = 6500;
    float environmentIntensity = 1, environmentRotation = 0;
    bool ddgiEnabled=true, ddgiRelocation=true, ddgiClassification=true;
    float ddgiSpacing=2.0f, ddgiIntensity=1.0f, ddgiHysteresis=.95f;
    int ddgiRays=128;
};
enum class LightType : int { Directional = 0, Point, Spot };
class Light : public Component {
public:
    LightType type = LightType::Directional;
    bool physicalUnits = false;
    float kelvin = 6500, innerSpotAngle = 20;
    Vec4 color{1.0f, 0.96f, 0.9f, 1.0f};
    float sourceAngleDegrees = 0.5357f; float intensity = 1.0f, range = 10.0f, spotAngle = 30.0f;
};

enum class NativeMesh : int { Standard, BMW };
class NativeSurface : public Component {
public:
    NativeMesh mesh = NativeMesh::Standard;
    float roughness = 0.55f, metallic = 0.0f, wetness = 0.0f, textureScale = 1.35f;
    bool asphalt = false;
    // 0 renders the full native mesh; 1..8 select the independently editable BMW sections.
    int carPart = 0;
};

void RegisterBuiltinComponents(ComponentRegistry& registry);
} // namespace sz
