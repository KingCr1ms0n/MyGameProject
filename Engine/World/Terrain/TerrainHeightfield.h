#pragma once

#include <cstdint>
#include <vector>

#include "Scene/Component/TerrainComponent.h"
#include "World/Terrain/ITerrainQuery.h"

namespace Aether::World
{

// Bridges Scene::TerrainComponent to the frozen ITerrainQuery contract and
// builds triangle-mesh collision geometry for PhysicsWorld::RegisterStaticMesh.
class TerrainHeightfield final : public ITerrainQuery
{
public:
    explicit TerrainHeightfield(const Scene::TerrainComponent& component) noexcept
        : m_component(component) {}

    float HeightAt(float x, float z) const noexcept override
    {
        return m_component.HeightAt(x, z);
    }
    Math::Vector3 NormalAt(float x, float z) const noexcept override
    {
        return m_component.NormalAt(x, z);
    }
    uint32_t LayerAt(float x, float z, float* outWeights,
        uint32_t maxLayers) const noexcept override
    {
        return m_component.LayerAt(x, z, outWeights, maxLayers);
    }
    bool HasTerrain() const noexcept override
    {
        return m_component.IsValid();
    }

    const Scene::TerrainComponent& GetComponent() const noexcept { return m_component; }

    // Builds a resolution^2 grid of vertices and 2*(resolution-1)^2 triangles.
    void BuildCollisionMesh(std::vector<Math::Vector3>& vertices,
        std::vector<uint32_t>& indices) const;

private:
    const Scene::TerrainComponent& m_component;
};

} // namespace Aether::World
