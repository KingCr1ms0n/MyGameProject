#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "Editor/Tools/EnvironmentToolTypes.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Serialization/Json.h"
#include "Scene/World.h"
#include "World/Spline/RoadTypes.h"
#include "World/Vegetation/VegetationDensityMap.h"
#include "World/WorldSpace.h"

namespace Aether::Editor
{

// OW-019 / OW-025 editable environment document. Owns the CPU-side authoring
// state for terrain, material layers, vegetation density/species, road splines
// with tangent handles, water regions and placed characters/NPCs. Serialized
// per World::CellCoord so editor results are stored in chunked scene data.
class EnvironmentEditDocument
{
public:
    struct Settings
    {
        uint32_t TerrainResolution = 65u;
        float TerrainWorldSize = 256.0f;
        uint32_t DensityResolution = 65u;
        float DensityWorldSize = 256.0f;
        float CellSize = 64.0f;
        float WaterLevel = 0.0f;
    };

    // One World Partition cell's serialized payload. Terrain/density patches
    // are axis-aligned rectangles of grid indices with shared boundary vertices.
    struct CellData
    {
        World::CellCoord Coord;
        uint32_t TerrainX0 = 0u, TerrainZ0 = 0u;
        uint32_t TerrainWidth = 0u, TerrainHeight = 0u;
        std::vector<uint16_t> TerrainHeights;
        std::vector<uint8_t> TerrainSplat;
        uint32_t DensityX0 = 0u, DensityZ0 = 0u;
        uint32_t DensityWidth = 0u, DensityHeight = 0u;
        std::vector<float> DensityValues;
        std::vector<uint8_t> DensitySpecies;
        std::vector<uint32_t> RoadIds;
        std::vector<uint32_t> WaterIds;
        std::vector<std::string> ActorNames;
    };

    static constexpr const char* kTerrainEntityName = "__EnvironmentTerrain";

    Settings Config;
    Scene::TerrainComponent Terrain;
    World::VegetationDensityMap DensityMap;
    std::vector<uint8_t> SpeciesIds;
    std::vector<EnvironmentSpeciesConfig> Species;
    std::vector<RoadEditData> Roads;
    std::vector<WaterEditData> Waters;
    std::vector<EnvironmentActorEdit> Actors;
    std::set<World::CellCoord> TouchedCells;

    void Initialize(const Settings& config = {});
    bool IsValid() const noexcept;

    World::CellCoord CellOf(float x, float z) const noexcept;
    void MarkCellDirty(float x, float z);
    void MarkCellDirty(World::CellCoord coord) { TouchedCells.insert(coord); }

    const EnvironmentSpeciesConfig* FindSpecies(uint32_t id) const noexcept;
    RoadEditData* FindRoad(uint32_t roadId) noexcept;
    const RoadEditData* FindRoad(uint32_t roadId) const noexcept;
    WaterEditData* FindWater(uint32_t id) noexcept;
    const WaterEditData* FindWater(uint32_t id) const noexcept;
    EnvironmentActorEdit* FindActor(std::string_view name) noexcept;

    // Converts editable control points (including explicit Hermite tangents)
    // into Catmull-Rom control points accepted by OW-015 RoadSystem.
    std::vector<World::RoadControlPoint> ExpandRoadControlPoints(
        const RoadEditData& road) const noexcept;

    std::vector<CellData> BuildCells() const;
    bool ApplyCells(const std::vector<CellData>& cells);

    Scene::Serialization::JsonValue ToJson() const;
    bool FromJson(const Scene::Serialization::JsonValue& root, std::string& error);
    bool SaveToFile(const std::filesystem::path& path, std::string& error) const;
    bool LoadFromFile(const std::filesystem::path& path, std::string& error);

    // Synchronizes terrain and placed actors with the scene world so that
    // SceneSerializer persists them alongside the rest of the scene.
    void ApplyToWorld(Scene::World& world) const;
    void SyncFromWorld(Scene::World& world);

    // Documents without any tool edits still expose a deterministic baseline.
    void ResetToDefaults();

private:
    void EnsureDensityArrays();
    CellData BuildCell(World::CellCoord coord) const;
    void ApplyCell(const CellData& cell);
};

} // namespace Aether::Editor
