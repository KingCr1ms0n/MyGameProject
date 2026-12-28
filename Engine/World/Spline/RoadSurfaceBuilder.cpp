#include "World/Spline/RoadSurfaceBuilder.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>

namespace Aether::World
{

Math::Vector3 RoadSurfaceBuilder::SamplePosition(
    const RoadConformStation& station, std::size_t lateralIndex) noexcept
{
    const RoadCrossSectionSample& sample =
        station.Samples[lateralIndex];
    const Math::Vector3 lateralOffset = station.Frame.Right * sample.Lateral;
    return {
        station.Frame.Position.X + lateralOffset.X,
        sample.SurfaceHeight,
        station.Frame.Position.Z + lateralOffset.Z
    };
}

void RoadSurfaceBuilder::Build(const std::vector<RoadConformStation>& stations,
        std::vector<RoadCell>& activeCells,
    const RoadConfig& config,
    const Math::Vector3& cameraPosition,
    RoadMeshData& outMesh)
{
    outMesh.Clear();
    if (stations.empty() || activeCells.empty()) return;

    const float cellSize = std::max(1.0f, config.CellSize);
    const float tile = std::max(0.25f, config.TextureTileMeters);
    const float cullRadius = config.MaxCullDistance + cellSize;
    const float cullRadiusSq = cullRadius * cullRadius;

    // Active cell lookup by grid coordinate so each triangle is emitted once.
    std::unordered_map<uint64_t, RoadCell*> cellByGrid;
    cellByGrid.reserve(activeCells.size() * 2u);
    for (RoadCell& cell : activeCells)
    {
        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cell.CellX)) << 32) |
                             static_cast<uint32_t>(cell.CellZ);
        cellByGrid[key] = &cell;
    }

    // Global vertex grid: [station][lateral]. Adjacent stations share road id
    // and generate ribbon quads; different roads never connect.
    const std::size_t stationCount = stations.size();
    constexpr std::size_t kColumns = RoadStations::Count;
    std::vector<Math::Vector3> positions(stationCount * kColumns);
    for (std::size_t i = 0; i < stationCount; ++i)
    {
        for (std::size_t j = 0; j < kColumns; ++j)
        {
            positions[i * kColumns + j] = SamplePosition(stations[i], j);
        }
    }

    const auto positionAt = [&positions](std::size_t i, std::size_t j)
        -> const Math::Vector3&
    {
        return positions[i * kColumns + j];
    };

    struct CellBuildState
    {
        RoadCell* Cell = nullptr;
        std::unordered_map<uint32_t, uint32_t> VertexRemap;
    };
    std::unordered_map<uint32_t, CellBuildState> states;

    const auto appendVertex = [&](uint32_t cellId, uint32_t globalIndex,
        const RoadConformStation& station, std::size_t lateralIndex) -> uint32_t
    {
        auto& state = states[cellId];
        const auto it = state.VertexRemap.find(globalIndex);
        if (it != state.VertexRemap.end()) return it->second;

        const std::size_t i = globalIndex / kColumns;
        const std::size_t j = globalIndex % kColumns;
        const auto& p = positionAt(i, j);

        // Smooth normal from neighboring station/lateral tangents.
        const std::size_t iPrev = (i > 0u && stations[i - 1u].RoadId == station.RoadId)
            ? i - 1u : i;
        const std::size_t iNext = (i + 1u < stationCount &&
            stations[i + 1u].RoadId == station.RoadId) ? i + 1u : i;
        const std::size_t jPrev = j > 0u ? j - 1u : 0u;
        const std::size_t jNext = j + 1u < kColumns ? j + 1u : kColumns - 1u;
        const Math::Vector3 along = positionAt(iNext, j) - positionAt(iPrev, j);
        const Math::Vector3 across = positionAt(i, jNext) - positionAt(i, jPrev);
        Math::Vector3 normal = along.Cross(across);
        if (normal.Y < 0.0f) normal = -normal;
        normal = normal.Normalize();
        if (normal.LengthSquared() < 0.5f) normal = Math::Vector3::UnitY();

        const RoadCrossSectionSample& sample = station.Samples[lateralIndex];
        const float absN = std::fabs(RoadStations::Lateral[lateralIndex]);
        RoadVertex vertex;
        vertex.Position = p;
        vertex.EdgeMask = Math::Clamp(
            (absN - 1.0f) / (RoadStations::BlendRatio - 1.0f), 0.0f, 1.0f);
        vertex.Normal = normal;
        vertex.ShoulderMask = sample.ShoulderWeight;
        vertex.UV = { sample.Lateral / tile, station.ArcLength / tile };
        vertex.SurfaceType = station.Frame.SurfaceType;
        vertex.CutFill = sample.EarthworkDelta;

        const uint32_t localIndex =
            static_cast<uint32_t>(outMesh.Vertices.size());
        outMesh.Vertices.push_back(vertex);
        state.VertexRemap[globalIndex] = localIndex;
        return localIndex;
    };

    for (std::size_t i = 0u; i + 1u < stationCount; ++i)
    {
        const RoadConformStation& a = stations[i];
        const RoadConformStation& b = stations[i + 1u];
        if (a.RoadId != b.RoadId) continue;

        for (std::size_t j = 0u; j + 1u < kColumns; ++j)
        {
            const uint32_t i00 = static_cast<uint32_t>(i * kColumns + j);
            const uint32_t i10 = static_cast<uint32_t>((i + 1u) * kColumns + j);
            const uint32_t i01 = static_cast<uint32_t>(i * kColumns + j + 1u);
            const uint32_t i11 = static_cast<uint32_t>((i + 1u) * kColumns + j + 1u);
            const Math::Vector3 p00 = positions[i00];
            const Math::Vector3 p10 = positions[i10];
            const Math::Vector3 p01 = positions[i01];
            const Math::Vector3 p11 = positions[i11];
            const float centerX = (p00.X + p10.X + p01.X + p11.X) * 0.25f;
            const float centerZ = (p00.Z + p10.Z + p01.Z + p11.Z) * 0.25f;
            const float dx = centerX - cameraPosition.X;
            const float dz = centerZ - cameraPosition.Z;
            if (dx * dx + dz * dz > cullRadiusSq) continue;

            const int32_t gx = static_cast<int32_t>(std::floor(centerX / cellSize));
            const int32_t gz = static_cast<int32_t>(std::floor(centerZ / cellSize));
            const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(gx)) << 32) |
                                 static_cast<uint32_t>(gz);
            const auto cellIt = cellByGrid.find(key);
            if (cellIt == cellByGrid.end() || !cellIt->second) continue;

            const uint32_t cellId = cellIt->second->CellId;
            const uint32_t v00 = appendVertex(cellId, i00, a, j);
            const uint32_t v10 = appendVertex(cellId, i10, b, j);
            const uint32_t v01 = appendVertex(cellId, i01, a, j + 1u);
            const uint32_t v11 = appendVertex(cellId, i11, b, j + 1u);

            // Left-handed Y-up upward winding: (along x across) -> +Y.
            outMesh.Indices.push_back(v00);
            outMesh.Indices.push_back(v10);
            outMesh.Indices.push_back(v01);
            outMesh.Indices.push_back(v01);
            outMesh.Indices.push_back(v10);
            outMesh.Indices.push_back(v11);
            auto& state = states[cellId];
            state.Cell = cellIt->second;
            ++state.Cell->TriangleCount;
        }
    }

    outMesh.Cells.reserve(states.size());
    for (auto& entry : states)
    {
        RoadCell& cell = *entry.second.Cell;
        cell.VertexCount = static_cast<uint32_t>(entry.second.VertexRemap.size());
        outMesh.Cells.push_back(cell);
    }
    std::sort(outMesh.Cells.begin(), outMesh.Cells.end(),
        [](const RoadCell& a, const RoadCell& b) { return a.CellId < b.CellId; });
}

} // namespace Aether::World
