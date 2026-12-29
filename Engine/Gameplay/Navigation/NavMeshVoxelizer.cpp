#include "Gameplay/Navigation/NavMeshVoxelizer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>

#include "DetourNavMesh.h"
#include "DetourNavMeshBuilder.h"
#include "Recast.h"
#include "World/Spline/RoadSystem.h"
#include "World/Terrain/ITerrainQuery.h"

namespace Aether::Gameplay
{
namespace
{

using Clock = std::chrono::steady_clock;

struct Geometry
{
    std::vector<float> Vertices;      // 3 floats per vertex
    std::vector<int> Indices;         // 3 indices per triangle
    std::vector<unsigned char> Areas; // 1 area id per triangle
    uint32_t TriangleCount() const noexcept {
        return static_cast<uint32_t>(Indices.size() / 3);
    }
};

struct CellBounds
{
    float TileBMin[3]{};
    float TileBMax[3]{};
    float BMin[3]{};     // expanded by border for Recast heightfield
    float BMax[3]{};
    int Width = 0;
    int Height = 0;
    int BorderSize = 0;
};

void AppendQuad(Geometry& g, const Math::Vector3& a, const Math::Vector3& b,
    const Math::Vector3& c, const Math::Vector3& d, unsigned char area) noexcept
{
    const int base = static_cast<int>(g.Vertices.size() / 3);
    g.Vertices.push_back(a.X); g.Vertices.push_back(a.Y); g.Vertices.push_back(a.Z);
    g.Vertices.push_back(b.X); g.Vertices.push_back(b.Y); g.Vertices.push_back(b.Z);
    g.Vertices.push_back(c.X); g.Vertices.push_back(c.Y); g.Vertices.push_back(c.Z);
    g.Vertices.push_back(d.X); g.Vertices.push_back(d.Y); g.Vertices.push_back(d.Z);
    g.Indices.push_back(base + 0); g.Indices.push_back(base + 1); g.Indices.push_back(base + 2);
    g.Indices.push_back(base + 0); g.Indices.push_back(base + 2); g.Indices.push_back(base + 3);
    g.Areas.push_back(area);
    g.Areas.push_back(area);
}

void AppendObstacleBox(Geometry& g, const Math::Vector3& lo,
    const Math::Vector3& hi, unsigned char area) noexcept
{
    // Six faces of the box; null-area spans carve the volume out of the
    // Recast heightfield so agent radius erosion keeps the character clear.
    const Math::Vector3 p000{ lo.X, lo.Y, lo.Z };
    const Math::Vector3 p100{ hi.X, lo.Y, lo.Z };
    const Math::Vector3 p110{ hi.X, lo.Y, hi.Z };
    const Math::Vector3 p010{ lo.X, lo.Y, hi.Z };
    const Math::Vector3 p001{ lo.X, hi.Y, lo.Z };
    const Math::Vector3 p101{ hi.X, hi.Y, lo.Z };
    const Math::Vector3 p111{ hi.X, hi.Y, hi.Z };
    const Math::Vector3 p011{ lo.X, hi.Y, hi.Z };
    AppendQuad(g, p001, p101, p111, p011, area); // top
    AppendQuad(g, p000, p010, p110, p100, area); // bottom
    AppendQuad(g, p000, p100, p101, p001, area); // -Z
    AppendQuad(g, p010, p011, p111, p110, area); // +Z
    AppendQuad(g, p000, p001, p011, p010, area); // -X
    AppendQuad(g, p100, p110, p111, p101, area); // +X
}

// OW-015 road conformance query: returns road surface height and whether (x,z)
// lies on the paved roadway or shoulder. Stations are produced by RoadSystem::Update.
struct RoadSurfaceQuery
{
    const Aether::World::RoadSystem* Roads = nullptr;
    float MaxStationDistanceSq = 400.0f; // 20 m search radius

