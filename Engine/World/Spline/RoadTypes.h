#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "Core/Math/Vector2.h"
#include "Core/Math/Vector3.h"

namespace Aether::World
{

// OW-015 data contract (see Docs/Architecture/RoadDataContract.md).
// All distances are in meters, XZ is horizontal (Y-up), and UV is expressed
// in world meters divided by TextureTileMeters so adjacent cells/roads tile
// seamlessly without per-cell UV seams.

struct RoadControlPoint
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f }; // Y is a hint; conformance uses ITerrainQuery
    float Width = 6.0f;                          // paved width (meters)
    float ShoulderWidth = 1.0f;                  // shoulder on each side
    float BankAngle = 0.0f;                      // radians, positive banks right side up
    float SurfaceType = 0.0f;                    // 0 = paved, 1 = gravel, 2 = dirt
};

struct RoadConfig
{
    float CellSize = 64.0f;
    float StationSpacing = 2.0f;                 // longitudinal sampling step
    float BlendWidth = 2.0f;                     // shoulder-to-terrain transition
    float ConformOffset = 0.04f;                 // minimum clearance over raw terrain
    float CrownHeight = 0.08f;                   // center crown above edge
    float MaxGrade = 0.22f;                      // max |dY/dS| after longitudinal smoothing
    float SmoothingRadius = 5.0f;                // meters of moving-average terrain profile
    float TextureTileMeters = 4.0f;
    float MaxCullDistance = 256.0f;
    float NodeSnapRadius = 3.0f;                 // endpoint merging radius
    float IntersectionRadius = 4.0f;             // centerline crossing radius
    uint32_t ArcSamplesPerSegment = 24u;
    uint32_t MaxActiveCells = 64u;
    bool ApplyEarthworksToSurface = true;        // clamp rendered surface above raw terrain
};

// A point/frame along the arc-length parameterized spline.
struct RoadFrame
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 Tangent{ 0.0f, 0.0f, 1.0f };  // forward (horizontal-ish)
    Math::Vector3 Right{ 1.0f, 0.0f, 0.0f };    // banking applied
    Math::Vector3 Normal{ 0.0f, 1.0f, 0.0f };   // surface normal (banking applied)
    float Width = 6.0f;
    float ShoulderWidth = 1.0f;
    float BankAngle = 0.0f;
    float SurfaceType = 0.0f;
    float ArcLength = 0.0f;
    float Curvature = 0.0f;                      // 1/radius, signed
};

// Lateral cross-section station used for mesh generation and conformance.
// Lateral is normalized so that |Lateral| <= 1 is the paved roadway,
// 1 < |Lateral| <= ShoulderRatio is the shoulder, and beyond is the blend band.
struct RoadStations
{
    static constexpr std::array<float, 11> Lateral = {
        -1.60f, -1.25f, -1.0f, -0.75f, -0.40f, 0.0f,
         0.40f,  0.75f,  1.0f,  1.25f,  1.60f
    };
    static constexpr std::size_t Count = 11u;
    static constexpr float ShoulderRatio = 1.25f;
    static constexpr float BlendRatio = 1.60f;
};

struct RoadCrossSectionSample
{
    float Lateral = 0.0f;        // signed lateral offset in meters
    float SurfaceHeight = 0.0f;  // rendered road/transition height
    float TerrainHeight = 0.0f;  // raw ITerrainQuery height
    float EarthworkDelta = 0.0f; // signed cut/fill to apply to terrain
    float SurfaceWeight = 0.0f;  // 1 = pavement, 0 = natural terrain
    float ShoulderWeight = 0.0f; // 1 = shoulder/gravel, 0 = pavement or terrain
};

struct RoadConformStation
{
    uint32_t RoadId = 0;
    float ArcLength = 0.0f;
    RoadFrame Frame;
    float TerrainCenterHeight = 0.0f;
    float ProfileHeight = 0.0f;    // smoothed + grade-limited center height
    float SignedCutFill = 0.0f;    // ProfileHeight - TerrainCenterHeight
    float MaxClearanceError = 0.0f;
    std::array<RoadCrossSectionSample, RoadStations::Count> Samples;
};

struct RoadCell
{
    uint32_t CellId = 0;
    int32_t CellX = 0;
    int32_t CellZ = 0;
    Math::Vector2 Origin{ 0.0f, 0.0f };
    float Size = 64.0f;
    uint32_t VertexCount = 0;
    uint32_t TriangleCount = 0;
};

// 48-byte GPU-ready vertex matching Road.hlsl.
struct RoadVertex
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    float EdgeMask = 0.0f;       // 0 at center, 1 at transition edge
    Math::Vector3 Normal{ 0.0f, 1.0f, 0.0f };
    float ShoulderMask = 0.0f;   // 0 = paved, 1 = shoulder
    Math::Vector2 UV{ 0.0f, 0.0f };
    float SurfaceType = 0.0f;    // 0 = paved, 1 = gravel, 2 = dirt
    float CutFill = 0.0f;        // signed earthwork meters
};
static_assert(sizeof(RoadVertex) == 48, "RoadVertex layout mismatch");

struct RoadMeshData
{
    std::vector<RoadVertex> Vertices;
    std::vector<uint32_t> Indices;
    std::vector<RoadCell> Cells;

    bool IsEmpty() const noexcept { return Indices.empty(); }
    void Clear() noexcept
    {
        Vertices.clear();
        Indices.clear();
        Cells.clear();
    }
};

struct RoadStats
{
    uint32_t RoadCount = 0;
    uint32_t ActiveCellCount = 0;
    uint32_t RoadCellCount = 0;
    uint32_t VertexCount = 0;
    uint32_t TriangleCount = 0;
    uint32_t ConformStationCount = 0;
    float TotalRoadLength = 0.0f;
    float MaxClearanceError = 0.0f;
    float CutVolume = 0.0f;
    float FillVolume = 0.0f;
};

// Topology contract consumed by OW-017 Navigation Mesh.
struct RoadNode
{
    uint32_t Id = 0;
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    std::vector<uint32_t> Neighbors;
    std::vector<uint32_t> EdgeIds;
};

struct RoadEdge
{
    uint32_t Id = 0;
    uint32_t From = 0;
    uint32_t To = 0;
    uint32_t RoadId = 0;
    float Length = 0.0f;
};

struct RoadIntersection
{
    uint32_t Id = 0;
    uint32_t NodeId = 0; // matching RoadNode::Id used by OW-017 Navigation
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    std::vector<uint32_t> EdgeIds;
    float Radius = 4.0f;
};

} // namespace Aether::World
