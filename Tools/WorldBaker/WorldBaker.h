#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Gameplay/Navigation/NavigationTypes.h"
#include "Resource/Baking/BakedArtifactFormat.h"
#include "Scene/Component/TerrainComponent.h"
#include "World/Spline/RoadTypes.h"
#include "World/Vegetation/VegetationDensityMap.h"
#include "World/WorldSpace.h"

namespace Aether::Tools
{

// Per-WorldPartition-cell source slices matching
// Editor::EnvironmentEditDocument::CellData. Terrain/density coordinates are
// global grid indices with shared boundary vertices.
struct BakeSourceCell
{
    World::CellCoord Coord{};
    uint32_t TerrainX0 = 0u, TerrainZ0 = 0u;
    uint32_t TerrainWidth = 0u, TerrainHeight = 0u;
    std::vector<uint16_t> TerrainHeights;
    std::vector<uint8_t> TerrainSplat;

    uint32_t DensityX0 = 0u, DensityZ0 = 0u;
    uint32_t DensityWidth = 0u, DensityHeight = 0u;
    std::vector<float> DensityValues;
    std::vector<uint8_t> DensitySpecies;

    std::vector<uint32_t> RoadIds;
};

struct BakeRoadSource
{
    uint32_t RoadId = 0u;
    bool Closed = false;
    std::vector<World::RoadControlPoint> ControlPoints;
};

// Complete CPU-side authoring state needed to reproduce a baked world.
struct BakeSourceSet
{
    float CellSize = 64.0f;
    Scene::TerrainComponent Terrain;
    World::VegetationDensityMap DensityMap;
    std::vector<uint8_t> SpeciesIds;
    World::RoadConfig RoadConfig;
    Gameplay::NavMeshConfig NavConfig;
    bool BakeNavMesh = true;
    std::vector<BakeSourceCell> Cells;
    std::vector<BakeRoadSource> Roads;
};

struct BakeOptions
{
    bool Incremental = false;
    std::filesystem::path PreviousArtifact;
};

struct BakeStats
{
    uint32_t TotalCells = 0u;
    uint32_t BakedCells = 0u;
    uint32_t ReusedCells = 0u;
    uint64_t SourceHash = 0u;
    bool ReusedAll = false;
};

class WorldBaker
{
public:
    // FNV-1a over the canonical normalized source set (independent of file
    // paths, ordering and hashes stored in previously baked artifacts).
    static uint64_t ComputeSourceHash(const BakeSourceSet& sources);
    static uint64_t ComputeCellSourceHash(const BakeSourceSet& sources,
        const BakeSourceCell& cell);

    static bool Bake(const BakeSourceSet& sources,
        Resource::Baking::BakedArtifact& out,
        BakeStats& stats, std::string& error,
        const BakeOptions& options = {});
};

} // namespace Aether::Tools
