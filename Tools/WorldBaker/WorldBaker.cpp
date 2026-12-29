#include "Tools/WorldBaker/WorldBaker.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>

#include "Gameplay/Navigation/NavMeshVoxelizer.h"
#include "Resource/Baking/BakedChecksum.h"
#include "World/Spline/RoadSystem.h"
#include "World/Terrain/TerrainHeightfield.h"

namespace Aether::Tools
{

namespace
{

using Resource::Baking::BakedArtifact;
using Resource::Baking::BakedCell;
using Resource::Baking::BakedRoadPayload;
using Resource::Baking::BakedRoadSpline;
using Resource::Baking::BakedVegetationPayload;
using Resource::Baking::Fnv1aHasher;
using Resource::Baking::HashBool;
using Resource::Baking::HashFloat;
using Resource::Baking::HashInt32;
using Resource::Baking::HashUInt32;
using Resource::Baking::HashUInt64;

bool CellLess(const World::CellCoord& a, const World::CellCoord& b) noexcept
{
    if (a.Z != b.Z) return a.Z < b.Z;
    return a.X < b.X;
}

void HashRoadControlPoint(Fnv1aHasher& h, const World::RoadControlPoint& p) noexcept
{
    HashFloat(h, p.Position.X);
    HashFloat(h, p.Position.Y);
    HashFloat(h, p.Position.Z);
    HashFloat(h, p.Width);
    HashFloat(h, p.ShoulderWidth);
    HashFloat(h, p.BankAngle);
    HashFloat(h, p.SurfaceType);
}

void HashRoadConfig(Fnv1aHasher& h, const World::RoadConfig& c) noexcept
{
    HashFloat(h, c.CellSize);
    HashFloat(h, c.StationSpacing);
    HashFloat(h, c.BlendWidth);
    HashFloat(h, c.ConformOffset);
    HashFloat(h, c.CrownHeight);
    HashFloat(h, c.MaxGrade);
    HashFloat(h, c.SmoothingRadius);
    HashFloat(h, c.TextureTileMeters);
    HashFloat(h, c.MaxCullDistance);
    HashFloat(h, c.NodeSnapRadius);
    HashFloat(h, c.IntersectionRadius);
    HashUInt32(h, c.ArcSamplesPerSegment);
    HashUInt32(h, c.MaxActiveCells);
    HashBool(h, c.ApplyEarthworksToSurface);
}

void HashNavConfig(Fnv1aHasher& h, const Gameplay::NavMeshConfig& c) noexcept
{
    HashFloat(h, c.CellSize);
    HashFloat(h, c.VoxelSize);
    HashFloat(h, c.VoxelHeight);
    HashFloat(h, c.AgentRadius);
    HashFloat(h, c.AgentHeight);
    HashFloat(h, c.AgentMaxClimb);
    HashFloat(h, c.AgentMaxSlopeDegrees);
    HashFloat(h, c.MaxSimplificationError);
    HashFloat(h, c.MaxEdgeLength);
    HashFloat(h, c.MinRegionArea);
    HashFloat(h, c.MergeRegionArea);
    HashFloat(h, c.DetailSampleDistance);
    HashFloat(h, c.DetailSampleMaxError);
    HashFloat(h, c.VerticalPadding);
    HashFloat(h, c.MaxBakeHeight);
    HashUInt32(h, c.MaxTiles);
    HashUInt32(h, c.MaxPolysPerTile);
    HashUInt32(h, c.MaxPathPolyCount);
    HashUInt32(h, c.MaxStraightPathPoints);
    HashUInt32(h, c.QueryNodePoolSize);
    HashUInt32(h, c.PartitionType);
}

void HashGlobalTerrain(Fnv1aHasher& h, const Scene::TerrainComponent& t) noexcept
{
    HashUInt32(h, t.Resolution);
    HashFloat(h, t.WorldSize);
    HashFloat(h, t.MinHeight);
    HashFloat(h, t.MaxHeight);
    HashFloat(h, t.Origin.X);
    HashFloat(h, t.Origin.Y);
    HashFloat(h, t.Origin.Z);
}

void HashGlobalDensity(Fnv1aHasher& h, const World::VegetationDensityMap& d) noexcept
{
    HashUInt32(h, d.GetResolution());
    HashFloat(h, d.GetWorldSize());
    HashUInt32(h, static_cast<uint32_t>(d.GetBiome()));
}

void HashRoadSource(Fnv1aHasher& h, const BakeRoadSource& road) noexcept
{
    HashUInt32(h, road.RoadId);
    HashBool(h, road.Closed);
    HashUInt64(h, static_cast<uint64_t>(road.ControlPoints.size()));
    for (const auto& p : road.ControlPoints) HashRoadControlPoint(h, p);
}

bool IsSquarePatch(uint32_t width, uint32_t height) noexcept
{
    return width == height && width >= 2u && width <= 4096u;
}

bool Normalize(BakeSourceSet& sources, std::string& error)
{
    if (!std::isfinite(sources.CellSize) || sources.CellSize <= 0.0f)
    {
        error = "invalid bake cell size";
        return false;
    }
    sources.NavConfig.CellSize = sources.CellSize;
    sources.RoadConfig.CellSize = sources.CellSize;

    std::sort(sources.Cells.begin(), sources.Cells.end(),
        [](const BakeSourceCell& a, const BakeSourceCell& b)
        {
            return CellLess(a.Coord, b.Coord);
        });
    sources.Cells.erase(std::unique(sources.Cells.begin(), sources.Cells.end(),
        [](const BakeSourceCell& a, const BakeSourceCell& b)
        {
            return a.Coord == b.Coord;
        }), sources.Cells.end());

    std::sort(sources.Roads.begin(), sources.Roads.end(),
        [](const BakeRoadSource& a, const BakeRoadSource& b)
        {
            return a.RoadId < b.RoadId;
        });
    sources.Roads.erase(std::unique(sources.Roads.begin(), sources.Roads.end(),
        [](const BakeRoadSource& a, const BakeRoadSource& b)
        {
            return a.RoadId == b.RoadId;
        }), sources.Roads.end());

    for (const auto& cell : sources.Cells)
    {
        if (cell.TerrainWidth != 0u || cell.TerrainHeight != 0u)
        {
            if (!IsSquarePatch(cell.TerrainWidth, cell.TerrainHeight))
            {
                error = "terrain patch must be square and at least 2x2";
                return false;
            }
            const std::size_t expected =
                static_cast<std::size_t>(cell.TerrainWidth) * cell.TerrainHeight;
            if (cell.TerrainHeights.size() != expected ||
                cell.TerrainSplat.size() != expected * Scene::TerrainComponent::kLayerCount)
            {
                error = "terrain patch array size mismatch";
                return false;
            }
        }
        if (cell.DensityWidth != 0u || cell.DensityHeight != 0u)
        {
            if (!IsSquarePatch(cell.DensityWidth, cell.DensityHeight))
            {
                error = "density patch must be square and at least 2x2";
                return false;
            }
            const std::size_t expected =
                static_cast<std::size_t>(cell.DensityWidth) * cell.DensityHeight;
            if (cell.DensityValues.size() != expected ||
                cell.DensitySpecies.size() != expected)
            {
                error = "density patch array size mismatch";
                return false;
            }
        }
    }
    if (sources.BakeNavMesh && !sources.Terrain.IsValid())
    {
        error = "navmesh baking requires a valid source terrain";
        return false;
    }
    return true;
}

// Stateless Detour tile baking: NavMeshVoxelizer::BuildTile depends only on
// terrain, conformed roads and cell coordinate, never on previously added
// tiles, so incremental and full bakes produce identical tile bytes.
class NavBakeContext
{
public:
    ~NavBakeContext() { Shutdown(); }

