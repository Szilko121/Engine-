#include "Camera/Camera.hpp"
#include <algorithm>
#include <cmath>

namespace MyEngine
{

Camera::Camera()
{
    UpdateVectors();
}

void Camera::Update(float deltaTime)
{
    const glm::vec3 direction =
        static_cast<float>(m_MoveForward - m_MoveBackward) * m_Forward +
        static_cast<float>(m_MoveRight - m_MoveLeft) * m_Right +
        static_cast<float>(m_MoveUp - m_MoveDown) * m_WorldUp;
    const float length = glm::length(direction);
    if (length > 0.0f)
        m_Position += direction / length * m_MoveSpeed * (m_FastMove ? 3.0f : 1.0f) * deltaTime;
}

void Camera::Look(float dx, float dy)
{
    m_Yaw = std::remainder(m_Yaw + dx * m_MouseSensitivity, 360.0f);
    m_Pitch = std::clamp(m_Pitch - dy * m_MouseSensitivity, -89.0f, 89.0f);
    UpdateVectors();
}

void Camera::Orbit(float dx, float dy)
{
    const auto pivot = m_Position + m_Forward * m_PivotDistance;
    Look(dx, dy);
    m_Position = pivot - m_Forward * m_PivotDistance;
}

void Camera::Pan(float dx, float dy, float viewportHeight)
{
    const float halfHeight = m_Orthographic ? m_OrthoHalfHeight :
        m_PivotDistance * std::tan(glm::radians(m_Fov * 0.5f));
    m_Position += (-dx * m_Right + dy * m_Up) * (2.0f * halfHeight / viewportHeight);
}

void Camera::Zoom(float amount)
{
    const float factor = std::exp(std::clamp(-amount, -5.0f, 5.0f));
    if (m_Orthographic)
        m_OrthoHalfHeight = std::clamp(m_OrthoHalfHeight * factor, 0.05f, 450.0f);
    else {
        const float distance = std::clamp(m_PivotDistance * factor, 0.2f, 800.0f);
        m_Position += (m_PivotDistance - distance) * m_Forward;
        m_PivotDistance = distance;
    }
}

void Camera::Frame(glm::vec3 center, float radius)
{
    const float halfVertical = glm::radians(m_Fov * 0.5f);
    const float halfHorizontal = std::atan(std::tan(halfVertical) * m_Aspect);
    m_PivotDistance = std::max(0.2f, 1.15f * radius / std::sin(std::min(halfVertical, halfHorizontal)));
    m_OrthoHalfHeight = std::max(0.05f, 1.15f * radius / std::min(1.0f, m_Aspect));
    m_Position = center - m_Forward * m_PivotDistance;
}

void Camera::SetView(glm::vec3 position, glm::vec3 forward, float verticalFov)
{
    forward = glm::normalize(forward);
    m_Position = position;
    m_Yaw = glm::degrees(std::atan2(forward.z, forward.x));
    m_Pitch = glm::degrees(std::asin(glm::clamp(forward.y, -1.0f, 1.0f)));
    m_Orthographic = false;
    m_Fov = verticalFov;
    UpdateVectors();
}

void Camera::Align(float yaw, float pitch)
{
    const auto pivot = m_Position + m_Forward * m_PivotDistance;
    m_Yaw = yaw;
    m_Pitch = pitch;
    UpdateVectors();
    m_Position = pivot - m_Forward * m_PivotDistance;
}

void Camera::SetOrthographic(bool enabled)
{
    if (m_Orthographic == enabled)
        return;
    const float tangent = std::tan(glm::radians(m_Fov * 0.5f));
    if (enabled)
        m_OrthoHalfHeight = m_PivotDistance * tangent;
    else {
        const float distance = std::clamp(m_OrthoHalfHeight / tangent, 0.2f, 800.0f);
        m_Position += (m_PivotDistance - distance) * m_Forward;
        m_PivotDistance = distance;
    }
    m_Orthographic = enabled;
}

void Camera::SetMoveSpeed(float speed)
{
    m_MoveSpeed = std::clamp(speed, 0.25f, 50.0f);
}

void Camera::OnMouseMove(float xoffset, float yoffset)
{
    if (!m_RightMouseDown)
        return;

    Look(xoffset, yoffset);
}

void Camera::OnMouseScroll(float yoffset)
{
    m_Fov -= yoffset;
    m_Fov = std::clamp(m_Fov, 20.0f, 90.0f);
}

void Camera::SetAspectRatio(float aspect)
{
    m_Aspect = aspect;
}

void Camera::UpdateVectors()
{
    glm::vec3 front;
    front.x = cos(glm::radians(m_Yaw)) * cos(glm::radians(m_Pitch));
    front.y = sin(glm::radians(m_Pitch));
    front.z = sin(glm::radians(m_Yaw)) * cos(glm::radians(m_Pitch));
    m_Forward = glm::normalize(front);

    m_Right = glm::normalize(glm::cross(m_Forward, m_WorldUp));
    m_Up    = glm::normalize(glm::cross(m_Right, m_Forward));
}

glm::mat4 Camera::GetViewMatrix() const
{
    return glm::lookAt(m_Position, m_Position + m_Forward, m_Up);
}

glm::mat4 Camera::GetProjectionMatrix() const
{
#ifdef MYENGINE_USE_DX12
    if (m_Orthographic) {
        const float halfWidth = m_OrthoHalfHeight * m_Aspect;
        return glm::orthoRH_ZO(-halfWidth, halfWidth, -m_OrthoHalfHeight, m_OrthoHalfHeight, m_Near, m_Far);
    }
    return glm::perspectiveRH_ZO(glm::radians(m_Fov), m_Aspect, m_Near, m_Far);
#else
    return glm::perspective(glm::radians(m_Fov), m_Aspect, m_Near, m_Far);
#endif
}

} // namespace MyEngine