    bool Sample(float x, float z, float terrainHeight,
        float& outHeight, bool& outOnRoad) const noexcept
    {
        outHeight = terrainHeight;
        outOnRoad = false;
        if (!Roads || !Roads->GetConform().IsBuilt())
        {
            return false;
        }
        const auto& stations = Roads->GetConform().GetStations();
        float bestDistSq = MaxStationDistanceSq;
        const Aether::World::RoadConformStation* best = nullptr;
        float bestLateral = 0.0f;
        for (const auto& station : stations)
        {
            const float dx = x - station.Frame.Position.X;
            const float dz = z - station.Frame.Position.Z;
            const float distSq = dx * dx + dz * dz;
            if (distSq >= bestDistSq)
            {
                continue;
            }
            const float lateral = dx * station.Frame.Right.X + dz * station.Frame.Right.Z;
            const float halfWidth = station.Frame.Width * 0.5f +
                station.Frame.ShoulderWidth + Roads->GetConfig().BlendWidth;
            if (std::fabs(lateral) > halfWidth + station.Frame.Width * 0.5f)
            {
                continue;
            }
            bestDistSq = distSq;
            best = &station;
            bestLateral = lateral;
        }
        if (!best)
        {
            return false;
        }
        const float halfWidth = best->Frame.Width * 0.5f;
        const float shoulder = best->Frame.ShoulderWidth;
        const float scale = halfWidth + shoulder > 0.001f
            ? (halfWidth + shoulder) : 1.0f;
        const float normalized = std::clamp(bestLateral / scale, -1.6f, 1.6f);
        // Cross-section samples store SurfaceHeight (world Y) at 11 lateral stops.
        const float t = (std::fabs(normalized) / 1.6f) *
            static_cast<float>(Aether::World::RoadStations::Count - 1);
        const int idx0 = std::clamp(static_cast<int>(t), 0,
            static_cast<int>(Aether::World::RoadStations::Count) - 1);
        const int idx1 = std::min(idx0 + 1,
            static_cast<int>(Aether::World::RoadStations::Count) - 1);
        const float frac = t - static_cast<float>(idx0);
        const float roadY = best->Samples[idx0].SurfaceHeight * (1.0f - frac) +
            best->Samples[idx1].SurfaceHeight * frac;
        outHeight = std::max(roadY, terrainHeight + 0.01f);
        outOnRoad = std::fabs(normalized) <= 1.25f;
        return true;
    }
};

CellBounds ComputeBounds(const NavMeshConfig& config, NavCellCoord coord,
    const World::ITerrainQuery* terrain, const RoadSurfaceQuery& roadQuery)
{
    CellBounds b;
    const float cs = std::max(config.VoxelSize, 0.05f);
    const int walkableRadius = std::max(1, static_cast<int>(
        std::ceilf(config.AgentRadius / cs)));
    b.BorderSize = walkableRadius + 3;
    b.TileBMin[0] = static_cast<float>(coord.X) * config.CellSize;
    b.TileBMin[1] = -std::numeric_limits<float>::max();
    b.TileBMin[2] = static_cast<float>(coord.Z) * config.CellSize;
    b.TileBMax[0] = b.TileBMin[0] + config.CellSize;
    b.TileBMax[1] = std::numeric_limits<float>::max();
    b.TileBMax[2] = b.TileBMin[2] + config.CellSize;
    b.BMin[0] = b.TileBMin[0] - b.BorderSize * cs;
    b.BMin[2] = b.TileBMin[2] - b.BorderSize * cs;
    b.BMax[0] = b.TileBMax[0] + b.BorderSize * cs;
    b.BMax[2] = b.TileBMax[2] + b.BorderSize * cs;
    b.Width = std::max(1, static_cast<int>(std::ceilf((b.BMax[0] - b.BMin[0]) / cs)));
    b.Height = std::max(1, static_cast<int>(std::ceilf((b.BMax[2] - b.BMin[2]) / cs)));

    float yMin = std::numeric_limits<float>::max();
    float yMax = -std::numeric_limits<float>::max();
    constexpr int Samples = 5;
    for (int iz = 0; iz < Samples; ++iz)
    {
        const float z = b.BMin[2] + (b.BMax[2] - b.BMin[2]) *
            (static_cast<float>(iz) / (Samples - 1));
        for (int ix = 0; ix < Samples; ++ix)
        {
            const float x = b.BMin[0] + (b.BMax[0] - b.BMin[0]) *
                (static_cast<float>(ix) / (Samples - 1));
            const float h = terrain ? terrain->HeightAt(x, z) : 0.0f;
            float roadY = h;
            bool onRoad = false;
            roadQuery.Sample(x, z, h, roadY, onRoad);
            yMin = std::min(yMin, h);
            yMax = std::max(yMax, roadY);
        }
    }
    if (yMin > yMax)
    {
        yMin = 0.0f;
        yMax = 0.0f;
    }
    b.BMin[1] = yMin - config.VerticalPadding;
    b.BMax[1] = yMax + config.AgentHeight + config.VerticalPadding;
    b.TileBMin[1] = b.BMin[1];
    b.TileBMax[1] = b.BMax[1];
    return b;
}

Geometry GenerateCellGeometry(const NavMeshConfig& config, const CellBounds& b,
    const World::ITerrainQuery* terrain, const RoadSurfaceQuery& roadQuery,
    const std::vector<NavObstacleBox>& obstacles)
{
    Geometry g;
    const float cs = std::max(config.VoxelSize, 0.05f);
    const int nx = b.Width;
    const int nz = b.Height;
    const int vertCount = (nx + 1) * (nz + 1);
    g.Vertices.reserve(static_cast<std::size_t>(vertCount) * 3);
    g.Indices.reserve(static_cast<std::size_t>(nx * nz) * 6);
    g.Areas.reserve(static_cast<std::size_t>(nx * nz) * 2);

    std::vector<unsigned char> vertexRoad(static_cast<std::size_t>(vertCount), 0);
    for (int iz = 0; iz <= nz; ++iz)
    {
        const float z = b.BMin[2] + iz * cs;
        for (int ix = 0; ix <= nx; ++ix)
        {
            const float x = b.BMin[0] + ix * cs;
            const float h = terrain ? terrain->HeightAt(x, z) : 0.0f;
            float roadY = h;
            bool onRoad = false;
            roadQuery.Sample(x, z, h, roadY, onRoad);
            g.Vertices.push_back(x);
            g.Vertices.push_back(roadY);
            g.Vertices.push_back(z);
            vertexRoad[static_cast<std::size_t>(iz * (nx + 1) + ix)] = onRoad ? 1 : 0;
        }
    }
    for (int iz = 0; iz < nz; ++iz)
    {
        for (int ix = 0; ix < nx; ++ix)
        {
            const int v00 = iz * (nx + 1) + ix;
            const int v10 = v00 + 1;
            const int v01 = v00 + (nx + 1);
            const int v11 = v01 + 1;
            const bool anyRoad = vertexRoad[v00] || vertexRoad[v10] ||
                vertexRoad[v01] || vertexRoad[v11];
            const unsigned char area = anyRoad ? NavArea::Road : NavArea::Ground;
            // Recast computes normals with e1 x e2; with X right and Z forward
            // this winding yields +Y (walkable) in the engine's left-handed space.
            g.Indices.push_back(v00); g.Indices.push_back(v11); g.Indices.push_back(v10);
            g.Indices.push_back(v00); g.Indices.push_back(v01); g.Indices.push_back(v11);
            g.Areas.push_back(area);
            g.Areas.push_back(area);
        }
    }

    const float pad = b.BorderSize * cs;
    for (const auto& box : obstacles)
    {
        if (box.Max.X < b.BMin[0] - pad || box.Min.X > b.BMax[0] + pad ||
            box.Max.Z < b.BMin[2] - pad || box.Min.Z > b.BMax[2] + pad)
        {
            continue;
        }
        AppendObstacleBox(g, box.Min, box.Max, NavArea::Null);
    }
    return g;
}

struct RecastDeleter
{
    void operator()(rcHeightfield* p) const noexcept { rcFreeHeightField(p); }
    void operator()(rcCompactHeightfield* p) const noexcept { rcFreeCompactHeightfield(p); }
    void operator()(rcContourSet* p) const noexcept { rcFreeContourSet(p); }
    void operator()(rcPolyMesh* p) const noexcept { rcFreePolyMesh(p); }
    void operator()(rcPolyMeshDetail* p) const noexcept { rcFreePolyMeshDetail(p); }
};

struct DetourDataDeleter
{
    void operator()(unsigned char* p) const noexcept { dtFree(p); }
};

class DiagnosticContext final : public rcContext
{
public:
    DiagnosticContext() : rcContext(true) {}

protected:
    void doLog(rcLogCategory category, const char* msg, int) override
    {
        if (category == RC_LOG_ERROR || category == RC_LOG_WARNING)
        {
            std::cerr << "[NavMesh] " << msg << '\n';
        }
    }
};

} // namespace

bool NavMeshVoxelizer::BuildTile(
    const NavMeshConfig& config,
    const World::ITerrainQuery* terrain,
    const World::RoadSystem* roads,
    const std::vector<NavObstacleBox>& obstacles,
    const std::vector<OffMeshLink>& links,
    NavCellCoord coord,
    NavTileBuildResult& result)
{
    result = NavTileBuildResult{};
    const auto startTime = Clock::now();
    if (!terrain || !terrain->HasTerrain())
    {
        return false;
    }

    DiagnosticContext ctx;
    const float cs = std::max(config.VoxelSize, 0.05f);
    const float ch = std::max(config.VoxelHeight, 0.05f);
    RoadSurfaceQuery roadQuery{ roads };
    const CellBounds b = ComputeBounds(config, coord, terrain, roadQuery);
    const Geometry g = GenerateCellGeometry(config, b, terrain, roadQuery, obstacles);
    result.TriangleCount = g.TriangleCount();
    if (g.Indices.empty())
    {
        return false;
    }

    std::vector<unsigned char> triAreas(static_cast<std::size_t>(g.TriangleCount()), RC_NULL_AREA);
    rcMarkWalkableTriangles(&ctx, config.AgentMaxSlopeDegrees,
        g.Vertices.data(), static_cast<int>(g.Vertices.size() / 3),
        g.Indices.data(), static_cast<int>(g.TriangleCount()), triAreas.data());
    for (std::size_t i = 0; i < triAreas.size(); ++i)
    {
        if (triAreas[i] == RC_WALKABLE_AREA)
        {
            triAreas[i] = g.Areas[i];
        }
    }

    std::unique_ptr<rcHeightfield, RecastDeleter> hf(rcAllocHeightfield());
    std::unique_ptr<rcCompactHeightfield, RecastDeleter> chf(rcAllocCompactHeightfield());
    std::unique_ptr<rcContourSet, RecastDeleter> cset(rcAllocContourSet());
    std::unique_ptr<rcPolyMesh, RecastDeleter> pmesh(rcAllocPolyMesh());
    std::unique_ptr<rcPolyMeshDetail, RecastDeleter> dmesh(rcAllocPolyMeshDetail());
    if (!hf || !chf || !cset || !pmesh || !dmesh)
    {
        return false;
    }

    if (!rcCreateHeightfield(&ctx, *hf, b.Width, b.Height, b.BMin, b.BMax, cs, ch))
    {
        return false;
    }
    const int walkableHeight = std::max(1, static_cast<int>(std::ceilf(config.AgentHeight / ch)));
    const int walkableClimb = std::max(1, static_cast<int>(std::ceilf(config.AgentMaxClimb / ch)));
    const int walkableRadius = std::max(1, static_cast<int>(std::ceilf(config.AgentRadius / cs)));
    if (!rcRasterizeTriangles(&ctx, g.Vertices.data(), static_cast<int>(g.Vertices.size() / 3),
        g.Indices.data(), triAreas.data(), static_cast<int>(g.TriangleCount()),
        *hf, walkableClimb))
    {
        return false;
    }
    result.VoxelCount = static_cast<uint32_t>(b.Width * b.Height);

    rcFilterLowHangingWalkableObstacles(&ctx, walkableClimb, *hf);
    rcFilterLedgeSpans(&ctx, walkableHeight, walkableClimb, *hf);
    rcFilterWalkableLowHeightSpans(&ctx, walkableHeight, *hf);

    if (!rcBuildCompactHeightfield(&ctx, walkableHeight, walkableClimb, *hf, *chf))
    {
        return false;
    }
    if (!rcErodeWalkableArea(&ctx, walkableRadius, *chf))
    {
        return false;
    }

    const float cellArea = cs * cs;
    const int minRegionArea = std::max(1, static_cast<int>(
        std::ceilf(config.MinRegionArea / cellArea)));
    const int mergeRegionArea = std::max(minRegionArea, static_cast<int>(
        std::ceilf(config.MergeRegionArea / cellArea)));
    if (config.PartitionType == 0)
    {
        if (!rcBuildDistanceField(&ctx, *chf) ||
            !rcBuildRegions(&ctx, *chf, b.BorderSize, minRegionArea, mergeRegionArea))
        {
            return false;
        }
    }
    else if (config.PartitionType == 2)
    {
        if (!rcBuildLayerRegions(&ctx, *chf, b.BorderSize, minRegionArea))
        {
            return false;
        }
    }
    else
    {
        if (!rcBuildRegionsMonotone(&ctx, *chf, b.BorderSize, minRegionArea, mergeRegionArea))
        {
            return false;
        }
    }

    const int maxEdgeLenVoxels = std::max(1, static_cast<int>(
        std::roundf(config.MaxEdgeLength / cs)));
    if (!rcBuildContours(&ctx, *chf, config.MaxSimplificationError,
        maxEdgeLenVoxels, *cset))
    {
        return false;
    }
    if (cset->nconts == 0 || !rcBuildPolyMesh(&ctx, *cset, DT_VERTS_PER_POLYGON, *pmesh))
    {
        return false;
    }
    if (pmesh->nverts >= 0xffff ||
        !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf,
            config.DetailSampleDistance, config.DetailSampleMaxError, *dmesh))
    {
        return false;
    }
    if (pmesh->npolys == 0)
    {
        return false;
    }

