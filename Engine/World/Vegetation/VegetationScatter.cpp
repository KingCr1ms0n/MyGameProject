#include "World/Vegetation/VegetationScatter.h"

#include "World/Vegetation/VegetationDensityMap.h"

#include <algorithm>
#include <cmath>

namespace Aether::World
{

namespace
{

uint32_t HashUint(uint32_t value) noexcept
{
    value ^= value >> 16;
    value *= 0x7FEB352Du;
    value ^= value >> 15;
    value *= 0x846CA68Bu;
    value ^= value >> 16;
    return value;
}

uint32_t HashCell(uint32_t seed, int32_t cellX, int32_t cellZ,
    uint32_t attempt, uint32_t speciesIndex) noexcept
{
    uint32_t h = seed ^ (static_cast<uint32_t>(cellX) * 0x9E3779B1u) ^
        (static_cast<uint32_t>(cellZ) * 0x85EBCA77u) ^
        (attempt * 0xC2B2AE3Du) ^ (speciesIndex * 0x27D4EB2Fu);
    return HashUint(h);
}

float UnitRandom(uint32_t hash) noexcept
{
    return static_cast<float>(hash & 0x00FFFFFFu) / 16777215.0f;
}

} // namespace

void VegetationScatter::ScatterCell(const ITerrainQuery& terrain,
    int32_t cellX, int32_t cellZ, float cellSize,
    const std::vector<VegetationSpecies>& species,
    const VegetationScatterConfig& config,
    std::vector<VegetationInstance>& outInstances)
{
    if (!terrain.HasTerrain() || cellSize <= 0.0f || species.empty())
    {
        return;
    }
    const float originX = static_cast<float>(cellX) * cellSize;
    const float originZ = static_cast<float>(cellZ) * cellSize;
    const uint32_t attempts = std::max(1u, config.AttemptsPerCell);
    for (uint32_t s = 0; s < static_cast<uint32_t>(species.size()); ++s)
    {
        const VegetationSpecies& spec = species[s];
        for (uint32_t attempt = 0; attempt < attempts; ++attempt)
        {
            const uint32_t h0 = HashCell(config.Seed, cellX, cellZ, attempt, s);
            const uint32_t h1 = HashCell(h0, cellX, cellZ, attempt + 31u, s + 7u);
            const uint32_t h2 = HashCell(h1, cellX, cellZ, attempt + 67u, s + 13u);
            const uint32_t h3 = HashCell(h2, cellX, cellZ, attempt + 97u, s + 19u);
            const float x = originX + UnitRandom(h0) * cellSize;
            const float z = originZ + UnitRandom(h1) * cellSize;
            const float density = config.DensityMap
                ? config.DensityMap->Sample(x, z) : 1.0f;
            const float probability = std::clamp(
                spec.Density * density * config.DensityScale, 0.0f, 1.0f);
            if (UnitRandom(h2) >= probability)
            {
                continue;
            }
            const float height = terrain.HeightAt(x, z);
            if (height < spec.MinHeight || height > spec.MaxHeight)
            {
                continue;
            }
            const Math::Vector3 normal = terrain.NormalAt(x, z);
            if (ComputeSlopeDegrees(normal) > spec.MaxSlopeDegrees)
            {
                continue;
            }
            VegetationInstance instance;
            instance.Position = { x, height, z };
            instance.Yaw = UnitRandom(h2) * 6.2831853f;
            instance.Scale = spec.ScaleMin +
                (spec.ScaleMax - spec.ScaleMin) * UnitRandom(h3);
            instance.WindPhase = UnitRandom(h1) * 6.2831853f;
            instance.SpeciesIndex = s;
            instance.Collidable = spec.Collidable;
            instance.Interactable = spec.Interactable;
            outInstances.push_back(instance);
        }
    }
}

float VegetationScatter::ComputeLodAlpha(
    float distance, float lodNear, float lodFar) noexcept
{
    if (lodFar <= lodNear) return distance <= lodNear ? 1.0f : 0.0f;
    if (distance <= lodNear) return 1.0f;
    if (distance >= lodFar) return 0.0f;
    return 1.0f - (distance - lodNear) / (lodFar - lodNear);
}

uint32_t VegetationScatter::SelectLodLevel(
    float distance, float lodNear, float lodFar) noexcept
{
    const float mid = (lodNear + lodFar) * 0.5f;
    return distance <= mid ? 0u : 1u;
}

float VegetationScatter::ComputeSlopeDegrees(const Math::Vector3& normal) noexcept
{
    const float ny = std::clamp(normal.Y, -1.0f, 1.0f);
    return std::acos(ny) * (180.0f / 3.14159265358979323846f);
}

Math::Vector3 VegetationScatter::ComputeWindOffset(const Math::Vector3& worldPosition,
    float phase, float speciesWindStrength, const VegetationWindParams& params) noexcept
{
    const float wave = std::sin(params.TimeSeconds * params.Frequency + phase +
        (worldPosition.X * params.Direction.X + worldPosition.Z * params.Direction.Z) * 0.1f);
    const float amplitude = wave * params.Strength * speciesWindStrength;
    return { params.Direction.X * amplitude, 0.0f, params.Direction.Z * amplitude };
}

} // namespace Aether::World
