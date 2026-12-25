#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"

namespace Aether::Renderer
{

// Maximum number of local (point / spot / extra directional) lights evaluated
// per pixel by PBR.hlsl. Kept as a compile-time constant so the HLSL cbuffer
// layout and CPU-side FrameConstants stay in sync.
inline constexpr uint32_t kMaxLights = 8;

enum class LightType : uint32_t
{
    Directional = 0,
    Point = 1,
    Spot = 2
};

// Authoring-friendly light description. Directions are world-space travel
// directions (from the light toward the scene), matching the engine's existing
// directional light convention. Cone angles are in degrees.
struct Light
{
    LightType Type = LightType::Point;
    Math::Vector3 Position = Math::Vector3::Zero();
    Math::Vector3 Direction = { 0.0f, 0.0f, 1.0f };
    Math::Vector3 Color = Math::Vector3::One();
    float Intensity = 1.0f;
    float Range = 10.0f;          // point / spot: hard cutoff distance
    float InnerConeAngle = 25.0f; // spot: degrees from cone axis
    float OuterConeAngle = 45.0f; // spot: degrees from cone axis

    static Light MakeDirectional(
        const Math::Vector3& direction,
        const Math::Vector3& color = Math::Vector3::One(),
        float intensity = 1.0f)
    {
        Light light;
        light.Type = LightType::Directional;
        light.Direction = direction.Normalize();
        light.Color = color;
        light.Intensity = intensity;
        return light;
    }

    static Light MakePoint(
        const Math::Vector3& position,
        const Math::Vector3& color = Math::Vector3::One(),
        float intensity = 1.0f,
        float range = 10.0f)
    {
        Light light;
        light.Type = LightType::Point;
        light.Position = position;
        light.Color = color;
        light.Intensity = intensity;
        light.Range = range;
        return light;
    }

    static Light MakeSpot(
        const Math::Vector3& position,
        const Math::Vector3& direction,
        const Math::Vector3& color = Math::Vector3::One(),
        float intensity = 1.0f,
        float range = 12.0f,
        float innerConeAngle = 25.0f,
        float outerConeAngle = 45.0f)
    {
        Light light;
        light.Type = LightType::Spot;
        light.Position = position;
        light.Direction = direction.Normalize();
        light.Color = color;
        light.Intensity = intensity;
        light.Range = range;
        light.InnerConeAngle = innerConeAngle;
        light.OuterConeAngle = outerConeAngle;
        return light;
    }
};

// GPU layout of a single light in FrameConstants.g_Lights (64 bytes).
// Matches `struct LightData` in PBR.hlsl exactly.
struct LightData
{
    Math::Vector4 PositionAndType;   // xyz = world position, w = LightType
    Math::Vector4 Direction;         // xyz = normalized travel direction (directional / spot)
    Math::Vector4 ColorAndIntensity; // rgb = linear color, w = intensity
    Math::Vector4 Params;            // x = range, y = cos(inner), z = cos(outer), w = unused
};
static_assert(sizeof(LightData) == 64, "LightData layout mismatch");

inline LightData PackLightData(const Light& light)
{
    LightData data{};
    data.PositionAndType = { light.Position.X, light.Position.Y, light.Position.Z,
                             static_cast<float>(light.Type) };
    const Math::Vector3 direction = light.Direction.Normalize();
    data.Direction = { direction.X, direction.Y, direction.Z, 0.0f };
    data.ColorAndIntensity = { light.Color.X, light.Color.Y, light.Color.Z,
                               light.Intensity };
    const float inner = std::cos(Math::DegreesToRadians(
        Math::Clamp(light.InnerConeAngle, 0.0f, 89.0f)));
    const float outer = std::cos(Math::DegreesToRadians(
        Math::Clamp(light.OuterConeAngle, 0.0f, 89.0f)));
    data.Params = { light.Range, inner, outer, 0.0f };
    return data;
}

} // namespace Aether::Renderer
