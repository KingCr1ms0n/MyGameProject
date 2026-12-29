#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "Gameplay/Navigation/NavigationTypes.h"
#include "Scene/Component/TerrainComponent.h"
#include "World/Spline/RoadTypes.h"
#include "World/Vegetation/VegetationTypes.h"
#include "World/WorldSpace.h"

namespace Aether::Resource::Baking
{

// OW-020 frozen engine baked artifact format.
//
// Little-endian binary container with a fixed 72-byte header, FNV-1a 64-bit
// header and payload checksums, explicit version/compatibility range and
// sorted per-WorldPartition-cell payloads. Encoding is byte-for-byte
// deterministic for a given BakedArtifact; no raw struct padding, timestamps
// or absolute paths are ever written.
constexpr uint32_t kBakedArtifactVersion = 1u;
constexpr uint32_t kBakedArtifactMinCompatibleVersion = 1u;
constexpr std::size_t kBakedArtifactHeaderSize = 72u;
constexpr std::size_t kBakedArtifactHeaderChecksumOffset = 64u;
constexpr char kBakedArtifactMagic[8] = { 'A', 'E', 'T', 'H', 'B', 'A', 'K', '1' };

enum class VersionStatus : uint8_t
{
    Compatible = 0,
    TooNew,
    TooOld,
    InvalidMagic,
    InvalidHeader
};

const char* VersionStatusToString(VersionStatus status) noexcept;
VersionStatus CheckArtifactVersion(std::span<const uint8_t> bytes) noexcept;

struct BakedVegetationPayload
{
    uint32_t Resolution = 0u;
    float WorldSize = 0.0f;
    World::VegetationBiome Biome = World::VegetationBiome::Grassland;
    std::vector<float> Values;
    std::vector<uint8_t> Species;
};

struct BakedRoadSpline
{
    uint32_t RoadId = 0u;
    bool Closed = false;
    std::vector<World::RoadControlPoint> ControlPoints;
};

struct BakedRoadPayload
{
    std::vector<BakedRoadSpline> Roads; // sorted by RoadId
};

struct BakedCell
{
    World::CellCoord Coord{};
    uint64_t SourceHash = 0u; // FNV-1a of canonical cell source (incremental key)

    bool HasTerrain = false;
    Scene::TerrainComponent Terrain; // standalone patch; HeightAt in world space

    bool HasVegetation = false;
    BakedVegetationPayload Vegetation;

    bool HasRoads = false;
    BakedRoadPayload Roads;

    bool HasNavMesh = false;
    std::vector<Gameplay::NavTileBlob> NavTiles;
};

struct BakedArtifact
{
    uint32_t Version = kBakedArtifactVersion;
    float CellSize = 64.0f;
    uint64_t SourceHash = 0u;
    Gameplay::NavMeshConfig NavConfig;
    World::RoadConfig RoadConfig;
    std::vector<BakedCell> Cells; // strictly sorted by (Z, X)

    bool Encode(std::vector<uint8_t>& out) const;
    bool EncodeToFile(const std::filesystem::path& path) const;

    static bool Decode(std::span<const uint8_t> bytes,
        BakedArtifact& out, std::string& error);
    static bool DecodeFromFile(const std::filesystem::path& path,
        BakedArtifact& out, std::string& error);

    // Full validation: magic, version, header checksum, payload checksum and
    // structural decoding. Intended for GamePackager --verify-only.
    static bool VerifyFile(const std::filesystem::path& path, std::string& error);
};

} // namespace Aether::Resource::Baking
