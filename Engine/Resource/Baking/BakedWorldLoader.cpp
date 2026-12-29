#include "Resource/Baking/BakedWorldLoader.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "Gameplay/Navigation/NavigationSystem.h"

namespace Aether::Resource::Baking
{

namespace
{

constexpr uint32_t kMaxReconstructedResolution = 4096u;

struct TerrainGridInfo
{
    uint32_t Resolution = 0u;
    float Spacing = 0.0f;
    float OriginX = 0.0f;
    float OriginY = 0.0f;
    float OriginZ = 0.0f;
    float MinHeight = 0.0f;
    float MaxHeight = 1.0f;
};

bool CollectTerrainGrid(const BakedArtifact& artifact,
    TerrainGridInfo& info, std::string& error)
{
    const BakedCell* first = nullptr;
    for (const auto& cell : artifact.Cells)
    {
        if (!cell.HasTerrain) continue;
        if (!first)
        {
            first = &cell;
            continue;
        }
        const auto& a = first->Terrain;
        const auto& b = cell.Terrain;
        if (std::abs(a.MinHeight - b.MinHeight) > 1e-4f ||
            std::abs(a.MaxHeight - b.MaxHeight) > 1e-4f ||
            std::abs(a.Spacing() - b.Spacing()) > 1e-4f)
        {
            error = "inconsistent terrain patch scale in baked artifact";
            return false;
        }
    }
    if (!first)
    {
        error = "baked artifact contains no terrain patches";
        return false;
    }
    const auto& t = first->Terrain;
    if (!t.IsValid() || t.Resolution < 2u || t.Resolution > kMaxReconstructedResolution)
    {
        error = "invalid terrain patch in baked artifact";
        return false;
    }
    info.Spacing = t.Spacing();
    info.OriginX = t.Origin.X;
    info.OriginY = t.Origin.Y;
    info.OriginZ = t.Origin.Z;
    info.MinHeight = t.MinHeight;
    info.MaxHeight = t.MaxHeight;
    info.Resolution = t.Resolution;
    return true;
}

} // namespace

bool BakedWorldLoader::LoadFromFile(const std::filesystem::path& path,
    BakedWorldSnapshot& out, std::string& error)
{
    BakedArtifact artifact;
    if (!BakedArtifact::DecodeFromFile(path, artifact, error)) return false;
    return LoadFromArtifact(artifact, out, error);
}

bool BakedWorldLoader::LoadFromArtifact(const BakedArtifact& artifact,
    BakedWorldSnapshot& out, std::string& error)
{
    // Callers may pass out.Artifact as the source, so snapshot the input before
    // clearing the destination to keep this overload alias-safe.
    const BakedArtifact source = artifact;
    out = BakedWorldSnapshot{};
    out.Artifact = source;
    bool hasTerrainCell = false;
    bool hasVegetationCell = false;
    for (const auto& cell : source.Cells)
    {
        hasTerrainCell |= cell.HasTerrain;
        hasVegetationCell |= cell.HasVegetation;
        for (const auto& tile : cell.NavTiles) out.NavTiles.push_back(tile);
    }
    if (hasTerrainCell)
    {
        if (!ReconstructTerrain(source, out.Terrain, error)) return false;
        out.HasTerrain = true;
    }
    if (hasVegetationCell)
    {
        if (!ReconstructDensity(source, out.DensityMap, out.SpeciesIds, error))
        {
            return false;
        }
        out.HasVegetation = true;
    }
    return true;
}

bool BakedWorldLoader::ReconstructTerrain(const BakedArtifact& artifact,
    Scene::TerrainComponent& out, std::string& error)
{
    out = Scene::TerrainComponent{};
    TerrainGridInfo info{};
    if (!CollectTerrainGrid(artifact, info, error)) return false;

    uint32_t resolution = 0u;
    for (const auto& cell : artifact.Cells)
    {
        if (!cell.HasTerrain) continue;
        const auto& t = cell.Terrain;
        const std::size_t width = t.QuantizedHeights.size() / t.Resolution;
        if (t.Resolution > kMaxReconstructedResolution ||
            width > kMaxReconstructedResolution ||
            std::abs(t.Spacing() - info.Spacing) > 1e-4f)
        {
            error = "invalid terrain patch dimensions";
            return false;
        }
        const uint32_t maxX = static_cast<uint32_t>(
            std::round((t.Origin.X - info.OriginX) / info.Spacing)) +
            static_cast<uint32_t>(width - 1u);
        const uint32_t maxZ = static_cast<uint32_t>(
            std::round((t.Origin.Z - info.OriginZ) / info.Spacing)) +
            t.Resolution - 1u;
        resolution = std::max(resolution, std::max(maxX, maxZ) + 1u);
    }
    if (resolution < 2u || resolution > kMaxReconstructedResolution)
    {
        error = "reconstructed terrain resolution out of range";
        return false;
    }

    out.Resolution = resolution;
    out.WorldSize = static_cast<float>(resolution - 1u) * info.Spacing;
    out.MinHeight = info.MinHeight;
    out.MaxHeight = info.MaxHeight;
    out.Origin = { info.OriginX, info.OriginY, info.OriginZ };
    const std::size_t total = static_cast<std::size_t>(resolution) * resolution;
    out.QuantizedHeights.assign(total, 0u);
    out.SplatWeights.assign(total * Scene::TerrainComponent::kLayerCount, 0u);
    std::vector<uint8_t> occupied(total, 0u);

    for (const auto& cell : artifact.Cells)
    {
        if (!cell.HasTerrain) continue;
        const auto& t = cell.Terrain;
        const uint32_t width = static_cast<uint32_t>(
            t.QuantizedHeights.size() / t.Resolution);
        const uint32_t x0 = static_cast<uint32_t>(
            std::round((t.Origin.X - info.OriginX) / info.Spacing));
        const uint32_t z0 = static_cast<uint32_t>(
            std::round((t.Origin.Z - info.OriginZ) / info.Spacing));
        for (uint32_t z = 0u; z < t.Resolution; ++z)
        {
            for (uint32_t x = 0u; x < width; ++x)
            {
                const uint32_t gx = x0 + x;
                const uint32_t gz = z0 + z;
                if (gx >= resolution || gz >= resolution)
                {
                    error = "terrain patch exceeds reconstructed grid";
                    return false;
                }
                const std::size_t dst = static_cast<std::size_t>(gz) * resolution + gx;
                const std::size_t src = static_cast<std::size_t>(z) * width + x;
                const uint16_t h = t.QuantizedHeights[src];
                if (occupied[dst] != 0u && out.QuantizedHeights[dst] != h)
                {
                    error = "conflicting shared terrain boundary height";
                    return false;
                }
                out.QuantizedHeights[dst] = h;
                for (uint32_t layer = 0u; layer < Scene::TerrainComponent::kLayerCount; ++layer)
                {
                    const std::size_t splatDst = dst * Scene::TerrainComponent::kLayerCount + layer;
                    const uint8_t w = t.SplatWeights[src * Scene::TerrainComponent::kLayerCount + layer];
                    if (occupied[dst] != 0u && out.SplatWeights[splatDst] != w)
                    {
                        error = "conflicting shared terrain boundary splat weight";
                        return false;
                    }
                    out.SplatWeights[splatDst] = w;
                }
                occupied[dst] = 1u;
            }
        }
    }
    return out.IsValid() || (error = "reconstructed terrain is invalid", false);
}

bool BakedWorldLoader::ReconstructDensity(const BakedArtifact& artifact,
    World::VegetationDensityMap& out, std::vector<uint8_t>& outSpecies,
    std::string& error)
{
    out.Clear();
    outSpecies.clear();
    const BakedVegetationPayload* first = nullptr;
    for (const auto& cell : artifact.Cells)
    {
        if (!cell.HasVegetation) continue;
        if (!first)
        {
            first = &cell.Vegetation;
            continue;
        }
        if (first->Biome != cell.Vegetation.Biome ||
            std::abs(first->WorldSize / static_cast<float>(first->Resolution - 1u) -
                cell.Vegetation.WorldSize /
                    static_cast<float>(cell.Vegetation.Resolution - 1u)) > 1e-4f)
        {
            error = "inconsistent density patch scale in baked artifact";
            return false;
        }
    }
    if (!first)
    {
        error = "baked artifact contains no vegetation patches";
        return false;
    }
    const float spacing = first->WorldSize / static_cast<float>(first->Resolution - 1u);
    uint32_t resolution = 0u;
    for (const auto& cell : artifact.Cells)
    {
        if (!cell.HasVegetation) continue;
        const auto& v = cell.Vegetation;
        if (v.Resolution < 2u || v.Resolution > kMaxReconstructedResolution ||
            v.Values.size() != static_cast<std::size_t>(v.Resolution) * v.Resolution ||
            v.Species.size() != v.Values.size())
        {
            error = "invalid density patch in baked artifact";
            return false;
        }
        const float originX = cell.Coord.X * artifact.CellSize;
        const float originZ = cell.Coord.Z * artifact.CellSize;
        // Baked density patches are stored in the global density grid starting
        // at the cell's world-space corner.
        const auto globalX = static_cast<uint32_t>(std::max(0.0f, std::round(originX / spacing)));
        const auto globalZ = static_cast<uint32_t>(std::max(0.0f, std::round(originZ / spacing)));
        resolution = std::max(resolution, globalX + v.Resolution);
        resolution = std::max(resolution, globalZ + v.Resolution);
    }
    if (resolution < 2u || resolution > kMaxReconstructedResolution)
    {
        error = "reconstructed density resolution out of range";
        return false;
    }
    if (!out.Initialize(resolution,
        static_cast<float>(resolution - 1u) * spacing, first->Biome, 1337u))
    {
        error = "cannot initialize reconstructed density map";
        return false;
    }
    outSpecies.assign(static_cast<std::size_t>(resolution) * resolution, 0u);
    std::vector<uint8_t> occupied(outSpecies.size(), 0u);
    for (const auto& cell : artifact.Cells)
    {
        if (!cell.HasVegetation) continue;
        const auto& v = cell.Vegetation;
        const uint32_t x0 = static_cast<uint32_t>(
            std::max(0.0f, std::round(cell.Coord.X * artifact.CellSize / spacing)));
        const uint32_t z0 = static_cast<uint32_t>(
            std::max(0.0f, std::round(cell.Coord.Z * artifact.CellSize / spacing)));
        for (uint32_t z = 0u; z < v.Resolution; ++z)
        {
            for (uint32_t x = 0u; x < v.Resolution; ++x)
            {
                const uint32_t gx = x0 + x;
                const uint32_t gz = z0 + z;
                if (gx >= resolution || gz >= resolution)
                {
                    error = "density patch exceeds reconstructed grid";
                    return false;
                }
                const std::size_t dst = static_cast<std::size_t>(gz) * resolution + gx;
                const std::size_t src = static_cast<std::size_t>(z) * v.Resolution + x;
                if (occupied[dst] != 0u &&
                    (std::abs(out.At(gx, gz) - v.Values[src]) > 1e-6f ||
                        outSpecies[dst] != v.Species[src]))
                {
                    error = "conflicting shared density boundary value";
                    return false;
                }
                out.Set(gx, gz, v.Values[src]);
                outSpecies[dst] = v.Species[src];
                occupied[dst] = 1u;
            }
        }
    }
    return out.IsValid() || (error = "reconstructed density map is invalid", false);
}

bool BakedWorldLoader::HydrateRoads(const BakedArtifact& artifact,
    World::RoadSystem& out, const World::ITerrainQuery* terrain,
    std::string& error, const Math::Vector3& cameraPosition)
{
    if (!terrain)
    {
        error = "RoadSystem hydration requires a terrain query";
        return false;
    }
    std::map<uint32_t, BakedRoadSpline> uniqueRoads;
    for (const auto& cell : artifact.Cells)
    {
        if (!cell.HasRoads) continue;
        for (const auto& road : cell.Roads.Roads)
        {
            uniqueRoads.emplace(road.RoadId, road);
        }
    }
    out.Initialize(terrain, artifact.RoadConfig);
    for (const auto& [id, road] : uniqueRoads)
    {
        (void)id;
        if (!out.AddRoad(road.RoadId, road.ControlPoints, road.Closed))
        {
            error = "cannot add baked road " + std::to_string(road.RoadId);
            return false;
        }
    }
    out.Update(cameraPosition);
    return true;
}

bool BakedWorldLoader::HydrateNavigation(const BakedArtifact& artifact,
    Gameplay::NavigationSystem& out, std::string& error)
{
    if (!out.IsInitialized())
    {
        error = "NavigationSystem must be initialized before loading baked tiles";
        return false;
    }
    for (const auto& cell : artifact.Cells)
    {
        for (const auto& blob : cell.NavTiles)
        {
            if (!out.LoadTile(blob))
            {
                error = "cannot load baked navmesh tile (" +
                    std::to_string(blob.Coord.X) + "," +
                    std::to_string(blob.Coord.Z) + ")";
                return false;
            }
        }
    }
    return true;
}

} // namespace Aether::Resource::Baking