    bool Initialize(const BakeSourceSet& sources, std::string& error)
    {
        m_config = sources.NavConfig;
        m_heightfield = std::make_unique<World::TerrainHeightfield>(sources.Terrain);
        m_roads.Initialize(m_heightfield.get(), sources.RoadConfig);
        for (const auto& road : sources.Roads)
        {
            if (!m_roads.AddRoad(road.RoadId, road.ControlPoints, road.Closed))
            {
                error = "cannot initialize road system for navmesh baking";
                Shutdown();
                return false;
            }
        }
        m_roads.Update(Math::Vector3::Zero());
        return true;
    }

    bool BakeCell(Gameplay::NavCellCoord coord,
        std::vector<Gameplay::NavTileBlob>& out, std::string& error)
    {
        Gameplay::NavTileBuildResult built;
        if (!Gameplay::NavMeshVoxelizer::BuildTile(m_config, m_heightfield.get(),
            &m_roads, {}, {}, coord, built))
        {
            error = "navmesh voxelization failed for cell";
            return false;
        }
        Gameplay::NavTileBlob blob;
        blob.Coord = coord;
        blob.TileX = coord.X;
        blob.TileZ = coord.Z;
        blob.Data = std::move(built.Data);
        out.push_back(std::move(blob));
        return true;
    }

