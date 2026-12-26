#pragma once

#include "Core/Math/Vector3.h"

namespace Aether::Scene
{

struct LightComponent
{
    enum class Type : uint8_t { Directional = 0, Point = 1, Spot = 2 };

    Type LightType = Type::Directional;
    Math::Vector3 Color = { 1.0f, 1.0f, 1.0f };
    float Intensity = 1.0f;
    float Range = 25.0f;
    float InnerConeAngle = Math::DegreesToRadians(25.0f);
    float OuterConeAngle = Math::DegreesToRadians(40.0f);
    bool CastShadow = true;

    // For directional lights, direction is the local forward (+Z) rotated by
    // the entity's TransformComponent; for point/spot lights, position comes
    // from the entity's world translation.
    Math::Vector3 GetDirection(const Math::Matrix4x4& worldMatrix) const noexcept
    {
        return Math::Vector3(worldMatrix.At(2, 0), worldMatrix.At(2, 1), worldMatrix.At(2, 2)).Normalize();
    }
};

} // namespace Aether::Scene