    for (int i = 0; i < pmesh->npolys; ++i)
    {
        if (pmesh->areas[i] == RC_WALKABLE_AREA)
        {
            pmesh->areas[i] = NavArea::Ground;
        }
        if (pmesh->areas[i] == NavArea::Ground ||
            pmesh->areas[i] == NavArea::Road ||
            pmesh->areas[i] == NavArea::OffMesh)
        {
            pmesh->flags[i] = NavFlags::Walk;
        }
    }

    std::vector<float> offMeshVerts;
    std::vector<float> offMeshRad;
    std::vector<unsigned short> offMeshFlags;
    std::vector<unsigned char> offMeshAreas;
    std::vector<unsigned char> offMeshDir;
    std::vector<unsigned int> offMeshUserIds;
    for (const auto& link : links)
    {
        if (link.Start.X < b.TileBMin[0] || link.Start.X >= b.TileBMax[0] ||
            link.Start.Z < b.TileBMin[2] || link.Start.Z >= b.TileBMax[2])
        {
            continue;
        }
        offMeshVerts.push_back(link.Start.X);
        offMeshVerts.push_back(link.Start.Y);
        offMeshVerts.push_back(link.Start.Z);
        offMeshVerts.push_back(link.End.X);
        offMeshVerts.push_back(link.End.Y);
        offMeshVerts.push_back(link.End.Z);
        offMeshRad.push_back(std::max(link.Radius, 0.1f));
        offMeshFlags.push_back(NavFlags::Walk | NavFlags::OffMesh);
        offMeshAreas.push_back(link.Area == NavArea::Null ? NavArea::OffMesh : link.Area);
        offMeshDir.push_back(link.Bidirectional ? DT_OFFMESH_CON_BIDIR : 0);
        offMeshUserIds.push_back(link.Id);
    }

