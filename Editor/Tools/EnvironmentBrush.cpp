#include "Editor/Tools/EnvironmentBrush.h"

#include <algorithm>
#include <cmath>

namespace Aether::Editor
{

float EnvironmentBrush::FalloffWeight(
    float distance, float radius, BrushFalloff falloff) noexcept
{
    if (radius <= 0.0f || distance >= radius) return 0.0f;
    switch (falloff)
    {
    case BrushFalloff::Constant:
        return 1.0f;
    case BrushFalloff::Linear:
        return 1.0f - distance / radius;
    case BrushFalloff::Smooth:
    {
        const float t = 1.0f - distance / radius;
        return t * t * (3.0f - 2.0f * t);
    }
    default:
        return 0.0f;
    }
}

std::pair<int32_t, int32_t> EnvironmentBrush::IndexRange(
    float lo, float hi, float spacing, uint32_t resolution) noexcept
{
    if (spacing <= 0.0f || resolution < 2u) return { 1, 0 };
    const float maxIndex = static_cast<float>(resolution - 1u);
    const int32_t a = static_cast<int32_t>(
        std::clamp(std::ceil(lo / spacing), 0.0f, maxIndex));
    const int32_t b = static_cast<int32_t>(
        std::clamp(std::floor(hi / spacing), 0.0f, maxIndex));
    return a <= b ? std::make_pair(a, b) : std::make_pair(1, 0);
}

void EnvironmentBrush::ForEachGridSample(
    float centerX, float centerZ,
    const EnvironmentBrushSettings& settings,
    uint32_t resolution, float worldSize,
    const Math::Vector3& origin,
    const GridVisitor& visitor)
{
    if (!visitor || resolution < 2u || worldSize <= 0.0f || settings.Radius <= 0.0f)
    {
        return;
    }
    const float spacing = worldSize / static_cast<float>(resolution - 1u);
    const float radius = settings.Radius;
    const auto [x0, x1] = IndexRange(
        centerX - origin.X - radius, centerX - origin.X + radius, spacing, resolution);
    const auto [z0, z1] = IndexRange(
        centerZ - origin.Z - radius, centerZ - origin.Z + radius, spacing, resolution);
    for (int32_t z = z0; z <= z1; ++z)
    {
        const float pz = static_cast<float>(z) * spacing + origin.Z;
        const float dz = pz - centerZ;
        for (int32_t x = x0; x <= x1; ++x)
        {
            const float px = static_cast<float>(x) * spacing + origin.X;
            const float dx = px - centerX;
            const float distance = settings.Shape == BrushShape::Square
                ? std::max(std::fabs(dx), std::fabs(dz))
                : std::sqrt(dx * dx + dz * dz);
            const float weight = FalloffWeight(distance, radius, settings.Falloff);
            if (weight > 0.0f)
            {
                visitor(static_cast<uint32_t>(x), static_cast<uint32_t>(z), weight);
            }
        }
    }
}

std::size_t EnvironmentBrush::CountAffectedSamples(
    float centerX, float centerZ,
    const EnvironmentBrushSettings& settings,
    uint32_t resolution, float worldSize,
    const Math::Vector3& origin)
{
    std::size_t count = 0;
    ForEachGridSample(centerX, centerZ, settings, resolution, worldSize, origin,
        [&count](uint32_t, uint32_t, float) { ++count; });
    return count;
}

} // namespace Aether::Editor
