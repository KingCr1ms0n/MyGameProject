#pragma once

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"
#include "Scene/EntityId.h"

namespace Aether::Scene
{

// Local TRS + parent hierarchy with a cached world matrix.
// Rotation is Euler angles in radians (X, Y, Z), applied Z -> Y -> X before
// translation, matching the engine's left-handed row-vector convention.
struct TransformComponent
{
    EntityId Parent = EntityId::Invalid();
    Math::Vector3 Position{};
    Math::Vector3 Rotation{};
    Math::Vector3 Scale = Math::Vector3::One();

    bool WorldDirty = true;
    bool UseCustomLocalMatrix = false;
    Math::Matrix4x4 CustomLocalMatrix = Math::Matrix4x4::Identity();
    Math::Matrix4x4 LocalMatrix = Math::Matrix4x4::Identity();
    Math::Matrix4x4 WorldMatrix = Math::Matrix4x4::Identity();

    Math::Matrix4x4 ComputeLocalMatrix() const noexcept
    {
        if (UseCustomLocalMatrix)
        {
            return CustomLocalMatrix;
        }
        return Math::Matrix4x4::Scaling(Scale) *
               Math::Matrix4x4::RotationZ(Rotation.Z) *
               Math::Matrix4x4::RotationY(Rotation.Y) *
               Math::Matrix4x4::RotationX(Rotation.X) *
               Math::Matrix4x4::Translation(Position);
    }

    void RefreshLocal() noexcept
    {
        LocalMatrix = ComputeLocalMatrix();
        WorldDirty = true;
    }

    void MarkDirty() noexcept { WorldDirty = true; }
};

} // namespace Aether::Scene
