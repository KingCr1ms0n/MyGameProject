#include "World/Spline/RoadSystem.h"

#include <algorithm>

#include "World/Spline/RoadSurfaceBuilder.h"

namespace Aether::World
{

void RoadSystem::Initialize(const ITerrainQuery* terrain,
    const RoadConfig& config)
{
    m_terrain = terrain;
    m_config = config;
    m_roads.clear();
    m_cells.clear();
    m_conform.Clear();
    m_network.Clear();
    m_mesh.Clear();
    m_stats = {};
    m_rebuildCount = 0;
}

void RoadSystem::Shutdown() noexcept
{
    m_terrain = nullptr;
    m_roads.clear();
    m_cells.clear();
    m_conform.Clear();
    m_network.Clear();
    m_mesh.Clear();
    m_stats = {};
}

bool RoadSystem::AddRoad(uint32_t roadId,
    const std::vector<RoadControlPoint>& controlPoints, bool closed)
{
    if (roadId == 0u || FindRoad(roadId) != nullptr) return false;
    RoadSpline spline;
    spline.Initialize(roadId, controlPoints, closed,
        m_config.ArcSamplesPerSegment);
    if (!spline.IsValid()) return false;
    m_roads.push_back(std::move(spline));
    return true;
}

bool RoadSystem::AddRoad(const RoadSpline& spline)
{
    if (!spline.IsValid() || spline.GetId() == 0u ||
        FindRoad(spline.GetId()) != nullptr)
    {
        return false;
    }
    m_roads.push_back(spline);
    return true;
}

bool RoadSystem::RemoveRoad(uint32_t roadId) noexcept
{
    const auto it = std::find_if(m_roads.begin(), m_roads.end(),
        [roadId](const RoadSpline& road) { return road.GetId() == roadId; });
    if (it == m_roads.end()) return false;
    m_roads.erase(it);
    return true;
}

const RoadSpline* RoadSystem::FindRoad(uint32_t roadId) const noexcept
{
    for (const RoadSpline& road : m_roads)
    {
        if (road.GetId() == roadId) return &road;
    }
    return nullptr;
}

void RoadSystem::ActivateCell(uint32_t cellId, int32_t cellX, int32_t cellZ)
{
    if (FindCell(cellId) != nullptr) return;
    RoadCell cell;
    cell.CellId = cellId;
    cell.CellX = cellX;
    cell.CellZ = cellZ;
    cell.Size = m_config.CellSize;
    cell.Origin = {
        static_cast<float>(cellX) * m_config.CellSize,
        static_cast<float>(cellZ) * m_config.CellSize
    };
    m_cells.push_back(cell);
}

void RoadSystem::DeactivateCell(uint32_t cellId)
{
    const auto it = std::find_if(m_cells.begin(), m_cells.end(),
        [cellId](const RoadCell& cell) { return cell.CellId == cellId; });
    if (it == m_cells.end()) return;
    m_cells.erase(it);
}

bool RoadSystem::HasCell(uint32_t cellId) const noexcept
{
    return FindCell(cellId) != nullptr;
}

std::vector<uint32_t> RoadSystem::GetCellIds() const
{
    std::vector<uint32_t> ids;
    ids.reserve(m_cells.size());
    for (const RoadCell& cell : m_cells) ids.push_back(cell.CellId);
    return ids;
}

const RoadCell* RoadSystem::FindCell(uint32_t cellId) const noexcept
{
    for (const RoadCell& cell : m_cells)
    {
        if (cell.CellId == cellId) return &cell;
    }
    return nullptr;
}

void RoadSystem::Update(const Math::Vector3& cameraPosition)
{
    if (!m_terrain || !IsInitialized()) return;
    m_cameraPosition = cameraPosition;
    Rebuild();
}

void RoadSystem::Rebuild()
{
    ++m_rebuildCount;
    for (RoadCell& cell : m_cells)
    {
        cell.VertexCount = 0;
        cell.TriangleCount = 0;
    }
    m_conform.Build(m_roads, *m_terrain, m_config);
    m_network.Build(m_roads, m_config);
    RoadSurfaceBuilder::Build(m_conform.GetStations(), m_cells,
        m_config, m_cameraPosition, m_mesh);
    RebuildStats();
}

void RoadSystem::RebuildStats()
{
    m_stats = {};
    m_stats.RoadCount = static_cast<uint32_t>(m_roads.size());
    m_stats.ActiveCellCount = static_cast<uint32_t>(m_cells.size());
    m_stats.RoadCellCount = static_cast<uint32_t>(m_mesh.Cells.size());
    m_stats.VertexCount = static_cast<uint32_t>(m_mesh.Vertices.size());
    m_stats.TriangleCount = static_cast<uint32_t>(m_mesh.Indices.size() / 3u);
    m_stats.ConformStationCount = m_conform.GetStationCount();
    m_stats.MaxClearanceError = m_conform.GetMaxClearanceError();
    m_stats.CutVolume = m_conform.GetCutVolume();
    m_stats.FillVolume = m_conform.GetFillVolume();
    for (const RoadSpline& road : m_roads)
    {
        m_stats.TotalRoadLength += road.GetTotalLength();
    }
}

} // namespace Aether::World
