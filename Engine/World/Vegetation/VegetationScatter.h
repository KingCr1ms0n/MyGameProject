#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Vegetation/VegetationDensityMap.h"
#include "World/Vegetation/VegetationTypes.h"

namespace Aether::World
{

struct VegetationScatterConfig
{
    uint32_t Seed = 4242u;
    uint32_t AttemptsPerCell = 16u;
    float DensityScale = 1.0f;
    const VegetationDensityMap* DensityMap = nullptr;
};

class VegetationScatter
{
public:
    // Deterministic Poisson-like jittered scatter for a single Cell. Same
    // (seed, cellCoord, attempt, species) always yields the same placement.
    static void ScatterCell(const ITerrainQuery& terrain,
        int32_t cellX, int32_t cellZ, float cellSize,
        const std::vector<VegetationSpecies>& species,
        const VegetationScatterConfig& config,
        std::vector<VegetationInstance>& outInstances);

    // Continuous monotonic crossfade weight: 1 = full detail, 0 = coarse.
    static float ComputeLodAlpha(float distance, float lodNear, float lodFar) noexcept;
    static uint32_t SelectLodLevel(float distance, float lodNear, float lodFar) noexcept;
    static float ComputeSlopeDegrees(const Math::Vector3& normal) noexcept;

    // CPU equivalent of Vegetation.hlsl wind displacement for unit tests.
    static Math::Vector3 ComputeWindOffset(const Math::Vector3& worldPosition,
        float phase, float speciesWindStrength, const VegetationWindParams& params) noexcept;
};

} // namespace Aether::World
