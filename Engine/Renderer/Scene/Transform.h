#pragma once

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"

namespace Aether::Renderer
{

// Local TRS transform with optional parent hierarchy.
// Rotation is Euler angles in radians (X, Y, Z) applied in Z -> Y -> X order
// before translation, using the engine's left-handed row-vector convention.
class Transform
{
public:
    Math::Vector3 Position{};
    Math::Vector3 Rotation{};
    Math::Vector3 Scale = Math::Vector3::One();

    void SetParent(const Transform* parent) noexcept { m_parent = parent; }
    const Transform* GetParent() const noexcept { return m_parent; }

    Math::Matrix4x4 GetLocalMatrix() const noexcept
    {
        return Math::Matrix4x4::Scaling(Scale) *
               Math::Matrix4x4::RotationZ(Rotation.Z) *
               Math::Matrix4x4::RotationY(Rotation.Y) *
               Math::Matrix4x4::RotationX(Rotation.X) *
               Math::Matrix4x4::Translation(Position);
    }

    Math::Matrix4x4 GetWorldMatrix() const noexcept
    {
        const Math::Matrix4x4 local = GetLocalMatrix();
        return m_parent ? (local * m_parent->GetWorldMatrix()) : local;
    }

    Math::Matrix4x4 GetNormalMatrix() const noexcept
    {
        return GetWorldMatrix().NormalMatrix();
    }

private:
    const Transform* m_parent = nullptr;
};

} // namespace Aether::Renderer
