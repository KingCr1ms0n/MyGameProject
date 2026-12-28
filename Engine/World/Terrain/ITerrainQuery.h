#pragma once

#include <cstdint>

#include "Core/Math/Vector3.h"

namespace Aether::World
{

// OW-010 frozen contract: shared height/surface query interface consumed by
// OW-011 (Terrain Chunk LOD), OW-013 (Vegetation scattering), OW-014 (Water
// shoreline), OW-015 (Road conformance), OW-016 (Character ground) and
// OW-017 (NavMesh voxelization). Coordinates are world/local XZ in meters.
class ITerrainQuery
{
public:
    virtual ~ITerrainQuery() = default;

    virtual float HeightAt(float x, float z) const noexcept = 0;
    virtual Math::Vector3 NormalAt(float x, float z) const noexcept = 0;

    // Writes up to maxLayers normalized material weights (sum ~= 1.0) and
    // returns the number of layers written. outWeights may be nullptr.
    virtual uint32_t LayerAt(
        float x, float z, float* outWeights, uint32_t maxLayers) const noexcept = 0;

    virtual bool HasTerrain() const noexcept = 0;
};

} // namespace Aether::World
