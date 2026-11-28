#pragma once

#include <glm/glm.hpp>
#include <vector>
#include <functional>
#include <algorithm>

namespace MyEngine
{

class Scene;

class FirstPersonCharacter
{
public:
    struct Settings {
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
    } settings;
    struct Bounds { glm::vec3 Min, Max; };
    void Reset(glm::vec3 spawn, std::vector<Bounds> boxes) {
        m_Spawn = spawn;
        m_Colliders = std::move(boxes);
        Respawn();
    }
    std::function<float(float,float)> terrainHeight;
    glm::vec3 Feet() const { return m_Feet; }
    void Reset(const Scene& scene);
    void Update(glm::vec3 direction, bool sprint, bool jump, float dt);
    glm::vec3 GetEyePosition() const { return m_Feet + glm::vec3(0.0f, std::min(settings.eye,settings.height), 0.0f); }

private:
    void Respawn();
    bool MoveAxis(int axis, float distance);

    std::vector<Bounds> m_Colliders;
    glm::vec3 m_Spawn{}, m_Feet{}, m_Velocity{};
    bool m_Grounded = false;
};

} // namespace MyEngine
