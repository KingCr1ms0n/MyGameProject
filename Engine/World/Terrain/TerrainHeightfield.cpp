#include "World/Terrain/TerrainHeightfield.h"

namespace Aether::World
{

void TerrainHeightfield::BuildCollisionMesh(
    std::vector<Math::Vector3>& vertices,
    std::vector<uint32_t>& indices) const
{
    vertices.clear();
    indices.clear();
    if (!HasTerrain())
    {
        return;
    }
    const auto& terrain = m_component;
    const uint32_t res = terrain.Resolution;
    const float step = terrain.Spacing();
    vertices.reserve(static_cast<std::size_t>(res) * res);
    indices.reserve(static_cast<std::size_t>(res - 1) * (res - 1) * 6);

    for (uint32_t z = 0; z < res; ++z)
    {
        for (uint32_t x = 0; x < res; ++x)
        {
            const float px = terrain.Origin.X + static_cast<float>(x) * step;
            const float pz = terrain.Origin.Z + static_cast<float>(z) * step;
            vertices.push_back({ px, terrain.HeightAt(px, pz), pz });
        }
    }
    for (uint32_t z = 0; z + 1 < res; ++z)
    {
        for (uint32_t x = 0; x + 1 < res; ++x)
        {
            const uint32_t i00 = z * res + x;
            const uint32_t i10 = i00 + 1;
            const uint32_t i01 = i00 + res;
            const uint32_t i11 = i01 + 1;
            // Left-handed front-facing winding (clockwise in NDC).
            indices.push_back(i00);
            indices.push_back(i01);
            indices.push_back(i10);
            indices.push_back(i10);
            indices.push_back(i01);
            indices.push_back(i11);
        }
    }
}

} // namespace Aether::World
