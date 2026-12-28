#include "World/Water/WaterShoreline.h"

#include <algorithm>

namespace Aether::World
{

float WaterShoreline::DepthAt(
    float x, float z, float waterLevel, const ITerrainQuery& terrain) noexcept
{
    return waterLevel - terrain.HeightAt(x, z);
}

bool WaterShoreline::IsUnderwater(
    float x, float z, float waterLevel, const ITerrainQuery& terrain) noexcept
{
    return DepthAt(x, z, waterLevel, terrain) > 0.0f;
}

bool WaterShoreline::IsShoreline(
    float x, float z, float waterLevel, const ITerrainQuery& terrain,
    float foamWidth) noexcept
{
    const float depth = DepthAt(x, z, waterLevel, terrain);
    return depth > 0.0f && depth <= std::max(foamWidth, 0.001f);
}

float WaterShoreline::FoamWeight(
    float depth, float foamWidth, float crestSteepness) noexcept
{
    const float width = std::max(foamWidth, 0.001f);
    const float shore = depth <= 0.0f ? 1.0f
        : std::clamp(1.0f - depth / width, 0.0f, 1.0f);
    const float crest = std::clamp((crestSteepness - 0.55f) / 0.45f, 0.0f, 1.0f);
    return std::clamp(std::max(shore * shore, crest * 0.65f), 0.0f, 1.0f);
}

float WaterShoreline::DepthTintFactor(float depth, float shallowDepth) noexcept
{
    return std::clamp(depth / std::max(shallowDepth, 0.001f), 0.0f, 1.0f);
}

} // namespace Aether::World
