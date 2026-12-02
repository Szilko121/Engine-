#include "SzScene/GameObject.h"
#include "SzScene/Scene.h"

namespace sz {
Mat4 Transform::ParentWorldMatrix() const { return (owner && owner->parent) ? owner->parent->GetTransform().WorldMatrix() : Mat4::Identity(); }
Mat4 Transform::WorldMatrix() const { return ParentWorldMatrix() * LocalMatrix(); }
Vec3 Transform::WorldPosition() const { Mat4 w = WorldMatrix(); return {w.at(0, 3), w.at(1, 3), w.at(2, 3)}; }
void Transform::SetWorldPosition(Vec3 p) {
    Mat4 inv; if (!Inverse(ParentWorldMatrix(), inv)) inv = Mat4::Identity();
    localPosition = TransformPoint(inv, p);
}
void Transform::SetWorldMatrix(const Mat4& world) {
    Mat4 inv; if (!Inverse(ParentWorldMatrix(), inv)) inv = Mat4::Identity();
    Decompose(inv * world, localPosition, localEuler, localScale);
}
int GameObject::SiblingIndex() const {
    const auto& list = parent ? parent->children : scene->Roots();
    for (size_t i = 0; i < list.size(); ++i) if (list[i] == this) return (int)i;
    return 0;
}

void RegisterBuiltinComponents(ComponentRegistry& r) {
    r.Register(ComponentBuilder<AgriculturalTerrain>("Agricultural Terrain","Agriculture")
        .Prop("moisture","Soil moisture",&AgriculturalTerrain::moisture,PropType::Float).Range(0,1)
        .Prop("density","Stubble density",&AgriculturalTerrain::density,PropType::Float).Range(0,1)
        .Prop("minHeight","Minimum stalk height (m)",&AgriculturalTerrain::minHeight,PropType::Float).Range(.015f,.6f)
        .Prop("maxHeight","Maximum stalk height (m)",&AgriculturalTerrain::maxHeight,PropType::Float).Range(.015f,.6f)
        .Prop("strawAmount","Straw amount",&AgriculturalTerrain::strawAmount,PropType::Float).Range(0,1)
        .Prop("clodDensity","Clod density",&AgriculturalTerrain::clodDensity,PropType::Float).Range(0,1)
        .Prop("highResolutionTextures","High resolution soil textures (4K atlas)",&AgriculturalTerrain::highResolutionTextures,PropType::Bool)
        .Prop("referencePass","Show demo plow pass",&AgriculturalTerrain::referencePass,PropType::Bool)
        .Prop("depth","Initial plow depth (m)",&AgriculturalTerrain::depth,PropType::Float).Range(.1f,.4f).Build());
    r.Register(ComponentBuilder<AgriculturalPlowComponent>("AgriculturalPlowComponent","Agriculture")
        .Prop("depth","Working depth (m)",&AgriculturalPlowComponent::depth,PropType::Float).Range(.1f,.4f)
        .Prop("width","Body width (m)",&AgriculturalPlowComponent::width,PropType::Float).Range(.5f,1.5f)
        .Prop("lowered","Lowered",&AgriculturalPlowComponent::lowered,PropType::Bool).Build());
    r.Register(ComponentBuilder<Transform>("Transform", "Core").NotAddable()
        .Prop("position", "Position", &Transform::localPosition, PropType::Vec3, 0.05f)
        .Prop("rotation", "Rotation", &Transform::localEuler, PropType::Vec3, 0.5f)
        .Prop("scale", "Scale", &Transform::localScale, PropType::Vec3, 0.01f).Build());
    r.Register(ComponentBuilder<MeshFilter>("MeshFilter", "Rendering")
        .Prop("meshAsset", "Mesh asset", &MeshFilter::meshAsset, PropType::String)
        .Enum("mesh", "Mesh", &MeshFilter::mesh, {"Cube", "Sphere", "Plane", "Cylinder", "PalmTrunk", "PalmCrown", "Hedge"}).Build());
    r.Register(ComponentBuilder<MeshRenderer>("MeshRenderer", "Rendering")
        .Prop("materialAsset", "Material asset", &MeshRenderer::materialAsset, PropType::String)
        .Prop("baseColor", "Base Color", &MeshRenderer::baseColor, PropType::Color).Build());
    r.Register(ComponentBuilder<NativeSurface>("NativeSurface", "Rendering")
        .Enum("mesh", "Native mesh", &NativeSurface::mesh, {"Standard", "BMW 2002"})
        .Prop("roughness", "Roughness", &NativeSurface::roughness, PropType::Float).Range(0.06f, 1.0f)
        .Prop("metallic", "Metallic", &NativeSurface::metallic, PropType::Float).Range(0.0f, 1.0f)
        .Prop("asphalt", "Asphalt", &NativeSurface::asphalt, PropType::Bool)
        .Prop("wetness", "Wetness", &NativeSurface::wetness, PropType::Float).Range(0.0f, 1.0f)
        .Prop("textureScale", "Texture scale", &NativeSurface::textureScale, PropType::Float).Range(0.1f, 20.0f)
        .Enum("carPart", "BMW section", &NativeSurface::carPart, {"All", "Body", "Windows", "Lights", "Interior", "FL", "FR", "RL", "RR"}).Build());
    r.Register(ComponentBuilder<CharacterController>("CharacterController", "Gameplay")
        .Prop("walk","Walk speed",&CharacterController::walk,PropType::Float,0.01f).Range(0,40)
        .Prop("sprint","Sprint speed",&CharacterController::sprint,PropType::Float,0.01f).Range(0,60)
        .Prop("groundAccel","Ground acceleration",&CharacterController::groundAccel,PropType::Float,0.01f).Range(0.1,200)
        .Prop("airAccel","Air acceleration",&CharacterController::airAccel,PropType::Float,0.01f).Range(0,100)
        .Prop("gravity","Gravity",&CharacterController::gravity,PropType::Float,0.01f).Range(0.1,100)
        .Prop("jumpSpeed","Jump speed",&CharacterController::jumpSpeed,PropType::Float,0.01f).Range(0,30)
        .Prop("eye","Eye height",&CharacterController::eye,PropType::Float,0.01f).Range(0.1,5)
        .Prop("height","Body height",&CharacterController::height,PropType::Float,0.01f).Range(0.2,6)
        .Prop("radius","Body half-width",&CharacterController::radius,PropType::Float,0.01f).Range(0.05,2)
        .Prop("look","Mouse sensitivity",&CharacterController::look,PropType::Float,0.01f).Range(0.01,2).Build());
    r.Register(ComponentBuilder<GameScript>("GameScript","Scripting")
        .Prop("className","Script class / DLL",&GameScript::className,PropType::String)
        .Prop("native","Native C++",&GameScript::native,PropType::Bool).Build());
    r.Register(ComponentBuilder<Camera>("Camera", "Rendering")
        .Prop("physicalExposure","Physical Exposure",&Camera::physicalExposure,PropType::Bool)
        .Prop("environmentIntensity","Environment intensity",&Camera::environmentIntensity,PropType::Float).Range(0,100)
        .Prop("environmentRotation","Environment rotation",&Camera::environmentRotation,PropType::Float).Range(-360,360)
        .Prop("ddgiEnabled","Dynamic GI (Lumen-style)",&Camera::ddgiEnabled,PropType::Bool)
        .Prop("ddgiRays","GI rays per probe (64/128/256/512)",&Camera::ddgiRays,PropType::Int).Range(64,512)
        .Prop("ddgiSpacing","GI probe spacing (m)",&Camera::ddgiSpacing,PropType::Float).Range(.25f,20)
        .Prop("ddgiIntensity","DDGI intensity",&Camera::ddgiIntensity,PropType::Float).Range(0,4)
        .Prop("ddgiHysteresis","DDGI hysteresis",&Camera::ddgiHysteresis,PropType::Float).Range(0,.99f)
        .Prop("ddgiRelocation","DDGI probe relocation",&Camera::ddgiRelocation,PropType::Bool)
        .Prop("ddgiClassification","DDGI probe classification",&Camera::ddgiClassification,PropType::Bool)
        .Prop("iso","ISO",&Camera::iso,PropType::Float).Range(1,102400)
        .Prop("aperture","Aperture",&Camera::aperture,PropType::Float).Range(.5f,64)
        .Prop("shutterSeconds","Shutter seconds",&Camera::shutterSeconds,PropType::Float,.0001f).Range(.00001f,30)
        .Prop("exposureCompensation","Exposure compensation",&Camera::exposureCompensation,PropType::Float).Range(-20,20)
        .Prop("whiteBalanceKelvin","White balance K",&Camera::whiteBalanceKelvin,PropType::Float,100).Range(1000,15000)
        .Prop("fov", "Field of View", &Camera::fov, PropType::Float, 0.2f).Range(1.0f, 179.0f)
        .Prop("nearClip", "Near Clip", &Camera::nearClip, PropType::Float, 0.01f).Range(0.001f, 1000.0f)
        .Prop("farClip", "Far Clip", &Camera::farClip, PropType::Float, 1.0f).Range(0.01f, 100000.0f)
        .Prop("orthographic", "Orthographic", &Camera::orthographic, PropType::Bool)
        .Prop("orthoSize", "Ortho Size", &Camera::orthoSize, PropType::Float, 0.05f).Range(0.01f, 10000.0f).Build());
    r.Register(ComponentBuilder<Light>("Light", "Rendering")
        .Enum("type", "Type", &Light::type, {"Directional", "Point", "Spot"})
        .Prop("physicalUnits","Physical units (lux / lumen)",&Light::physicalUnits,PropType::Bool)
        .Prop("kelvin","Temperature K",&Light::kelvin,PropType::Float,100).Range(1000,15000)
        .Prop("innerSpotAngle","Inner spot angle",&Light::innerSpotAngle,PropType::Float).Range(0,179)
        .Prop("color", "Color", &Light::color, PropType::Color)
        .Prop("intensity", "Intensity", &Light::intensity, PropType::Float, 1.0f).Range(0.0f, 2000000.0f)
        .Prop("sourceAngleDegrees", "Sun diameter (deg)", &Light::sourceAngleDegrees, PropType::Float, 0.01f).Range(0.0f, 10.0f)
        .Prop("range", "Range", &Light::range, PropType::Float, 0.1f).Range(0.01f, 100000.0f)
        .Prop("spotAngle", "Spot Angle", &Light::spotAngle, PropType::Float, 0.2f).Range(1.0f, 179.0f).Build());
}
} // namespace sz
