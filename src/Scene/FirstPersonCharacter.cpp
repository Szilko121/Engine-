#include "Scene/FirstPersonCharacter.hpp"
#include "Scene/Scene.hpp"

#include <algorithm>

namespace MyEngine
{
namespace
{


constexpr float CollisionEpsilon = 0.0001f;
}

void FirstPersonCharacter::Reset(const Scene& scene)
{
    m_Spawn = scene.GetPlayerSpawn();
    m_Colliders.clear();
    for (const Entity& entity : scene.GetEntities()) {
        if (!entity.Visible || entity.IsLight) continue;
        glm::vec3 center(0.0f);
        glm::vec3 extent(0.5f);
        if (entity.Geometry == Entity::Mesh::TimeOfDayFloor) {
            center.y = -0.25f;
            extent = {5.0f, 0.25f, 5.0f};
        } else if (entity.Geometry == Entity::Mesh::TimeOfDayMaterialPreview) {
            center.y = 1.27753f;
            extent = {1.28671f, 1.27754f, 1.19915f};
        } else if (entity.Geometry == Entity::Mesh::BMW2002) {
            center.y = 0.68f;
            extent = {0.88f, 0.68f, 2.2f};
        }
        const glm::mat4 model = entity.Transform.GetMatrix();
        const glm::vec3 worldCenter = glm::vec3(model * glm::vec4(center, 1.0f));
        const glm::vec3 worldExtent = glm::abs(glm::vec3(model[0])) * extent.x +
            glm::abs(glm::vec3(model[1])) * extent.y + glm::abs(glm::vec3(model[2])) * extent.z;
        if (glm::all(glm::greaterThan(worldExtent, glm::vec3(CollisionEpsilon))))
            m_Colliders.push_back({worldCenter - worldExtent, worldCenter + worldExtent});
    }
    Respawn();
}

void FirstPersonCharacter::Respawn()
{
    m_Feet = m_Spawn;
    m_Velocity = {};
    // Raise the spawn if a scene edit places an object inside the player.
    for (std::size_t pass = 0; pass < m_Colliders.size(); ++pass) {
        bool moved = false;
        for (const Bounds& box : m_Colliders) {
            if (glm::all(glm::greaterThan(m_Feet + glm::vec3(settings.radius,settings.height,settings.radius), box.Min + CollisionEpsilon)) &&
                glm::all(glm::lessThan(m_Feet + glm::vec3(-settings.radius,0,-settings.radius), box.Max - CollisionEpsilon))) {
                m_Feet.y = box.Max.y;
                moved = true;
            }
        }
        if (!moved) break;
    }
    m_Grounded = MoveAxis(1, -0.002f);
}

bool FirstPersonCharacter::MoveAxis(int axis, float distance)
{
    const int other1 = (axis + 1) % 3;
    const int other2 = (axis + 2) % 3;
    const glm::vec3 min = m_Feet + glm::vec3(-settings.radius,0,-settings.radius);
    const glm::vec3 max = m_Feet + glm::vec3(settings.radius,settings.height,settings.radius);
    float travel = distance;
    bool hit = false;
    for (const Bounds& box : m_Colliders) {
        if (max[other1] <= box.Min[other1] + CollisionEpsilon || min[other1] >= box.Max[other1] - CollisionEpsilon ||
            max[other2] <= box.Min[other2] + CollisionEpsilon || min[other2] >= box.Max[other2] - CollisionEpsilon)
            continue;

        if (distance > 0.0f) {
            const float gap = box.Min[axis] - max[axis];
            if (gap >= -CollisionEpsilon && gap <= travel) {
                travel = std::max(gap, 0.0f);
                hit = true;
            }
        } else {
            const float gap = box.Max[axis] - min[axis];
            if (gap <= CollisionEpsilon && gap >= travel) {
                travel = std::min(gap, 0.0f);
                hit = true;
            }
        }
    }
    m_Feet[axis] += travel;
    return hit;
}

void FirstPersonCharacter::Update(glm::vec3 direction, bool sprint, bool jump, float dt)
{
    if (dt <= 0.0f) return;
    
    const float length = glm::length(direction);
    if (length > 0.0f) direction /= length;
    const glm::vec3 desired = direction * (sprint ? settings.sprint : settings.walk);
    const glm::vec3 change = desired - glm::vec3(m_Velocity.x, 0.0f, m_Velocity.z);
    const float changeLength = glm::length(change);
    const float maxChange = (m_Grounded ? settings.groundAccel : settings.airAccel) * dt;
    if (changeLength > 0.0f) m_Velocity += change * std::min(1.0f, maxChange / changeLength);
    if (jump && m_Grounded) m_Velocity.y = settings.jumpSpeed;
    m_Velocity.y = std::max(-50.0f, m_Velocity.y - settings.gravity * dt);

    if (MoveAxis(0, m_Velocity.x * dt)) m_Velocity.x = 0.0f;
    if (MoveAxis(2, m_Velocity.z * dt)) m_Velocity.z = 0.0f;
    const bool hitVertical = MoveAxis(1, m_Velocity.y * dt);
    m_Grounded = hitVertical && m_Velocity.y < 0.0f;
    if (hitVertical) m_Velocity.y = 0.0f;
    if (terrainHeight && m_Velocity.y <= 0) {
        float ground=terrainHeight(m_Feet.x,m_Feet.z);
        if(m_Feet.y<=ground) { m_Feet.y=ground; m_Velocity.y=0; m_Grounded=true; }
    }
    if (m_Feet.y < m_Spawn.y - 25.0f) Respawn();
}

} // namespace MyEngine
