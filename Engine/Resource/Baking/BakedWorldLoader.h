#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Resource/Baking/BakedArtifactFormat.h"
#include "Scene/Component/TerrainComponent.h"
#include "World/Spline/RoadSystem.h"
#include "World/Vegetation/VegetationDensityMap.h"

namespace Aether::Gameplay
{
class NavigationSystem;
}

namespace Aether::World
{
class ITerrainQuery;
}

namespace Aether::Resource::Baking
{

// Runtime-facing view of a validated baked artifact. All reconstructed arrays
// are independent of the file bytes, so the artifact buffer can be discarded
// after loading.
struct BakedWorldSnapshot
{
    BakedArtifact Artifact;
    Scene::TerrainComponent Terrain;
    World::VegetationDensityMap DensityMap;
    std::vector<uint8_t> SpeciesIds;
    std::vector<Gameplay::NavTileBlob> NavTiles;
    bool HasTerrain = false;
    bool HasVegetation = false;
};

class BakedWorldLoader
{
public:
    static bool LoadFromFile(const std::filesystem::path& path,
        BakedWorldSnapshot& out, std::string& error);
    static bool LoadFromArtifact(const BakedArtifact& artifact,
        BakedWorldSnapshot& out, std::string& error);

    // Reassembles a single world-space TerrainComponent from per-cell patches.
    // Shared boundary vertices are verified for exact equality.
    static bool ReconstructTerrain(const BakedArtifact& artifact,
        Scene::TerrainComponent& out, std::string& error);

    // Reassembles a world-space VegetationDensityMap from per-cell patches.
    static bool ReconstructDensity(const BakedArtifact& artifact,
        World::VegetationDensityMap& out, std::vector<uint8_t>& outSpecies,
        std::string& error);

    // Fills a RoadSystem with baked splines using the baked RoadConfig.
    static bool HydrateRoads(const BakedArtifact& artifact,
        World::RoadSystem& out, const World::ITerrainQuery* terrain,
        std::string& error, const Math::Vector3& cameraPosition = {});

    // Loads baked Detour tiles into an already-initialized NavigationSystem.
    static bool HydrateNavigation(const BakedArtifact& artifact,
        Gameplay::NavigationSystem& out, std::string& error);
};

} // namespace Aether::Resource::Baking
