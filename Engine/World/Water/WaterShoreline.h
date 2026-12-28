#pragma once

#include "World/Terrain/ITerrainQuery.h"
#include "World/Water/WaterTypes.h"

namespace Aether::World
{

// OW-014: shoreline / depth classification against the OW-010 frozen terrain
// contract. All depths are positive when the terrain lies below the surface.
class WaterShoreline
{
public:
    static float DepthAt(
        float x, float z, float waterLevel, const ITerrainQuery& terrain) noexcept;

    static bool IsUnderwater(
        float x, float z, float waterLevel, const ITerrainQuery& terrain) noexcept;

    static bool IsShoreline(
        float x, float z, float waterLevel, const ITerrainQuery& terrain,
        float foamWidth) noexcept;

    // Combines shallow shoreline foam with wave-crest steepness foam.
    static float FoamWeight(
        float depth, float foamWidth, float crestSteepness) noexcept;

    // 0 at the waterline, 1 at or below shallowDepth (drives shallow/deep tint).
    static float DepthTintFactor(float depth, float shallowDepth) noexcept;
};

} // namespace Aether::World