    dtNavMeshCreateParams params;
    std::memset(&params, 0, sizeof(params));
    params.verts = pmesh->verts;
    params.vertCount = pmesh->nverts;
    params.polys = pmesh->polys;
    params.polyAreas = pmesh->areas;
    params.polyFlags = pmesh->flags;
    params.polyCount = pmesh->npolys;
    params.nvp = pmesh->nvp;
    params.detailMeshes = dmesh->meshes;
    params.detailVerts = dmesh->verts;
    params.detailVertsCount = dmesh->nverts;
    params.detailTris = dmesh->tris;
    params.detailTriCount = dmesh->ntris;
    params.offMeshConVerts = offMeshVerts.empty() ? nullptr : offMeshVerts.data();
    params.offMeshConRad = offMeshRad.empty() ? nullptr : offMeshRad.data();
    params.offMeshConFlags = offMeshFlags.empty() ? nullptr : offMeshFlags.data();
    params.offMeshConAreas = offMeshAreas.empty() ? nullptr : offMeshAreas.data();
    params.offMeshConDir = offMeshDir.empty() ? nullptr : offMeshDir.data();
    params.offMeshConUserID = offMeshUserIds.empty() ? nullptr : offMeshUserIds.data();
    params.offMeshConCount = static_cast<int>(offMeshRad.size());
    params.walkableHeight = config.AgentHeight;
    params.walkableRadius = config.AgentRadius;
    params.walkableClimb = config.AgentMaxClimb;
    params.tileX = coord.X;
    params.tileY = coord.Z;
    params.tileLayer = 0;
    std::memcpy(params.bmin, b.TileBMin, sizeof(params.bmin));
    std::memcpy(params.bmax, b.TileBMax, sizeof(params.bmax));
    params.cs = cs;
    params.ch = ch;
    params.buildBvTree = true;

    unsigned char* navData = nullptr;
    int navDataSize = 0;
    if (!dtCreateNavMeshData(&params, &navData, &navDataSize) || !navData)
    {
        return false;
    }
    std::unique_ptr<unsigned char, DetourDataDeleter> guard(navData);
    result.Data.assign(navData, navData + navDataSize);
    result.PolygonCount = static_cast<uint32_t>(pmesh->npolys);
    result.BakeMs = std::chrono::duration<double, std::milli>(
        Clock::now() - startTime).count();
    return true;
}

} // namespace Aether::Gameplay
