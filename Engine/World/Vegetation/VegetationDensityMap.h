#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Vegetation/VegetationTypes.h"

namespace Aether::World
{

// Bilinear density field in [0, 1] over a square world region.
class VegetationDensityMap
{
public:
    bool Initialize(uint32_t resolution, float worldSize, VegetationBiome biome,
        uint32_t seed = 1337u);
    void Clear() noexcept;

    bool IsValid() const noexcept
    {
        return m_resolution >= 2u && m_worldSize > 0.0f &&
            m_values.size() == static_cast<std::size_t>(m_resolution) * m_resolution;
    }
    uint32_t GetResolution() const noexcept { return m_resolution; }
    float GetWorldSize() const noexcept { return m_worldSize; }
    VegetationBiome GetBiome() const noexcept { return m_biome; }

    float Sample(float x, float z) const noexcept;
    void Set(uint32_t x, uint32_t z, float value) noexcept;
    float At(uint32_t x, uint32_t z) const noexcept;

    // World coordinate of density-map cell (0, 0); defaults to (0, 0).
    void SetOrigin(float originX, float originZ) noexcept
    {
        m_originX = originX;
        m_originZ = originZ;
    }
    float GetOriginX() const noexcept { return m_originX; }
    float GetOriginZ() const noexcept { return m_originZ; }

private:
    uint32_t m_resolution = 0;
    float m_worldSize = 0.0f;
    float m_originX = 0.0f;
    float m_originZ = 0.0f;
    VegetationBiome m_biome = VegetationBiome::Grassland;
    std::vector<float> m_values;
};

} // namespace Aether::World
