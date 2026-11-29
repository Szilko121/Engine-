#pragma once

#include <string>
#include <vector>
#include <memory>
#include <optional>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace MyEngine
{

enum class SceneTemplate
{
    Empty,          // Only lighting
    Basic,          // Floor + light
    Demo,           // Material showcase with cubes and spheres
    TimeOfDay,
    BMWSunset,
    BMWDaylight
};

struct Transform
{
    glm::vec3 Position{0.0f};
    glm::vec3 Rotation{0.0f}; // Euler degrees
    glm::vec3 Scale{1.0f};

    glm::mat4 GetMatrix() const
    {
        glm::mat4 m = glm::mat4(1.0f);
        m = glm::translate(m, Position);
        m = glm::rotate(m, glm::radians(Rotation.x), glm::vec3(1,0,0));
        m = glm::rotate(m, glm::radians(Rotation.y), glm::vec3(0,1,0));
        m = glm::rotate(m, glm::radians(Rotation.z), glm::vec3(0,0,1));
        return glm::scale(m, Scale);
    }
};

class DX12Mesh;
struct Entity
{
    enum class Mesh { Cube, Sphere, TimeOfDayFloor, TimeOfDayMaterialPreview, BMW2002, PointLight };

    std::string Name = "Entity";
    std::uint64_t RenderId=0; // stable temporal identity
    Transform   Transform;
    std::optional<glm::mat4> EditorWorld;
    const DX12Mesh* EditorMesh = nullptr;
    glm::mat4 ModelMatrix() const { return EditorWorld ? *EditorWorld : Transform.GetMatrix(); }
    bool        Visible = true;
    bool        IsLight = false;
    glm::vec3   Color{1.0f};
    Mesh        Geometry = Mesh::Cube;
    float       Roughness = 0.55f;
    float       Metallic = 0.0f;
    bool        VertexAlbedo = false;
    bool        Asphalt = false;
    float       Wetness = 0.0f;
    float       TextureScale = 1.0f;
    int         Material = -1;
    std::vector<int> MaterialSlots;
    // Explicit slot assignments take precedence over whole-object fallback.
    // A missing slot must preserve the source material, not paint every submesh.
    int ResolveMaterialSlot(size_t slot, int source, size_t materialCount) const {
        const auto valid = [materialCount](int index) {
            return index >= 0 && static_cast<size_t>(index) < materialCount;
        };
        if (!MaterialSlots.empty()) {
            if (slot < MaterialSlots.size() && valid(MaterialSlots[slot]))
                return MaterialSlots[slot];
            return source;
        }
        return valid(Material) ? Material : source;
    }
    unsigned HiddenCarParts = 0;
    float       LightIntensity = 3.5f;
    float       LightRange = 0.0f;
    bool PhysicalUnits = false;
    bool Spot = false;
    float Kelvin = 6500;
    float InnerSpotAngle = 20, OuterSpotAngle = 30;
    glm::vec3 LightDirection{0,-1,0};
    float       SourceAngleDegrees = 0.5357f;
};

class Scene
{
public:
    Scene() = default;
    explicit Scene(const std::string& name);

    const std::string& GetName() const { return m_Name; }
    float GetAtmosphereAltitudeKm() const { return m_AtmosphereAltitudeKm; }
    bool HasSunsetLook() const { return m_SunsetLook; }
    bool HasDaylightLook() const { return m_DaylightLook; }
    glm::vec3 GetPlayerSpawn() const { return m_PlayerSpawn; }
    glm::vec3 GetPlayerForward() const { return m_PlayerForward; }
    void SetName(const std::string& name) { m_Name = name; }

    std::vector<Entity>& GetEntities() { return m_Entities; }
    const std::vector<Entity>& GetEntities() const { return m_Entities; }

    Entity& CreateEntity(const std::string& name);
    void Clear();

    // Create from template
    static Scene CreateFromTemplate(SceneTemplate type);

private:
    glm::vec3 m_PlayerSpawn{0.0f, 0.0f, 4.0f};
    glm::vec3 m_PlayerForward{0.0f, 0.0f, -1.0f};
    float m_AtmosphereAltitudeKm = 0.0f;
    bool m_SunsetLook = false;
    bool m_DaylightLook = false;
    std::string m_Name = "Untitled";
    std::vector<Entity> m_Entities;
    std::uint64_t m_nextRenderId=1;
};

} // namespace MyEngine
