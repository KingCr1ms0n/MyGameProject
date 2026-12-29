#include "Tools/WorldBaker/EnvironmentSourceAdapter.h"

#include <algorithm>
#include <cmath>

namespace Aether::Tools
{

BakeSourceSet EnvironmentSourceAdapter::FromDocument(
    Aether::Editor::EnvironmentEditDocument& doc)
{
    BakeSourceSet sources;
    sources.CellSize = doc.Config.CellSize;
    sources.Terrain = doc.Terrain;
    sources.DensityMap = doc.DensityMap;
    sources.SpeciesIds = doc.SpeciesIds;
    sources.BakeNavMesh = true;
    sources.RoadConfig.CellSize = doc.Config.CellSize;
    sources.NavConfig.CellSize = doc.Config.CellSize;

    for (const auto& road : doc.Roads)
    {
        BakeRoadSource bakedRoad;
        bakedRoad.RoadId = road.RoadId;
        bakedRoad.Closed = road.Closed;
        bakedRoad.ControlPoints = doc.ExpandRoadControlPoints(road);
        sources.Roads.push_back(std::move(bakedRoad));
    }

    // A pristine document has no touched cells; derive the cells covering its
    // terrain extent so the CLI can bake untouched scenes deterministically.
    if (doc.TouchedCells.empty() && doc.Terrain.IsValid())
    {
        const float extent = doc.Terrain.WorldSize;
        const World::CellCoord lo = doc.CellOf(0.0f, 0.0f);
        const World::CellCoord hi = doc.CellOf(
            std::max(0.0f, extent - 0.001f), std::max(0.0f, extent - 0.001f));
        for (int32_t z = lo.Z; z <= hi.Z; ++z)
        {
            for (int32_t x = lo.X; x <= hi.X; ++x)
            {
                doc.MarkCellDirty(World::CellCoord{ x, z });
            }
        }
    }

    for (const auto& cell : doc.BuildCells())
    {
        BakeSourceCell bakedCell;
        bakedCell.Coord = cell.Coord;
        bakedCell.TerrainX0 = cell.TerrainX0;
        bakedCell.TerrainZ0 = cell.TerrainZ0;
        bakedCell.TerrainWidth = cell.TerrainWidth;
        bakedCell.TerrainHeight = cell.TerrainHeight;
        bakedCell.TerrainHeights = cell.TerrainHeights;
        bakedCell.TerrainSplat = cell.TerrainSplat;
        bakedCell.DensityX0 = cell.DensityX0;
        bakedCell.DensityZ0 = cell.DensityZ0;
        bakedCell.DensityWidth = cell.DensityWidth;
        bakedCell.DensityHeight = cell.DensityHeight;
        bakedCell.DensityValues = cell.DensityValues;
        bakedCell.DensitySpecies = cell.DensitySpecies;
        bakedCell.RoadIds = cell.RoadIds;
        sources.Cells.push_back(std::move(bakedCell));
    }
    return sources;
}

bool EnvironmentSourceAdapter::LoadFromFile(const std::filesystem::path& path,
    BakeSourceSet& out, std::string& error)
{
    Aether::Editor::EnvironmentEditDocument doc;
    if (!doc.LoadFromFile(path, error)) return false;
    out = FromDocument(doc);
    return true;
}

} // namespace Aether::Tools
