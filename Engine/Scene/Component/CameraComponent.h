#pragma once

#include "Core/Math/Matrix4x4.h"

namespace Aether::Scene
{

struct CameraComponent
{
    enum class Projection : uint8_t { Perspective, Orthographic };

    Projection Type = Projection::Perspective;
    float FieldOfViewY = Math::DegreesToRadians(60.0f);
    float NearPlane = 0.1f;
    float FarPlane = 1000.0f;
    float AspectRatio = 16.0f / 9.0f;
    float OrthographicWidth = 20.0f;
    bool Active = true;

    Math::Matrix4x4 GetProjectionMatrix() const noexcept
    {
        if (Type == Projection::Orthographic)
        {
            const float height = OrthographicWidth / (AspectRatio > 1e-4f ? AspectRatio : 1.0f);
            return Math::Matrix4x4::OrthographicLH(
                OrthographicWidth, height, NearPlane, FarPlane);
        }
        return Math::Matrix4x4::PerspectiveLH(FieldOfViewY, AspectRatio, NearPlane, FarPlane);
    }
};

} // namespace Aether::Scene
