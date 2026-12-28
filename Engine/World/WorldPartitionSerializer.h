#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/WorldPartition.h"

namespace Aether::World
{

struct SerializedEntity
{
    std::string Name;
    Math::Vector3 Position{};
    Math::Vector3 Rotation{};
    Math::Vector3 Scale = Math::Vector3::One();
};

struct SerializedCell
{
    CellCoord Coord{};
    uint32_t Layers = CellLayer::All;
    std::vector<SerializedEntity> Entities;
};

// Chunked serialization: one .cell file per cell plus a Partition.manifest
// listing the cell files. Cell payloads are independent so streaming can load
// or save individual chunks without rewriting the whole world.
class WorldPartitionSerializer
{
public:
    static std::string CellFileName(CellCoord coord);

    static bool SaveCell(const WorldPartition& partition,
        const Scene::World& world, CellId id,
        const std::filesystem::path& path);
    static bool LoadCell(const std::filesystem::path& path,
        WorldPartition& partition, Scene::World& world,
        SerializedCell* outCell = nullptr);

    static bool SavePartition(const WorldPartition& partition,
        const Scene::World& world, const std::filesystem::path& directory);
    static bool LoadPartition(const std::filesystem::path& directory,
        WorldPartition& partition, Scene::World& world,
        std::vector<SerializedCell>* outCells = nullptr);
};

} // namespace Aether::World
