#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Spline/RoadSpline.h"
#include "World/Spline/RoadTypes.h"

namespace Aether::World
{

// OW-015 road network topology for OW-017 Navigation Mesh baking.
// Endpoints within NodeSnapRadius merge into shared nodes; T-junctions and
// centerline crossings become intersection nodes that split their edges.
class RoadNetwork
{
public:
    void Build(const std::vector<RoadSpline>& roads, const RoadConfig& config);
    void Clear() noexcept;

    uint32_t GetNodeCount() const noexcept { return static_cast<uint32_t>(m_nodes.size()); }
    uint32_t GetEdgeCount() const noexcept { return static_cast<uint32_t>(m_edges.size()); }
    uint32_t GetIntersectionCount() const noexcept {
        return static_cast<uint32_t>(m_intersections.size());
    }
    const std::vector<RoadNode>& GetNodes() const noexcept { return m_nodes; }
    const std::vector<RoadEdge>& GetEdges() const noexcept { return m_edges; }
    const std::vector<RoadIntersection>& GetIntersections() const noexcept {
        return m_intersections;
    }
    const RoadNode* FindNode(uint32_t nodeId) const noexcept;

    std::vector<std::vector<uint32_t>> GetConnectedComponents() const;
    bool AreConnected(uint32_t nodeA, uint32_t nodeB) const;

    // Returns the road id whose edge segments are closest to (x,z), or 0 if none.
    uint32_t FindNearestRoad(float x, float z, float& outDistance) const;

    float GetTotalEdgeLength() const noexcept { return m_totalEdgeLength; }

private:
    struct SplitPoint
    {
        float ArcLength = 0.0f;
        uint32_t NodeId = 0;
    };

    uint32_t FindOrCreateNode(const Math::Vector3& position, float snapRadius);
    uint32_t FindNodeNear(const Math::Vector3& position, float snapRadius) const noexcept;

    std::vector<RoadNode> m_nodes;
    std::vector<RoadEdge> m_edges;
    std::vector<RoadIntersection> m_intersections;
    float m_totalEdgeLength = 0.0f;
};

} // namespace Aether::World
