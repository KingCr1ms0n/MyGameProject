#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Spline/RoadTypes.h"

namespace Aether::World
{

// OW-015 cell-streamed road ribbon builder. Uses the conformed stations from
// RoadTerrainConform, computes smooth surface normals, and partitions triangles
// into World Partition cells so inactive cells contribute zero geometry.
class RoadSurfaceBuilder
{
public:
    static void Build(const std::vector<RoadConformStation>& stations,
        std::vector<RoadCell>& activeCells,
        const RoadConfig& config,
        const Math::Vector3& cameraPosition,
        RoadMeshData& outMesh);

    // Computes the world XZ + conformed Y for a station/lateral sample.
    static Math::Vector3 SamplePosition(const RoadConformStation& station,
        std::size_t lateralIndex) noexcept;
};

} // namespace Aether::World
