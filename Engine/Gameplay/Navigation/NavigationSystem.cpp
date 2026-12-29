#include "Gameplay/Navigation/NavigationSystem.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "DetourNavMesh.h"
#include "DetourNavMeshBuilder.h"
#include "DetourNavMeshQuery.h"
#include "Gameplay/Navigation/NavMeshVoxelizer.h"
#include "World/Spline/RoadSystem.h"
#include "World/Terrain/ITerrainQuery.h"

namespace Aether::Gameplay
{
namespace
{
using Clock = std::chrono::steady_clock;
} // namespace

struct NavigationSystem::Impl
{
    NavMeshConfig Config;
    const World::ITerrainQuery* Terrain = nullptr;
    const World::RoadSystem* Roads = nullptr;
    dtNavMesh* NavMesh = nullptr;
    dtNavMeshQuery* Query = nullptr;
    dtQueryFilter Filter;
    std::unordered_map<NavCellCoord, dtTileRef> Tiles;
    std::vector<OffMeshLink> OffMeshLinks;
    std::unordered_map<uint32_t, NavObstacleBox> Obstacles;
    std::vector<NavObstacleBox> ObstacleList;
    NavMeshStats Stats;
    bool Initialized = false;

    void RebuildQuery() noexcept
    {
        if (Query)
        {
            dtFreeNavMeshQuery(Query);
            Query = nullptr;
        }
        Query = dtAllocNavMeshQuery();
        if (Query)
        {
            Query->init(NavMesh, static_cast<int>(Config.QueryNodePoolSize));
        }
    }

