#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"

namespace Aether::Gameplay
{

// OW-017 navigation contract (see Docs/Architecture/NavigationDataContract.md).
// Coordinates are engine left-handed Y-up meters, matching ITerrainQuery and
// OW-016 CharacterController. A NavCellCoord identifies a World Partition
// 64 m x 64 m cell; the corresponding Detour tile uses the same XZ grid index.
struct NavCellCoord
{
    int32_t X = 0;
    int32_t Z = 0;

    friend constexpr bool operator==(NavCellCoord, NavCellCoord) noexcept = default;
    friend constexpr auto operator<=>(NavCellCoord, NavCellCoord) noexcept = default;
};

namespace NavArea
{
    constexpr unsigned char Null = 0;
    constexpr unsigned char Ground = 1;
    constexpr unsigned char Road = 2;
    constexpr unsigned char OffMesh = 3;
}

namespace NavFlags
{
    constexpr unsigned short Walk = 1u;
    constexpr unsigned short OffMesh = 2u;
}

struct NavMeshConfig
{
    float CellSize = 64.0f;                 // World Partition cell / Detour tile size (m)
    float VoxelSize = 0.5f;                 // Recast cs (m)
    float VoxelHeight = 0.15f;              // Recast ch (m)
    float AgentRadius = 0.35f;              // matches CharacterComponent radius
    float AgentHeight = 1.8f;               // matches character capsule height
    float AgentMaxClimb = 0.45f;            // matches MaxStepHeight
    float AgentMaxSlopeDegrees = 48.0f;     // matches MaxSlopeDegrees
    float MaxSimplificationError = 1.3f;    // contour simplification
    float MaxEdgeLength = 12.0f;            // max polygon edge length (m)
    float MinRegionArea = 2.0f;             // m^2
    float MergeRegionArea = 6.0f;           // m^2
    float DetailSampleDistance = 6.0f;      // Recast m_detailSampleDist
    float DetailSampleMaxError = 1.0f;      // Recast m_detailSampleMaxError
    float VerticalPadding = 2.0f;           // heightfield bounds padding (m)
    float MaxBakeHeight = 64.0f;            // query vertical search half-extent (m)
    uint32_t MaxTiles = 1024u;              // dtNavMesh tile capacity
    uint32_t MaxPolysPerTile = 2048u;       // dtNavMesh polygon budget per tile
    uint32_t MaxPathPolyCount = 512u;       // A* corridor capacity
    uint32_t MaxStraightPathPoints = 128u;  // funnel-smoothed waypoint capacity
    uint32_t QueryNodePoolSize = 4096u;     // dtNavMeshQuery node pool
    uint32_t PartitionType = 1u;            // 0 = Watershed, 1 = Monotone, 2 = Layer
};

// Axis-aligned blocking volume used for dynamic obstacles and baked static
// collision proxies (e.g. PhysicsWorld static boxes). Voxels covered by an
// obstacle are carved as RC_NULL_AREA, so agent radius erosion keeps characters
// clear of the geometry.
struct NavObstacleBox
{
    uint32_t Id = 0;
    Math::Vector3 Min{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 Max{ 0.0f, 0.0f, 0.0f };
};

// Traversable point-to-point connection (ladders, jumps, doors, teleports).
// The link is attached to the tile containing Start; End may be in the same
// tile or in an adjacent tile.
struct OffMeshLink
{
    uint32_t Id = 0;
    Math::Vector3 Start{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 End{ 0.0f, 0.0f, 0.0f };
    float Radius = 0.5f;
    bool Bidirectional = true;
    unsigned char Area = NavArea::OffMesh;
};

struct NavPathPoint
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    unsigned char Area = NavArea::Ground;
    bool OffMeshConnection = false;
    uint32_t UserId = 0;
};

struct NavPathResult
{
    bool Success = false;
    std::vector<NavPathPoint> Points;
    float TotalLength = 0.0f;
    uint32_t CorridorPolyCount = 0;
};

// Binary Detour tile payload suitable for World Partition streaming and
// OW-020 WorldBaker artifacts.
struct NavTileBlob
{
    NavCellCoord Coord;
    int32_t TileX = 0;
    int32_t TileZ = 0;
    std::vector<uint8_t> Data;
};

struct NavMeshStats
{
    uint32_t LoadedTileCount = 0;
    uint32_t PolygonCount = 0;
    uint32_t OffMeshLinkCount = 0;
    uint32_t DynamicObstacleCount = 0;
    uint32_t VoxelCount = 0;
    uint32_t RebuildCount = 0;
    double TotalBakeMs = 0.0;
    double LastBakeMs = 0.0;
    double LastQueryMs = 0.0;
    std::size_t TileMemoryBytes = 0;
};

// Frozen OW-017 query interface consumed by OW-018 NPC path following and
// OW-024 open-world integration. All methods are safe after cell unload.
class INavigationQuery
{
public:
    virtual ~INavigationQuery() = default;

    virtual bool IsCellLoaded(NavCellCoord cell) const noexcept = 0;
    virtual bool ProjectPoint(
        const Math::Vector3& point, Math::Vector3& outProjected,
        float searchRadius = 4.0f) const noexcept = 0;
    virtual NavPathResult FindPath(
        const Math::Vector3& start, const Math::Vector3& end,
        float maxPathLength = 0.0f) const noexcept = 0;
    virtual bool HasLineOfSight(
        const Math::Vector3& start, const Math::Vector3& end) const noexcept = 0;
    virtual bool AddDynamicObstacle(uint32_t id, const NavObstacleBox& box) = 0;
    virtual bool RemoveDynamicObstacle(uint32_t id) = 0;
    virtual const NavMeshStats& GetStats() const noexcept = 0;
};

} // namespace Aether::Gameplay

namespace std
{
template <>
struct hash<Aether::Gameplay::NavCellCoord>
{
    size_t operator()(Aether::Gameplay::NavCellCoord c) const noexcept
    {
        const uint64_t x = static_cast<uint32_t>(c.X);
        const uint64_t z = static_cast<uint32_t>(c.Z);
        return static_cast<size_t>((x << 32) | z);
    }
};
} // namespace std
