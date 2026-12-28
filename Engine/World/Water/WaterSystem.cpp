#include "World/Water/WaterSystem.h"

#include <algorithm>
#include <cmath>

#include "World/Water/WaterBuoyancy.h"
#include "World/Water/WaterShoreline.h"
#include "World/Water/WaterWaves.h"

namespace Aether::World
{

void WaterSystem::Initialize(const ITerrainQuery* terrain,
    const WaterConfig& config)
{
    m_terrain = terrain;
    m_config = config;
    m_waveParams = config.Waves;
    m_waveParams.WaterLevel = config.WaterLevel;
    m_cells.clear();
    m_mesh.Clear();
    m_stats = {};
    m_rebuildCount = 0;
    m_dirty = true;
}

void WaterSystem::Shutdown() noexcept
{
    m_terrain = nullptr;
    m_cells.clear();
    m_mesh.Clear();
    m_stats = {};
    m_dirty = true;
}

void WaterSystem::ActivateCell(uint32_t cellId, int32_t cellX, int32_t cellZ)
{
    if (FindCell(cellId) != nullptr) return;
    WaterCell cell;
    cell.CellId = cellId;
    cell.CellX = cellX;
    cell.CellZ = cellZ;
    cell.Size = m_config.CellSize;
    cell.Origin = {
        static_cast<float>(cellX) * m_config.CellSize,
        static_cast<float>(cellZ) * m_config.CellSize
    };
    m_cells.push_back(cell);
    m_dirty = true;
}

void WaterSystem::DeactivateCell(uint32_t cellId)
{
    const auto it = std::find_if(m_cells.begin(), m_cells.end(),
        [cellId](const WaterCell& cell) { return cell.CellId == cellId; });
    if (it == m_cells.end()) return;
    m_cells.erase(it);
    m_dirty = true;
}

bool WaterSystem::HasCell(uint32_t cellId) const noexcept
{
    return FindCell(cellId) != nullptr;
}

std::vector<uint32_t> WaterSystem::GetCellIds() const
{
    std::vector<uint32_t> ids;
    ids.reserve(m_cells.size());
    for (const WaterCell& cell : m_cells) ids.push_back(cell.CellId);
    return ids;
}

const WaterCell* WaterSystem::FindCell(uint32_t cellId) const noexcept
{
    for (const WaterCell& cell : m_cells)
    {
        if (cell.CellId == cellId) return &cell;
    }
    return nullptr;
}

void WaterSystem::Update(const Math::Vector3& cameraPosition, float timeSeconds)
{
    if (!m_terrain || !IsInitialized()) return;
    m_cameraPosition = cameraPosition;
    m_timeSeconds = timeSeconds;
    m_waveParams.TimeSeconds = timeSeconds;
    m_waveParams.WaterLevel = m_config.WaterLevel;
    RebuildMesh(cameraPosition);
    m_dirty = false;
}

void WaterSystem::RebuildMesh(const Math::Vector3& cameraPosition)
{
    m_mesh.Clear();
    m_mesh.WaterLevel = m_config.WaterLevel;
    m_mesh.TimeSeconds = m_timeSeconds;
    m_stats = {};
    ++m_rebuildCount;

    const uint32_t segments = std::max(1u, m_config.CellSegments);
    const uint32_t stride = segments + 1u;
    const float cellSize = m_config.CellSize;
    const float cullRadius = m_config.MaxCullDistance + cellSize;
    const float waterLevel = m_config.WaterLevel;
    const uint32_t maxCells = std::max(1u, m_config.MaxActiveCells);

    for (WaterCell& cell : m_cells)
    {
        if (m_stats.ActiveCellCount >= maxCells) break;
        const float centerX = cell.Origin.X + cell.Size * 0.5f;
        const float centerZ = cell.Origin.Y + cell.Size * 0.5f;
        const float dx = centerX - cameraPosition.X;
        const float dz = centerZ - cameraPosition.Z;
        if (dx * dx + dz * dz > cullRadius * cullRadius) continue;

        ++m_stats.ActiveCellCount;
        const uint32_t vertexStart = static_cast<uint32_t>(m_mesh.Vertices.size());
        const uint32_t indexStart = static_cast<uint32_t>(m_mesh.Indices.size());
        std::vector<float> stillDepths;
        stillDepths.reserve(static_cast<std::size_t>(stride) * stride);

        for (uint32_t j = 0; j < stride; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(segments);
            const float worldZ = cell.Origin.Y + v * cell.Size;
            for (uint32_t i = 0; i < stride; ++i)
            {
                const float u = static_cast<float>(i) / static_cast<float>(segments);
                const float worldX = cell.Origin.X + u * cell.Size;
                const float terrainHeight = m_terrain->HeightAt(worldX, worldZ);
                const float stillDepth = waterLevel - terrainHeight;
                stillDepths.push_back(stillDepth);

                Math::Vector3 displacement;
                Math::Vector3 normal;
                float crest = 0.0f;
                WaterWaves::Sample(worldX, worldZ, m_waveParams,
                    displacement, normal, crest);
                float surfaceY = waterLevel + displacement.Y;
                if (m_config.ClampToShore && stillDepth < 0.05f)
                {
                    surfaceY = terrainHeight + 0.02f;
                }

                WaterVertex vertex;
                vertex.Position = {
                    worldX + displacement.X, surfaceY, worldZ + displacement.Z
                };
                vertex.Depth = stillDepth;
                vertex.Normal = normal;
                vertex.Foam = WaterShoreline::FoamWeight(
                    stillDepth, m_config.FoamWidth, crest);
                vertex.UV = { u, v };
                vertex.WaveHeight = displacement.Y;
                m_mesh.Vertices.push_back(vertex);
                ++m_stats.VertexCount;
                if (vertex.Foam > 0.25f) ++m_stats.ShoreVertexCount;
                if (stillDepth > m_stats.MaxDepth) m_stats.MaxDepth = stillDepth;
            }
        }

        auto emitTriangle = [this, &cell, &stillDepths, vertexStart](
            uint32_t a, uint32_t b, uint32_t c)
        {
            if (stillDepths[a] <= 0.0f &&
                stillDepths[b] <= 0.0f &&
                stillDepths[c] <= 0.0f)
            {
                return;
            }
            m_mesh.Indices.push_back(vertexStart + a);
            m_mesh.Indices.push_back(vertexStart + b);
            m_mesh.Indices.push_back(vertexStart + c);
            ++cell.TriangleCount;
            ++m_stats.TriangleCount;
        };

        for (uint32_t j = 0; j < segments; ++j)
        {
            for (uint32_t i = 0; i < segments; ++i)
            {
                const uint32_t i00 = j * stride + i;
                const uint32_t i01 = (j + 1u) * stride + i;
                const uint32_t i10 = j * stride + i + 1u;
                const uint32_t i11 = (j + 1u) * stride + i + 1u;
                // Left-handed Y-up winding with upward-facing normal.
                emitTriangle(i00, i01, i10);
                emitTriangle(i10, i01, i11);
            }
        }

        cell.VertexCount = static_cast<uint32_t>(
            m_mesh.Vertices.size()) - vertexStart;
        cell.HasWater = cell.TriangleCount > 0u;
        if (cell.HasWater) ++m_stats.WaterCellCount;
        (void)indexStart;
    }
}

WaterBuoyancyResult WaterSystem::ComputeBuoyancy(
    const Math::Vector3& bodyPosition,
    const Math::Vector3& bodyVelocity,
    float volume,
    float mass) const noexcept
{
    return WaterBuoyancy::Evaluate(
        bodyPosition, bodyVelocity, volume, mass, m_config, m_waveParams);
}

} // namespace Aether::World
