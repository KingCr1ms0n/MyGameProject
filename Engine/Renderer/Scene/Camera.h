#pragma once

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/MathUtils.h"
#include "Core/Math/Vector2.h"
#include "Core/Math/Vector3.h"
#include "Platform/Windows/Input/WindowsInput.h"

namespace Aether::Renderer
{

class Camera
{
public:
    Math::Vector3 Position{ 0.0f, 0.0f, -5.0f };
    float Yaw = 0.0f;   // radians around Y (0 = looking along +Z)
    float Pitch = 0.0f; // radians, positive = looking up
    float FovY = Math::kPi / 4.0f;
    float NearZ = 0.1f;
    float FarZ = 100.0f;
    float Aspect = 16.0f / 9.0f;
    // Optional sub-pixel NDC offset for TAA jitter (0 disables jitter).
    Math::Vector2 Jitter{ 0.0f, 0.0f };

    void SetAspect(float aspect) noexcept { Aspect = aspect > 0.0f ? aspect : 1.0f; }
    void LookAt(const Math::Vector3& target) noexcept;

    Math::Vector3 GetForwardVector() const noexcept;
    Math::Vector3 GetRightVector() const noexcept;
    Math::Vector3 GetUpVector() const noexcept;

    void MoveForward(float amount) noexcept { Position += GetForwardVector() * amount; }
    void MoveRight(float amount) noexcept { Position += GetRightVector() * amount; }
    void MoveUp(float amount) noexcept { Position += Math::Vector3::UnitY() * amount; }

    // WASD/QE translation + mouse-look (right mouse button drag or free look).
    void ApplyInput(
        const Input::WindowsInput& input,
        float deltaTime,
        float moveSpeed = 4.0f,
        float lookSpeed = 0.003f) noexcept;

    Math::Matrix4x4 GetViewMatrix() const noexcept
    {
        return Math::Matrix4x4::LookAtLH(
            Position, Position + GetForwardVector(), Math::Vector3::UnitY());
    }

    Math::Matrix4x4 GetProjectionMatrix() const noexcept
    {
        Math::Matrix4x4 projection =
            Math::Matrix4x4::PerspectiveLH(FovY, Aspect, NearZ, FarZ);
        projection.At(3, 0) = Jitter.X;
        projection.At(3, 1) = Jitter.Y;
        return projection;
    }

    Math::Matrix4x4 GetViewProjectionMatrix() const noexcept
    {
        return GetViewMatrix() * GetProjectionMatrix();
    }
};

} // namespace Aether::Renderer
