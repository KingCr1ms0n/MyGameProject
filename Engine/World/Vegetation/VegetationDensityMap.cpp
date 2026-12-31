#include "World/Vegetation/VegetationDensityMap.h"

#include <algorithm>
#include <cmath>

namespace Aether::World
{

namespace
{

uint32_t Hash2D(uint32_t x, uint32_t z, uint32_t seed) noexcept
{
    uint32_t h = seed ^ (x * 0x9E3779B1u) ^ (z * 0x85EBCA77u);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

float HashUnit(uint32_t x, uint32_t z, uint32_t seed) noexcept
{
    return static_cast<float>(Hash2D(x, z, seed) & 0x00FFFFFFu) / 16777215.0f;
}

} // namespace

bool VegetationDensityMap::Initialize(uint32_t resolution, float worldSize,
    VegetationBiome biome, uint32_t seed)
{
    if (resolution < 2u || worldSize <= 0.0f)
    {
        Clear();
        return false;
    }
    m_resolution = resolution;
    m_worldSize = worldSize;
    m_biome = biome;
    m_values.assign(static_cast<std::size_t>(resolution) * resolution, 0.0f);
    const float inv = 1.0f / static_cast<float>(resolution - 1u);
    for (uint32_t z = 0; z < resolution; ++z)
    {
        for (uint32_t x = 0; x < resolution; ++x)
        {
            const float u = static_cast<float>(x) * inv;
            const float v = static_cast<float>(z) * inv;
            float density = 0.5f + 0.25f * std::sin(u * 6.2831853f + seed * 0.001f) *
                std::cos(v * 6.2831853f - seed * 0.0007f);
            switch (biome)
            {
            case VegetationBiome::Grassland:
                density = 0.55f + 0.35f * std::sin(u * 4.0f) * std::cos(v * 4.0f);
                break;
            case VegetationBiome::Forest:
                density = 0.75f + 0.20f * std::cos(u * 5.0f + v * 3.0f);
                break;
            case VegetationBiome::Alpine:
                density = 0.20f + 0.15f * HashUnit(x, z, seed);
                break;
            case VegetationBiome::Wetland:
                density = 0.45f + 0.40f * std::sin((u + v) * 7.0f);
                break;
            case VegetationBiome::Desert:
                density = 0.10f + 0.12f * HashUnit(x, z, seed);
                break;
            default:
                break;
            }
            density += (HashUnit(x, z, seed + 17u) - 0.5f) * 0.08f;
            Set(x, z, std::clamp(density, 0.0f, 1.0f));
        }
    }
    return true;
}

void VegetationDensityMap::Clear() noexcept
{
    m_resolution = 0;
    m_worldSize = 0.0f;
    m_originX = 0.0f;
    m_originZ = 0.0f;
    m_biome = VegetationBiome::Grassland;
    m_values.clear();
}

void VegetationDensityMap::Set(uint32_t x, uint32_t z, float value) noexcept
{
    if (x >= m_resolution || z >= m_resolution) return;
    m_values[static_cast<std::size_t>(z) * m_resolution + x] = std::clamp(value, 0.0f, 1.0f);
}

float VegetationDensityMap::At(uint32_t x, uint32_t z) const noexcept
{
    if (x >= m_resolution || z >= m_resolution) return 0.0f;
    return m_values[static_cast<std::size_t>(z) * m_resolution + x];
}

float VegetationDensityMap::Sample(float x, float z) const noexcept
{
    if (!IsValid()) return 0.0f;
    const float gx = std::clamp((x - m_originX) / m_worldSize, 0.0f, 1.0f) * (m_resolution - 1u);
    const float gz = std::clamp((z - m_originZ) / m_worldSize, 0.0f, 1.0f) * (m_resolution - 1u);
    const uint32_t x0 = static_cast<uint32_t>(gx);
    const uint32_t z0 = static_cast<uint32_t>(gz);
    const uint32_t x1 = std::min(x0 + 1u, m_resolution - 1u);
    const uint32_t z1 = std::min(z0 + 1u, m_resolution - 1u);
    const float tx = gx - static_cast<float>(x0);
    const float tz = gz - static_cast<float>(z0);
    const float a = At(x0, z0) * (1.0f - tx) + At(x1, z0) * tx;
    const float b = At(x0, z1) * (1.0f - tx) + At(x1, z1) * tx;
    return a * (1.0f - tz) + b * tz;
}

} // namespace Aether::World
