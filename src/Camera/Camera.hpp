/**
 * @file Camera.hpp
 * @brief Free-look camera (Unreal-style WASD + right mouse look)
 */

#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace MyEngine
{

class Camera
{
public:
    Camera();

    void Update(float deltaTime);
    void OnMouseMove(float xoffset, float yoffset);
    void OnMouseScroll(float yoffset);
    void SetAspectRatio(float aspect);
    void Look(float dx, float dy);
    void Orbit(float dx, float dy);
    void Pan(float dx, float dy, float viewportHeight);
    void Zoom(float amount);
    void Frame(glm::vec3 center, float radius);
    void Align(float yaw, float pitch);
    void SetView(glm::vec3 position, glm::vec3 forward, float verticalFov);
    void SetPosition(glm::vec3 position) { m_Position = position; }
    void SetOrthographic(bool enabled);
    bool IsOrthographic() const { return m_Orthographic; }
    float GetMoveSpeed() const { return m_MoveSpeed; }
    void SetMoveSpeed(float speed);
    void SetFastMove(bool fast) { m_FastMove = fast; }

    // Input state (set from Application / Editor)
    void SetMoveForward(bool v)  { m_MoveForward  = v; }
    void SetMoveBackward(bool v) { m_MoveBackward = v; }
    void SetMoveLeft(bool v)     { m_MoveLeft     = v; }
    void SetMoveRight(bool v)    { m_MoveRight    = v; }
    void SetMoveUp(bool v)       { m_MoveUp       = v; }
    void SetMoveDown(bool v)     { m_MoveDown     = v; }
    void SetRightMouseDown(bool v) { m_RightMouseDown = v; }

    glm::mat4 GetViewMatrix() const;
    glm::mat4 GetProjectionMatrix() const;
    glm::vec3 GetPosition() const { return m_Position; }
    glm::vec3 GetForward() const  { return m_Forward; }
    float GetFov() const { return m_Fov; }

    float GetYaw()   const { return m_Yaw; }
    float GetPitch() const { return m_Pitch; }

private:
    void UpdateVectors();

#ifdef MYENGINE_USE_DX12
    glm::vec3 m_Position{0.0f, 2.6f, 6.0f};
#else
    glm::vec3 m_Position{0.0f, 2.0f, 5.0f};
#endif
    glm::vec3 m_Forward{0.0f, 0.0f, -1.0f};
    glm::vec3 m_Up{0.0f, 1.0f, 0.0f};
    glm::vec3 m_Right{1.0f, 0.0f, 0.0f};
    glm::vec3 m_WorldUp{0.0f, 1.0f, 0.0f};

    float m_Yaw   = -90.0f;
#ifdef MYENGINE_USE_DX12
    float m_Pitch = -17.0f;
#else
    float m_Pitch = 0.0f;
#endif
    float m_Fov   = 60.0f;
    float m_Aspect = 16.0f / 9.0f;
    float m_Near  = 0.1f;
    float m_Far   = 1000.0f;

    float m_MoveSpeed = 5.0f;
    float m_MouseSensitivity = 0.12f;
    float m_PivotDistance = 6.0f;
    float m_OrthoHalfHeight = 3.5f;
    bool m_Orthographic = false;
    bool m_FastMove = false;

    bool m_MoveForward = false;
    bool m_MoveBackward = false;
    bool m_MoveLeft = false;
    bool m_MoveRight = false;
    bool m_MoveUp = false;
    bool m_MoveDown = false;
    bool m_RightMouseDown = false;
};

} // namespace MyEngine
