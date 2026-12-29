#pragma once

#include <cstdint>
#include <vector>

#include "Gameplay/Navigation/NavigationTypes.h"

namespace Aether::World
{
class ITerrainQuery;
class RoadSystem;
} // namespace Aether::World

namespace Aether::Gameplay
{

struct NavTileBuildResult
{
    std::vector<uint8_t> Data;
    uint32_t VoxelCount = 0;
    uint32_t PolygonCount = 0;
    uint32_t TriangleCount = 0;
    double BakeMs = 0.0;
};

// Recast/Detour voxelizer for one World Partition cell. Keeps all third-party
// Recast headers private to the .cpp so engine public headers stay clean.
class NavMeshVoxelizer
{
public:
    // Produces Detour tile binary data (dtCreateNavMeshData format) for the
    // given cell. Inputs: ITerrainQuery heightfield (OW-010), optional OW-015
    // RoadSystem surface conform, static/dynamic obstacle boxes and off-mesh
    // links whose Start lies inside the cell. Returns false when the cell has
    // no walkable geometry.
    static bool BuildTile(
        const NavMeshConfig& config,
        const World::ITerrainQuery* terrain,
        const World::RoadSystem* roads,
        const std::vector<NavObstacleBox>& obstacles,
        const std::vector<OffMeshLink>& links,
        NavCellCoord coord,
        NavTileBuildResult& result);
};

} // namespace Aether::Gameplay
