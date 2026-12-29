#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Gameplay/Navigation/NavigationTypes.h"

namespace Aether::World
{
class ITerrainQuery;
class RoadSystem;
} // namespace Aether::World

namespace Aether::Gameplay
{

// OW-017 navigation mesh system built on Recast/Detour 1.6.0 (MIT).
// Owns a tiled dtNavMesh keyed by World Partition cell, implements the frozen
// INavigationQuery contract and supports cell streaming, off-mesh links,
// dynamic obstacle carving and baked tile import/export.
class NavigationSystem final : public INavigationQuery
{
public:
    NavigationSystem();
    ~NavigationSystem() override;

    NavigationSystem(const NavigationSystem&) = delete;
    NavigationSystem& operator=(const NavigationSystem&) = delete;

    bool Initialize(const NavMeshConfig& config,
        const World::ITerrainQuery* terrain,
        const World::RoadSystem* roads = nullptr);
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept;
    const NavMeshConfig& GetConfig() const noexcept;

    // Cell streaming: ActivateCell bakes (or loads) the corresponding tile.
    bool ActivateCell(NavCellCoord cell);
    bool BakeCell(NavCellCoord cell);
    bool DeactivateCell(NavCellCoord cell) noexcept;
    bool IsCellLoaded(NavCellCoord cell) const noexcept override;
    std::vector<NavCellCoord> GetLoadedCells() const;

    // Batch bake for WorldBaker / 1 km^2 performance budget validation.
    bool BakeArea(NavCellCoord minCell, NavCellCoord maxCell);

    // Baked tile serialization for OW-020 WorldBaker and streaming cache.
    std::vector<NavTileBlob> ExportTiles() const;
    bool LoadTile(const NavTileBlob& blob);

    bool AddOffMeshLink(const OffMeshLink& link);
    bool RemoveOffMeshLink(uint32_t id);
    std::vector<OffMeshLink> GetOffMeshLinks() const noexcept;

    // INavigationQuery: dynamic obstacles carve affected tiles and restore
    // walkability when removed.
    bool AddDynamicObstacle(uint32_t id, const NavObstacleBox& box) override;
    bool RemoveDynamicObstacle(uint32_t id) override;
    std::vector<NavObstacleBox> GetDynamicObstacles() const noexcept;

    bool ProjectPoint(const Math::Vector3& point, Math::Vector3& outProjected,
        float searchRadius = 4.0f) const noexcept override;
    NavPathResult FindPath(const Math::Vector3& start, const Math::Vector3& end,
        float maxPathLength = 0.0f) const noexcept override;
    bool HasLineOfSight(const Math::Vector3& start,
        const Math::Vector3& end) const noexcept override;
    const NavMeshStats& GetStats() const noexcept override;

private:
    void RebuildCellsOverlapping(const Math::Vector3& min,
        const Math::Vector3& max);

    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace Aether::Gameplay
