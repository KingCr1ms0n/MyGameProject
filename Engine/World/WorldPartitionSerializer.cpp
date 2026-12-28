#include "World/WorldPartitionSerializer.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>

#include "Core/Config/Config.h"
#include "Core/FileSystem/FileSystem.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::World
{

namespace
{

int32_t ParseInt32(std::string_view text, int32_t fallback = 0)
{
    int32_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && ptr == text.data() + text.size() ? value : fallback;
}

uint32_t ParseUint32(std::string_view text, uint32_t fallback = 0)
{
    uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && ptr == text.data() + text.size() ? value : fallback;
}

float ParseFloat(std::string_view text, float fallback = 0.0f)
{
    float value = fallback;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && ptr == text.data() + text.size() ? value : fallback;
}

std::string FloatText(float value)
{
    std::ostringstream stream;
    stream << value;
    return stream.str();
}

void WriteCellConfig(const SerializedCell& cell, Config::Config& config)
{
    config.Set("Cell.x", std::to_string(cell.Coord.X));
    config.Set("Cell.z", std::to_string(cell.Coord.Z));
    config.Set("Cell.layers", std::to_string(cell.Layers));
    config.Set("Cell.entityCount", std::to_string(cell.Entities.size()));
    for (std::size_t i = 0; i < cell.Entities.size(); ++i)
    {
        const auto& e = cell.Entities[i];
        const std::string prefix = "Entity" + std::to_string(i) + ".";
        config.Set(prefix + "name", e.Name);
        config.Set(prefix + "px", FloatText(e.Position.X));
        config.Set(prefix + "py", FloatText(e.Position.Y));
        config.Set(prefix + "pz", FloatText(e.Position.Z));
        config.Set(prefix + "rx", FloatText(e.Rotation.X));
        config.Set(prefix + "ry", FloatText(e.Rotation.Y));
        config.Set(prefix + "rz", FloatText(e.Rotation.Z));
        config.Set(prefix + "sx", FloatText(e.Scale.X));
        config.Set(prefix + "sy", FloatText(e.Scale.Y));
        config.Set(prefix + "sz", FloatText(e.Scale.Z));
    }
}

bool ReadCellConfig(const Config::Config& config, SerializedCell& out)
{
    out.Coord = {
        ParseInt32(config.GetString("Cell.x")),
        ParseInt32(config.GetString("Cell.z"))
    };
    out.Layers = ParseUint32(config.GetString("Cell.layers"), CellLayer::All);
    const int64_t count = config.GetInt("Cell.entityCount", -1);
    if (count < 0 || count > 65536)
    {
        return false;
    }
    out.Entities.clear();
    out.Entities.reserve(static_cast<std::size_t>(count));
    for (int64_t i = 0; i < count; ++i)
    {
        const std::string prefix = "Entity" + std::to_string(i) + ".";
        SerializedEntity entity;
        entity.Name = config.GetString(prefix + "name");
        entity.Position = {
            ParseFloat(config.GetString(prefix + "px")),
            ParseFloat(config.GetString(prefix + "py")),
            ParseFloat(config.GetString(prefix + "pz"))
        };
        entity.Rotation = {
            ParseFloat(config.GetString(prefix + "rx")),
            ParseFloat(config.GetString(prefix + "ry")),
            ParseFloat(config.GetString(prefix + "rz"))
        };
        entity.Scale = {
            ParseFloat(config.GetString(prefix + "sx"), 1.0f),
            ParseFloat(config.GetString(prefix + "sy"), 1.0f),
            ParseFloat(config.GetString(prefix + "sz"), 1.0f)
        };
        out.Entities.push_back(std::move(entity));
    }
    return true;
}

} // namespace

std::string WorldPartitionSerializer::CellFileName(CellCoord coord)
{
    return "cell_" + std::to_string(coord.X) + "_" + std::to_string(coord.Z) + ".cell";
}

bool WorldPartitionSerializer::SaveCell(const WorldPartition& partition,
    const Scene::World& world, CellId id,
    const std::filesystem::path& path)
{
    const Cell* cell = partition.FindCell(id);
    if (!cell)
    {
        return false;
    }
    SerializedCell data;
    data.Coord = cell->Coord;
    data.Layers = cell->Layers;
    for (Scene::EntityId entityId : cell->Entities)
    {
        if (!world.IsAlive(entityId))
        {
            continue;
        }
        SerializedEntity entity;
        entity.Name = world.GetEntityName(entityId);
        if (const auto* transform = world.GetComponent<Scene::TransformComponent>(entityId))
        {
            entity.Position = transform->Position;
            entity.Rotation = transform->Rotation;
            entity.Scale = transform->Scale;
        }
        data.Entities.push_back(std::move(entity));
    }
    Config::Config config;
    WriteCellConfig(data, config);
    return config.SaveToFile(path);
}

bool WorldPartitionSerializer::LoadCell(const std::filesystem::path& path,
    WorldPartition& partition, Scene::World& world, SerializedCell* outCell)
{
    Config::Config config;
    if (!config.LoadFromFile(path))
    {
        return false;
    }
    SerializedCell data;
    if (!ReadCellConfig(config, data))
    {
        return false;
    }
    const CellId id = partition.GetSpace().ToCellId(data.Coord);
    Cell& cell = partition.GetOrCreateCell(id);
    cell.Layers = data.Layers;
    if (partition.GetSceneWorld() == &world && !cell.RootEntity.IsValid())
    {
        partition.ActivateCell(id, data.Layers);
    }
    for (const auto& entity : data.Entities)
    {
        const Scene::Entity spawned = world.CreateEntity(entity.Name);
        auto& transform = world.AddComponent<Scene::TransformComponent>(spawned.GetId());
        transform.Position = entity.Position;
        transform.Rotation = entity.Rotation;
        transform.Scale = entity.Scale;
        transform.RefreshLocal();
        transform.MarkDirty();
        partition.AssignEntityToCell(spawned.GetId(), id);
    }
    if (outCell)
    {
        *outCell = std::move(data);
    }
    return true;
}

bool WorldPartitionSerializer::SavePartition(const WorldPartition& partition,
    const Scene::World& world, const std::filesystem::path& directory)
{
    Aether::FileSystem::EnsureDirectory(directory / "Cells");
    Config::Config manifest;
    uint32_t count = 0;
    for (const auto& [id, cell] : partition.GetCells())
    {
        (void)id;
        const std::string fileName = CellFileName(cell.Coord);
        if (!SaveCell(partition, world, cell.Id, directory / "Cells" / fileName))
        {
            return false;
        }
        manifest.Set("Cell" + std::to_string(count), "Cells/" + fileName);
        ++count;
    }
    manifest.Set("Partition.cellCount", std::to_string(count));
    manifest.Set("Partition.cellSize", std::to_string(partition.GetSpace().GetCellSize()));
    return manifest.SaveToFile(directory / "Partition.manifest");
}

bool WorldPartitionSerializer::LoadPartition(const std::filesystem::path& directory,
    WorldPartition& partition, Scene::World& world,
    std::vector<SerializedCell>* outCells)
{
    Config::Config manifest;
    if (!manifest.LoadFromFile(directory / "Partition.manifest"))
    {
        return false;
    }
    const int64_t count = manifest.GetInt("Partition.cellCount", -1);
    if (count < 0 || count > 65536)
    {
        return false;
    }
    std::vector<SerializedCell> loaded;
    loaded.reserve(static_cast<std::size_t>(count));
    for (int64_t i = 0; i < count; ++i)
    {
        const std::string relative = manifest.GetString("Cell" + std::to_string(i));
        SerializedCell cell;
        if (!LoadCell(directory / relative, partition, world, &cell))
        {
            return false;
        }
        loaded.push_back(std::move(cell));
    }
    if (outCells)
    {
        *outCells = std::move(loaded);
    }
    return true;
}

} // namespace Aether::World