    void RefreshStats() noexcept
    {
        Stats.LoadedTileCount = static_cast<uint32_t>(Tiles.size());
        Stats.OffMeshLinkCount = static_cast<uint32_t>(OffMeshLinks.size());
        Stats.DynamicObstacleCount = static_cast<uint32_t>(Obstacles.size());
        Stats.PolygonCount = 0;
        Stats.VoxelCount = 0;
        Stats.TileMemoryBytes = 0;
        const float cs = std::max(Config.VoxelSize, 0.05f);
        const int radius = std::max(1, static_cast<int>(
            std::ceilf(Config.AgentRadius / cs)));
        const int border = radius + 3;
        const int side = static_cast<int>(std::ceilf((Config.CellSize +
            2.0f * border * cs) / cs));
        for (const auto& pair : Tiles)
        {
            const dtMeshTile* tile = NavMesh ? NavMesh->getTileByRef(pair.second) : nullptr;
            if (!tile || !tile->header)
            {
                continue;
            }
            Stats.PolygonCount += static_cast<uint32_t>(tile->header->polyCount);
            Stats.TileMemoryBytes += static_cast<std::size_t>(tile->dataSize);
            Stats.VoxelCount += static_cast<uint32_t>(side * side);
        }
    }
};

NavigationSystem::NavigationSystem()
    : m_impl(std::make_unique<Impl>())
{
}

NavigationSystem::~NavigationSystem()
{
    Shutdown();
}

bool NavigationSystem::Initialize(const NavMeshConfig& config,
    const World::ITerrainQuery* terrain, const World::RoadSystem* roads)
{
    Shutdown();
    if (!terrain || !terrain->HasTerrain())
    {
        return false;
    }
    m_impl->Config = config;
    m_impl->Terrain = terrain;
    m_impl->Roads = roads;
    m_impl->Filter.setIncludeFlags(NavFlags::Walk);
    m_impl->Filter.setExcludeFlags(0);
    m_impl->Filter.setAreaCost(NavArea::Ground, 1.0f);
    m_impl->Filter.setAreaCost(NavArea::Road, 0.65f);
    m_impl->Filter.setAreaCost(NavArea::OffMesh, 1.0f);

    dtNavMeshParams params;
    std::memset(&params, 0, sizeof(params));
    params.orig[0] = 0.0f;
    params.orig[1] = 0.0f;
    params.orig[2] = 0.0f;
    params.tileWidth = config.CellSize;
    params.tileHeight = config.CellSize;
    params.maxTiles = static_cast<int>(config.MaxTiles);
    params.maxPolys = static_cast<int>(config.MaxTiles * config.MaxPolysPerTile);

    m_impl->NavMesh = dtAllocNavMesh();
    if (!m_impl->NavMesh || dtStatusFailed(m_impl->NavMesh->init(&params)))
    {
        Shutdown();
        return false;
    }
    m_impl->RebuildQuery();
    m_impl->Initialized = m_impl->Query != nullptr;
    return m_impl->Initialized;
}

void NavigationSystem::Shutdown() noexcept
{
    if (m_impl->NavMesh)
    {
        for (const auto& pair : m_impl->Tiles)
        {
            m_impl->NavMesh->removeTile(pair.second, nullptr, nullptr);
        }
        dtFreeNavMesh(m_impl->NavMesh);
        m_impl->NavMesh = nullptr;
    }
    if (m_impl->Query)
    {
        dtFreeNavMeshQuery(m_impl->Query);
        m_impl->Query = nullptr;
    }
    m_impl->Tiles.clear();
    m_impl->OffMeshLinks.clear();
    m_impl->Obstacles.clear();
    m_impl->ObstacleList.clear();
    m_impl->Stats = NavMeshStats{};
    m_impl->Terrain = nullptr;
    m_impl->Roads = nullptr;
    m_impl->Initialized = false;
}

bool NavigationSystem::IsInitialized() const noexcept
{
    return m_impl->Initialized;
}

const NavMeshConfig& NavigationSystem::GetConfig() const noexcept
{
    return m_impl->Config;
}

bool NavigationSystem::IsCellLoaded(NavCellCoord cell) const noexcept
{
    return m_impl->Tiles.find(cell) != m_impl->Tiles.end();
}

std::vector<NavCellCoord> NavigationSystem::GetLoadedCells() const
{
    std::vector<NavCellCoord> result;
    result.reserve(m_impl->Tiles.size());
    for (const auto& pair : m_impl->Tiles)
    {
        result.push_back(pair.first);
    }
    std::sort(result.begin(), result.end(),
        [](NavCellCoord a, NavCellCoord b) {
            return a.X != b.X ? a.X < b.X : a.Z < b.Z;
        });
    return result;
}

bool NavigationSystem::DeactivateCell(NavCellCoord cell) noexcept
{
    if (!m_impl->Initialized)
    {
        return false;
    }
    const auto it = m_impl->Tiles.find(cell);
    if (it == m_impl->Tiles.end())
    {
        return false;
    }
    m_impl->NavMesh->removeTile(it->second, nullptr, nullptr);
    m_impl->Tiles.erase(it);
    m_impl->RebuildQuery();
    m_impl->RefreshStats();
    return true;
}

bool NavigationSystem::BakeCell(NavCellCoord cell)
{
    if (!m_impl->Initialized)
    {
        return false;
    }
    const auto startTime = Clock::now();
    if (IsCellLoaded(cell))
    {
        DeactivateCell(cell);
    }

    NavTileBuildResult built;
    const bool ok = NavMeshVoxelizer::BuildTile(m_impl->Config,
        m_impl->Terrain, m_impl->Roads, m_impl->ObstacleList,
        m_impl->OffMeshLinks, cell, built);
    if (!ok || built.Data.empty())
    {
        m_impl->RebuildQuery();
        m_impl->RefreshStats();
        return false;
    }

    unsigned char* data = static_cast<unsigned char*>(
        dtAlloc(static_cast<int>(built.Data.size()), DT_ALLOC_PERM));
    if (!data)
    {
        return false;
    }
    std::memcpy(data, built.Data.data(), built.Data.size());
    dtTileRef ref = 0;
    if (dtStatusFailed(m_impl->NavMesh->addTile(data,
        static_cast<int>(built.Data.size()), DT_TILE_FREE_DATA, 0, &ref)))
    {
        dtFree(data);
        return false;
    }
    m_impl->Tiles[cell] = ref;
    m_impl->RebuildQuery();
    m_impl->RefreshStats();
    const double bakeMs = built.BakeMs + std::chrono::duration<double, std::milli>(
        Clock::now() - startTime).count();
    m_impl->Stats.LastBakeMs = bakeMs;
    m_impl->Stats.TotalBakeMs += bakeMs;
    m_impl->Stats.RebuildCount += 1;
    return true;
}

bool NavigationSystem::ActivateCell(NavCellCoord cell)
{
    if (IsCellLoaded(cell))
    {
        return true;
    }
    return BakeCell(cell);
}

bool NavigationSystem::BakeArea(NavCellCoord minCell, NavCellCoord maxCell)
{
    if (!m_impl->Initialized)
    {
        return false;
    }
    bool any = false;
    for (int32_t z = minCell.Z; z <= maxCell.Z; ++z)
    {
        for (int32_t x = minCell.X; x <= maxCell.X; ++x)
        {
            any |= BakeCell(NavCellCoord{ x, z });
        }
    }
    return any;
}

std::vector<NavTileBlob> NavigationSystem::ExportTiles() const
{
    std::vector<NavTileBlob> blobs;
    blobs.reserve(m_impl->Tiles.size());
    for (const auto& pair : m_impl->Tiles)
    {
        const dtMeshTile* tile = m_impl->NavMesh->getTileByRef(pair.second);
        if (!tile || !tile->data || tile->dataSize <= 0)
        {
            continue;
        }
        NavTileBlob blob;
        blob.Coord = pair.first;
        blob.TileX = pair.first.X;
        blob.TileZ = pair.first.Z;
        blob.Data.assign(tile->data, tile->data + tile->dataSize);
        blobs.push_back(std::move(blob));
    }
    return blobs;
}

bool NavigationSystem::LoadTile(const NavTileBlob& blob)
{
    if (!m_impl->Initialized || blob.Data.size() < sizeof(dtMeshHeader))
    {
        return false;
    }
    const auto* header = reinterpret_cast<const dtMeshHeader*>(blob.Data.data());
    if (header->magic != DT_NAVMESH_MAGIC || header->version != DT_NAVMESH_VERSION ||
        header->x != blob.TileX || header->y != blob.TileZ)
    {
        return false;
    }
    if (IsCellLoaded(blob.Coord))
    {
        DeactivateCell(blob.Coord);
    }
    unsigned char* data = static_cast<unsigned char*>(
        dtAlloc(static_cast<int>(blob.Data.size()), DT_ALLOC_PERM));
    if (!data)
    {
        return false;
    }
    std::memcpy(data, blob.Data.data(), blob.Data.size());
    dtTileRef ref = 0;
    if (dtStatusFailed(m_impl->NavMesh->addTile(data,
        static_cast<int>(blob.Data.size()), DT_TILE_FREE_DATA, 0, &ref)))
    {
        dtFree(data);
        return false;
    }
    m_impl->Tiles[blob.Coord] = ref;
    m_impl->RebuildQuery();
    m_impl->RefreshStats();
    return true;
}

void NavigationSystem::RebuildCellsOverlapping(const Math::Vector3& min,
    const Math::Vector3& max)
{
    if (!m_impl->Initialized)
    {
        return;
    }
    const float cellSize = m_impl->Config.CellSize;
    const float pad = cellSize; // neighbor tiles share border geometry
    const int32_t x0 = static_cast<int32_t>(std::floor((min.X - pad) / cellSize));
    const int32_t x1 = static_cast<int32_t>(std::floor((max.X + pad) / cellSize));
    const int32_t z0 = static_cast<int32_t>(std::floor((min.Z - pad) / cellSize));
    const int32_t z1 = static_cast<int32_t>(std::floor((max.Z + pad) / cellSize));
    for (int32_t z = z0; z <= z1; ++z)
    {
        for (int32_t x = x0; x <= x1; ++x)
        {
            const NavCellCoord cell{ x, z };
            if (IsCellLoaded(cell))
            {
                BakeCell(cell);
            }
        }
    }
}

bool NavigationSystem::AddOffMeshLink(const OffMeshLink& link)
{
    if (!m_impl->Initialized || link.Id == 0)
    {
        return false;
    }
    for (auto& existing : m_impl->OffMeshLinks)
    {
        if (existing.Id == link.Id)
        {
            existing = link;
            m_impl->RebuildQuery();
            RebuildCellsOverlapping(link.Start, link.End);
            return true;
        }
    }
    m_impl->OffMeshLinks.push_back(link);
    m_impl->RebuildQuery();
    RebuildCellsOverlapping(link.Start, link.End);
    return true;
}

bool NavigationSystem::RemoveOffMeshLink(uint32_t id)
{
    const auto before = m_impl->OffMeshLinks.size();
    OffMeshLink removed;
    for (const auto& link : m_impl->OffMeshLinks)
    {
        if (link.Id == id)
        {
            removed = link;
            break;
        }
    }
    m_impl->OffMeshLinks.erase(std::remove_if(m_impl->OffMeshLinks.begin(),
        m_impl->OffMeshLinks.end(),
        [id](const OffMeshLink& link) { return link.Id == id; }),
        m_impl->OffMeshLinks.end());
    if (m_impl->OffMeshLinks.size() == before)
    {
        return false;
    }
    m_impl->RebuildQuery();
    RebuildCellsOverlapping(removed.Start, removed.End);
    return true;
}

std::vector<OffMeshLink> NavigationSystem::GetOffMeshLinks() const noexcept
{
    return m_impl->OffMeshLinks;
}

bool NavigationSystem::AddDynamicObstacle(uint32_t id, const NavObstacleBox& box)
{
    if (!m_impl->Initialized || id == 0)
    {
        return false;
    }
    NavObstacleBox stored = box;
    stored.Id = id;
    for (auto& existing : m_impl->ObstacleList)
    {
        if (existing.Id == id)
        {
            existing = stored;
            m_impl->Obstacles[id] = stored;
            RebuildCellsOverlapping(stored.Min, stored.Max);
            return true;
        }
    }
    m_impl->Obstacles[id] = stored;
    m_impl->ObstacleList.push_back(stored);
    RebuildCellsOverlapping(stored.Min, stored.Max);
    return true;
}

bool NavigationSystem::RemoveDynamicObstacle(uint32_t id)
{
    const auto it = m_impl->Obstacles.find(id);
    if (it == m_impl->Obstacles.end())
    {
        return false;
    }
    const NavObstacleBox removed = it->second;
    m_impl->Obstacles.erase(it);
    m_impl->ObstacleList.erase(std::remove_if(m_impl->ObstacleList.begin(),
        m_impl->ObstacleList.end(),
        [id](const NavObstacleBox& box) { return box.Id == id; }),
        m_impl->ObstacleList.end());
    RebuildCellsOverlapping(removed.Min, removed.Max);
    return true;
}

std::vector<NavObstacleBox> NavigationSystem::GetDynamicObstacles() const noexcept
{
    return m_impl->ObstacleList;
}

bool NavigationSystem::ProjectPoint(const Math::Vector3& point,
    Math::Vector3& outProjected, float searchRadius) const noexcept
{
    if (!m_impl->Initialized || !m_impl->Query)
    {
        return false;
    }
    const float center[3] = { point.X, point.Y, point.Z };
    const float halfExtents[3] = { std::max(searchRadius, 0.5f),
        m_impl->Config.MaxBakeHeight, std::max(searchRadius, 0.5f) };
    dtPolyRef ref = 0;
    float nearest[3] = { point.X, point.Y, point.Z };
    const dtStatus status = m_impl->Query->findNearestPoly(
        center, halfExtents, &m_impl->Filter, &ref, nearest);
    if (dtStatusFailed(status) || ref == 0)
    {
        return false;
    }
    outProjected = Math::Vector3(nearest[0], nearest[1], nearest[2]);
    return true;
}

NavPathResult NavigationSystem::FindPath(const Math::Vector3& start,
    const Math::Vector3& end, float maxPathLength) const noexcept
{
    NavPathResult result;
    if (!m_impl->Initialized || !m_impl->Query)
    {
        return result;
    }
    const auto startTime = Clock::now();
    const float halfExtents[3] = { 4.0f, m_impl->Config.MaxBakeHeight, 4.0f };
    const float sPos[3] = { start.X, start.Y, start.Z };
    const float ePos[3] = { end.X, end.Y, end.Z };
    dtPolyRef startRef = 0, endRef = 0;
    float startNearest[3] = { start.X, start.Y, start.Z };
    float endNearest[3] = { end.X, end.Y, end.Z };
    if (dtStatusFailed(m_impl->Query->findNearestPoly(sPos, halfExtents,
        &m_impl->Filter, &startRef, startNearest)) ||
        dtStatusFailed(m_impl->Query->findNearestPoly(ePos, halfExtents,
            &m_impl->Filter, &endRef, endNearest)) ||
        startRef == 0 || endRef == 0)
    {
        m_impl->Stats.LastQueryMs = std::chrono::duration<double, std::milli>(
            Clock::now() - startTime).count();
        return result;
    }

    const int maxPath = static_cast<int>(m_impl->Config.MaxPathPolyCount);
    std::vector<dtPolyRef> corridor(static_cast<std::size_t>(maxPath), 0);
    int corridorCount = 0;
    const dtStatus pathStatus = m_impl->Query->findPath(startRef, endRef,
        startNearest, endNearest, &m_impl->Filter, corridor.data(),
        &corridorCount, maxPath);
    // Detour reports unreachable goals as DT_SUCCESS | DT_PARTIAL_RESULT with
    // a best-guess corridor; only an exact goal connection counts as success.
    if (dtStatusFailed(pathStatus) || dtStatusDetail(pathStatus, DT_PARTIAL_RESULT))
    {
        m_impl->Stats.LastQueryMs = std::chrono::duration<double, std::milli>(
            Clock::now() - startTime).count();
        return result;
    }
    result.CorridorPolyCount = static_cast<uint32_t>(corridorCount);

    const int maxPoints = static_cast<int>(m_impl->Config.MaxStraightPathPoints);
    std::vector<float> straight(static_cast<std::size_t>(maxPoints) * 3, 0.0f);
    std::vector<unsigned char> flags(static_cast<std::size_t>(maxPoints), 0);
    std::vector<dtPolyRef> refs(static_cast<std::size_t>(maxPoints), 0);
    int pointCount = 0;
    const dtStatus straightStatus = m_impl->Query->findStraightPath(
        startNearest, endNearest, corridor.data(), corridorCount,
        straight.data(), flags.data(), refs.data(), &pointCount, maxPoints,
        DT_STRAIGHTPATH_AREA_CROSSINGS);
    if (dtStatusFailed(straightStatus) || pointCount == 0)
    {
        m_impl->Stats.LastQueryMs = std::chrono::duration<double, std::milli>(
            Clock::now() - startTime).count();
        return result;
    }

    result.Points.reserve(static_cast<std::size_t>(pointCount));
    for (int i = 0; i < pointCount; ++i)
    {
        NavPathPoint pt;
        pt.Position = Math::Vector3(
            straight[static_cast<std::size_t>(i) * 3 + 0],
            straight[static_cast<std::size_t>(i) * 3 + 1],
            straight[static_cast<std::size_t>(i) * 3 + 2]);
        pt.OffMeshConnection = (flags[static_cast<std::size_t>(i)] &
            DT_STRAIGHTPATH_OFFMESH_CONNECTION) != 0;
        unsigned char area = NavArea::Ground;
        if (refs[static_cast<std::size_t>(i)] != 0)
        {
            m_impl->NavMesh->getPolyArea(refs[static_cast<std::size_t>(i)], &area);
        }
        pt.Area = area;
        if (pt.OffMeshConnection && !m_impl->OffMeshLinks.empty())
        {
            for (const auto& link : m_impl->OffMeshLinks)
            {
                if (std::fabs(pt.Position.X - link.Start.X) < 0.1f &&
                    std::fabs(pt.Position.Z - link.Start.Z) < 0.1f)
                {
                    pt.UserId = link.Id;
                    break;
                }
            }
        }
        if (i > 0)
        {
            result.TotalLength += (pt.Position - result.Points.back().Position).Length();
        }
        result.Points.push_back(pt);
    }
    result.Success = (maxPathLength <= 0.0f || result.TotalLength <= maxPathLength);
    m_impl->Stats.LastQueryMs = std::chrono::duration<double, std::milli>(
        Clock::now() - startTime).count();
    return result;
}

bool NavigationSystem::HasLineOfSight(const Math::Vector3& start,
    const Math::Vector3& end) const noexcept
{
    if (!m_impl->Initialized || !m_impl->Query)
    {
        return false;
    }
    const float halfExtents[3] = { 4.0f, m_impl->Config.MaxBakeHeight, 4.0f };
    const float sPos[3] = { start.X, start.Y, start.Z };
    const float ePos[3] = { end.X, end.Y, end.Z };
    dtPolyRef startRef = 0;
    float nearest[3] = { start.X, start.Y, start.Z };
    if (dtStatusFailed(m_impl->Query->findNearestPoly(sPos, halfExtents,
        &m_impl->Filter, &startRef, nearest)) || startRef == 0)
    {
        return false;
    }
    dtRaycastHit hit;
    std::memset(&hit, 0, sizeof(hit));
    const dtStatus status = m_impl->Query->raycast(startRef, sPos, ePos,
        &m_impl->Filter, 0, &hit);
    return dtStatusSucceed(status) && hit.t >= 1.0f;
}

const NavMeshStats& NavigationSystem::GetStats() const noexcept
{
    return m_impl->Stats;
}

} // namespace Aether::Gameplay