    void Shutdown() noexcept
    {
        m_roads.Shutdown();
        m_heightfield.reset();
    }

private:
    Gameplay::NavMeshConfig m_config;
    std::unique_ptr<World::TerrainHeightfield> m_heightfield;
    World::RoadSystem m_roads;
};

bool BuildCell(const BakeSourceSet& sources, const BakeSourceCell& source,
    NavBakeContext* navContext, BakedCell& out, std::string& error)
{
    out = BakedCell{};
    out.Coord = source.Coord;
    out.SourceHash = WorldBaker::ComputeCellSourceHash(sources, source);

    if (source.TerrainWidth >= 2u)
    {
        const float spacing = sources.Terrain.Spacing();
        Scene::TerrainComponent patch;
        patch.Resolution = source.TerrainHeight;
        patch.WorldSize = static_cast<float>(patch.Resolution - 1u) * spacing;
        patch.MinHeight = sources.Terrain.MinHeight;
        patch.MaxHeight = sources.Terrain.MaxHeight;
        patch.Origin = {
            sources.Terrain.Origin.X + static_cast<float>(source.TerrainX0) * spacing,
            sources.Terrain.Origin.Y,
            sources.Terrain.Origin.Z + static_cast<float>(source.TerrainZ0) * spacing
        };
        patch.QuantizedHeights = source.TerrainHeights;
        patch.SplatWeights = source.TerrainSplat;
        if (!patch.IsValid())
        {
            error = "cannot construct baked terrain patch";
            return false;
        }
        out.HasTerrain = true;
        out.Terrain = std::move(patch);
    }

    if (source.DensityWidth >= 2u)
    {
        const float spacing = sources.DensityMap.GetWorldSize() /
            static_cast<float>(sources.DensityMap.GetResolution() - 1u);
        BakedVegetationPayload vegetation;
        vegetation.Resolution = source.DensityWidth;
        vegetation.WorldSize = static_cast<float>(vegetation.Resolution - 1u) * spacing;
        vegetation.Biome = sources.DensityMap.GetBiome();
        vegetation.Values = source.DensityValues;
        vegetation.Species = source.DensitySpecies;
        out.HasVegetation = true;
        out.Vegetation = std::move(vegetation);
    }

    if (!source.RoadIds.empty())
    {
        std::unordered_map<uint32_t, const BakeRoadSource*> roadLookup;
        for (const auto& road : sources.Roads) roadLookup.emplace(road.RoadId, &road);
        std::vector<uint32_t> ids = source.RoadIds;
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        for (uint32_t id : ids)
        {
            const auto it = roadLookup.find(id);
            if (it == roadLookup.end()) continue;
            BakedRoadSpline road;
            road.RoadId = it->second->RoadId;
            road.Closed = it->second->Closed;
            road.ControlPoints = it->second->ControlPoints;
            out.Roads.Roads.push_back(std::move(road));
        }
        out.HasRoads = !out.Roads.Roads.empty();
    }

    if (navContext)
    {
        std::vector<Gameplay::NavTileBlob> tiles;
        if (!navContext->BakeCell(
            Gameplay::NavCellCoord{ source.Coord.X, source.Coord.Z }, tiles, error))
        {
            return false;
        }
        out.HasNavMesh = !tiles.empty();
        out.NavTiles = std::move(tiles);
    }
    return true;
}

} // namespace

uint64_t WorldBaker::ComputeCellSourceHash(const BakeSourceSet& sources,
    const BakeSourceCell& cell)
{
    Fnv1aHasher h;
    HashUInt32(h, Resource::Baking::kBakedArtifactVersion);
    HashFloat(h, sources.CellSize);
    HashInt32(h, cell.Coord.X);
    HashInt32(h, cell.Coord.Z);
    HashBool(h, sources.BakeNavMesh);
    HashGlobalTerrain(h, sources.Terrain);
    HashGlobalDensity(h, sources.DensityMap);
    HashRoadConfig(h, sources.RoadConfig);
    HashNavConfig(h, sources.NavConfig);

    HashUInt32(h, cell.TerrainX0);
    HashUInt32(h, cell.TerrainZ0);
    HashUInt32(h, cell.TerrainWidth);
    HashUInt32(h, cell.TerrainHeight);
    h.Update(cell.TerrainHeights.data(),
        cell.TerrainHeights.size() * sizeof(uint16_t));
    h.Update(cell.TerrainSplat.data(), cell.TerrainSplat.size());

    HashUInt32(h, cell.DensityX0);
    HashUInt32(h, cell.DensityZ0);
    HashUInt32(h, cell.DensityWidth);
    HashUInt32(h, cell.DensityHeight);
    for (float value : cell.DensityValues) HashFloat(h, value);
    h.Update(cell.DensitySpecies.data(), cell.DensitySpecies.size());

    std::unordered_map<uint32_t, const BakeRoadSource*> roadLookup;
    for (const auto& road : sources.Roads) roadLookup.emplace(road.RoadId, &road);
    std::vector<uint32_t> ids = cell.RoadIds;
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    HashUInt64(h, static_cast<uint64_t>(ids.size()));
    for (uint32_t id : ids)
    {
        const auto it = roadLookup.find(id);
        if (it != roadLookup.end()) HashRoadSource(h, *it->second);
    }
    return h.Value();
}

uint64_t WorldBaker::ComputeSourceHash(const BakeSourceSet& sources)
{
    Fnv1aHasher h;
    HashUInt32(h, Resource::Baking::kBakedArtifactVersion);
    HashFloat(h, sources.CellSize);
    HashBool(h, sources.BakeNavMesh);
    HashGlobalTerrain(h, sources.Terrain);
    HashGlobalDensity(h, sources.DensityMap);
    HashRoadConfig(h, sources.RoadConfig);
    HashNavConfig(h, sources.NavConfig);
    HashUInt64(h, static_cast<uint64_t>(sources.Roads.size()));
    for (const auto& road : sources.Roads) HashRoadSource(h, road);
    HashUInt64(h, static_cast<uint64_t>(sources.Cells.size()));
    for (const auto& cell : sources.Cells)
    {
        HashUInt64(h, ComputeCellSourceHash(sources, cell));
    }
    return h.Value();
}

bool WorldBaker::Bake(const BakeSourceSet& inputSources,
    BakedArtifact& out, BakeStats& stats, std::string& error,
    const BakeOptions& options)
{
    out = BakedArtifact{};
    stats = BakeStats{};
    BakeSourceSet sources = inputSources;
    if (!Normalize(sources, error)) return false;

    std::vector<uint64_t> cellHashes;
    cellHashes.reserve(sources.Cells.size());
    Fnv1aHasher globalHasher;
    HashUInt32(globalHasher, Resource::Baking::kBakedArtifactVersion);
    HashFloat(globalHasher, sources.CellSize);
    HashBool(globalHasher, sources.BakeNavMesh);
    HashGlobalTerrain(globalHasher, sources.Terrain);
    HashGlobalDensity(globalHasher, sources.DensityMap);
    HashRoadConfig(globalHasher, sources.RoadConfig);
    HashNavConfig(globalHasher, sources.NavConfig);
    HashUInt64(globalHasher, static_cast<uint64_t>(sources.Roads.size()));
    for (const auto& road : sources.Roads) HashRoadSource(globalHasher, road);
    HashUInt64(globalHasher, static_cast<uint64_t>(sources.Cells.size()));
    for (const auto& cell : sources.Cells)
    {
        const uint64_t cellHash = ComputeCellSourceHash(sources, cell);
        cellHashes.push_back(cellHash);
        HashUInt64(globalHasher, cellHash);
    }
    const uint64_t sourceHash = globalHasher.Value();

    BakedArtifact previous;
    bool hasPrevious = false;
    if (options.Incremental && !options.PreviousArtifact.empty())
    {
        std::string previousError;
        if (Resource::Baking::BakedArtifact::DecodeFromFile(
            options.PreviousArtifact, previous, previousError))
        {
            hasPrevious = true;
        }
    }

    out.Version = Resource::Baking::kBakedArtifactVersion;
    out.CellSize = sources.CellSize;
    out.SourceHash = sourceHash;
    out.NavConfig = sources.NavConfig;
    out.RoadConfig = sources.RoadConfig;
    out.Cells.reserve(sources.Cells.size());

    // Fast path: identical global source hash and compatible version.
    if (hasPrevious && previous.SourceHash == sourceHash &&
        previous.Version == Resource::Baking::kBakedArtifactVersion)
    {
        out = std::move(previous);
        stats.TotalCells = static_cast<uint32_t>(out.Cells.size());
        stats.ReusedCells = stats.TotalCells;
        stats.SourceHash = sourceHash;
        stats.ReusedAll = true;
        return true;
    }

    std::map<World::CellCoord, const BakedCell*> previousCells;
    if (hasPrevious)
    {
        for (const auto& cell : previous.Cells)
        {
            previousCells.emplace(cell.Coord, &cell);
        }
    }

    std::unique_ptr<NavBakeContext> navContext;
    if (sources.BakeNavMesh)
    {
        navContext = std::make_unique<NavBakeContext>();
        if (!navContext->Initialize(sources, error)) return false;
    }

    for (std::size_t i = 0u; i < sources.Cells.size(); ++i)
    {
        const auto& source = sources.Cells[i];
        const uint64_t cellHash = cellHashes[i];
        const auto it = previousCells.find(source.Coord);
        if (it != previousCells.end() && it->second->SourceHash == cellHash)
        {
            out.Cells.push_back(*it->second);
            ++stats.ReusedCells;
            continue;
        }
        BakedCell cell;
        if (!BuildCell(sources, source, navContext.get(), cell, error)) return false;
        cell.SourceHash = cellHash;
        out.Cells.push_back(std::move(cell));
        ++stats.BakedCells;
    }
    navContext.reset();

    stats.TotalCells = static_cast<uint32_t>(out.Cells.size());
    stats.SourceHash = sourceHash;
    stats.ReusedAll = (stats.BakedCells == 0u && hasPrevious &&
        previous.SourceHash == sourceHash);
    return true;
}

} // namespace Aether::Tools
