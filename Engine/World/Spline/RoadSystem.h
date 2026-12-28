#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Spline/RoadNetwork.h"
#include "World/Spline/RoadSpline.h"
#include "World/Spline/RoadTerrainConform.h"
#include "World/Spline/RoadTypes.h"
#include "World/Terrain/ITerrainQuery.h"

namespace Aether::World
{

// OW-015 unified spline road system. Owns road splines, conformed terrain
// profiles, earthwork deltas, World Partition cell ownership, cell-streamed
// road ribbons and the navigation topology. Renderer-agnostic: consumers
// upload GetMesh() into a GPU buffer (see Renderer::RoadRenderer).
class RoadSystem
{
public:
    void Initialize(const ITerrainQuery* terrain,
        const RoadConfig& config = {});
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_terrain != nullptr; }
    const RoadConfig& GetConfig() const noexcept { return m_config; }

    bool AddRoad(uint32_t roadId,
        const std::vector<RoadControlPoint>& controlPoints,
        bool closed = false);
    bool AddRoad(const RoadSpline& spline);
    bool RemoveRoad(uint32_t roadId) noexcept;
    uint32_t GetRoadCount() const noexcept {
        return static_cast<uint32_t>(m_roads.size());
    }
    const std::vector<RoadSpline>& GetRoads() const noexcept { return m_roads; }
    const RoadSpline* FindRoad(uint32_t roadId) const noexcept;

    void ActivateCell(uint32_t cellId, int32_t cellX, int32_t cellZ);
    void DeactivateCell(uint32_t cellId);
    bool HasCell(uint32_t cellId) const noexcept;
    uint32_t GetCellCount() const noexcept {
        return static_cast<uint32_t>(m_cells.size());
    }
    std::vector<uint32_t> GetCellIds() const;
    const RoadCell* FindCell(uint32_t cellId) const noexcept;

    // Rebuilds conform stations, topology and cell-streamed road geometry.
    void Update(const Math::Vector3& cameraPosition);

    const RoadMeshData& GetMesh() const noexcept { return m_mesh; }
    const RoadNetwork& GetNetwork() const noexcept { return m_network; }
    const RoadTerrainConform& GetConform() const noexcept { return m_conform; }
    const RoadStats& GetStats() const noexcept { return m_stats; }
    float EarthworkHeightAt(float x, float z) const noexcept {
        return m_conform.EarthworkHeightAt(x, z);
    }
    uint32_t GetRebuildCount() const noexcept { return m_rebuildCount; }

private:
    void Rebuild();
    void RebuildStats();

    const ITerrainQuery* m_terrain = nullptr;
    RoadConfig m_config;
    std::vector<RoadSpline> m_roads;
    std::vector<RoadCell> m_cells;
    RoadTerrainConform m_conform;
    RoadNetwork m_network;
    RoadMeshData m_mesh;
    RoadStats m_stats;
    Math::Vector3 m_cameraPosition{ 0.0f, 0.0f, 0.0f };
    uint32_t m_rebuildCount = 0;
};

} // namespace Aether::World
