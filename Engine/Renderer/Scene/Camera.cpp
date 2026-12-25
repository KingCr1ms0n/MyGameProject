#include "Renderer/Scene/Camera.h"

#include <cmath>

namespace Aether::Renderer
{

void Camera::LookAt(const Math::Vector3& target) noexcept
{
    const Math::Vector3 direction = (target - Position).Normalize();
    Yaw = std::atan2(direction.X, direction.Z);
    Pitch = std::asin(Math::Clamp(direction.Y, -1.0f, 1.0f));
}

Math::Vector3 Camera::GetForwardVector() const noexcept
{
    const float cp = std::cos(Pitch);
    return {
        cp * std::sin(Yaw),
        std::sin(Pitch),
        cp * std::cos(Yaw)
    };
}

Math::Vector3 Camera::GetRightVector() const noexcept
{
    return Math::Vector3::UnitY().Cross(GetForwardVector()).Normalize();
}

Math::Vector3 Camera::GetUpVector() const noexcept
{
    return GetForwardVector().Cross(GetRightVector()).Normalize();
}

void Camera::ApplyInput(
    const Input::WindowsInput& input,
    float deltaTime,
    float moveSpeed,
    float lookSpeed) noexcept
{
    // Virtual-key codes: W=0x57, A=0x41, S=0x53, D=0x44, Q=0x51, E=0x45,
    // arrow keys = 0x25..0x28.
    constexpr uint32_t keyW = 0x57, keyA = 0x41, keyS = 0x53, keyD = 0x44;
    constexpr uint32_t keyQ = 0x51, keyE = 0x45;
    constexpr uint32_t keyLeft = 0x25, keyUp = 0x26, keyRight = 0x27, keyDown = 0x28;

    if (input.IsKeyDown(keyW) || input.IsKeyDown(keyUp)) MoveForward(moveSpeed * deltaTime);
    if (input.IsKeyDown(keyS) || input.IsKeyDown(keyDown)) MoveForward(-moveSpeed * deltaTime);
    if (input.IsKeyDown(keyD) || input.IsKeyDown(keyRight)) MoveRight(moveSpeed * deltaTime);
    if (input.IsKeyDown(keyA) || input.IsKeyDown(keyLeft)) MoveRight(-moveSpeed * deltaTime);
    if (input.IsKeyDown(keyE)) MoveUp(moveSpeed * deltaTime);
    if (input.IsKeyDown(keyQ)) MoveUp(-moveSpeed * deltaTime);

    // Mouse look with right button held, or arrow-independent free look for
    // quick inspection without capturing the cursor.
    if (input.IsMouseButtonDown(1) || input.IsMouseButtonDown(0))
    {
        Yaw += static_cast<float>(input.GetMouseDeltaX()) * lookSpeed;
        Pitch -= static_cast<float>(input.GetMouseDeltaY()) * lookSpeed;
        Pitch = Math::Clamp(Pitch, -Math::kHalfPi + 0.01f, Math::kHalfPi - 0.01f);
    }
}

} // namespace Aether::Renderer
