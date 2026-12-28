#include "World/Spline/RoadNetwork.h"

#include <algorithm>
#include <cmath>
#include <queue>

namespace Aether::World
{

namespace
{

float HorizontalDistance(const Math::Vector3& a, const Math::Vector3& b) noexcept
{
    const float dx = a.X - b.X;
    const float dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

void RoadNetwork::Clear() noexcept
{
    m_nodes.clear();
    m_edges.clear();
    m_intersections.clear();
    m_totalEdgeLength = 0.0f;
}

uint32_t RoadNetwork::FindNodeNear(const Math::Vector3& position,
    float snapRadius) const noexcept
{
    float bestSq = snapRadius * snapRadius;
    uint32_t bestId = 0;
    for (const RoadNode& node : m_nodes)
    {
        const float dx = node.Position.X - position.X;
        const float dz = node.Position.Z - position.Z;
        const float sq = dx * dx + dz * dz;
        if (sq <= bestSq)
        {
            bestSq = sq;
            bestId = node.Id;
        }
    }
    return bestId;
}

uint32_t RoadNetwork::FindOrCreateNode(const Math::Vector3& position,
    float snapRadius)
{
    const uint32_t existing = FindNodeNear(position, snapRadius);
    if (existing != 0u) return existing;
    RoadNode node;
    node.Id = static_cast<uint32_t>(m_nodes.size()) + 1u;
    node.Position = position;
    m_nodes.push_back(node);
    return node.Id;
}

const RoadNode* RoadNetwork::FindNode(uint32_t nodeId) const noexcept
{
    for (const RoadNode& node : m_nodes)
    {
        if (node.Id == nodeId) return &node;
    }
    return nullptr;
}

void RoadNetwork::Build(const std::vector<RoadSpline>& roads,
    const RoadConfig& config)
{
    Clear();
    const float snapRadius = std::max(0.05f, config.NodeSnapRadius);
    const float crossingRadius = std::max(0.05f, config.IntersectionRadius);
    std::vector<std::vector<SplitPoint>> splits(roads.size());

    // Step 1: endpoint nodes (shared endpoints snap to the same node).
    for (std::size_t r = 0; r < roads.size(); ++r)
    {
        const RoadSpline& road = roads[r];
        if (!road.IsValid()) continue;
        const float length = road.GetTotalLength();
        const auto start = road.FrameAtDistance(0.0f).Position;
        const uint32_t startNode = FindOrCreateNode(start, snapRadius);
        splits[r].push_back({ 0.0f, startNode });
        if (!road.IsClosed())
        {
            const auto end = road.FrameAtDistance(length).Position;
            const uint32_t endNode = FindOrCreateNode(end, snapRadius);
            splits[r].push_back({ length, endNode });
        }
    }

    // Step 2: T-junctions (an endpoint landing on another road's interior).
    for (std::size_t r = 0; r < roads.size(); ++r)
    {
        const RoadSpline& road = roads[r];
        if (!road.IsValid()) continue;
        std::vector<float> endpoints = { 0.0f };
        if (!road.IsClosed()) endpoints.push_back(road.GetTotalLength());
        for (float d : endpoints)
        {
            const auto p = road.FrameAtDistance(d).Position;
            for (std::size_t other = 0; other < roads.size(); ++other)
            {
                if (other == r || !roads[other].IsValid()) continue;
                float sq = 0.0f;
                const float closest = roads[other].FindClosestDistance(
                    { p.X, p.Z }, sq);
                if (sq > snapRadius * snapRadius) continue;
                const float otherLen = roads[other].GetTotalLength();
                if (closest < snapRadius || closest > otherLen - snapRadius)
                    continue; // already handled by shared endpoints
                const auto splitPos = roads[other].FrameAtDistance(closest).Position;
                const uint32_t nodeId = FindOrCreateNode(splitPos, snapRadius);
                splits[other].push_back({ closest, nodeId });
                RoadIntersection intersection;
                intersection.Id = static_cast<uint32_t>(m_intersections.size()) + 1u;
                intersection.NodeId = nodeId;
                intersection.Position = splitPos;
                intersection.Radius = crossingRadius;
                m_intersections.push_back(intersection);
            }
        }
    }

    // Step 3: X-junctions (two centerlines crossing away from endpoints).
    for (std::size_t a = 0; a < roads.size(); ++a)
    {
        if (!roads[a].IsValid()) continue;
        const float lenA = roads[a].GetTotalLength();
        const uint32_t samplesA = std::max(8u,
            static_cast<uint32_t>(std::ceil(lenA / 1.5f)));
        for (std::size_t b = a + 1u; b < roads.size(); ++b)
        {
            if (!roads[b].IsValid()) continue;
            const float lenB = roads[b].GetTotalLength();
            float bestSq = (crossingRadius * 0.5f) * (crossingRadius * 0.5f);
            float bestA = 0.0f;
            float bestB = 0.0f;
            for (uint32_t i = 0; i <= samplesA; ++i)
            {
                const float da = static_cast<float>(i) / samplesA * lenA;
                if (da < snapRadius || da > lenA - snapRadius) continue;
                const auto pa = roads[a].FrameAtDistance(da).Position;
                float sq = 0.0f;
                const float db = roads[b].FindClosestDistance({ pa.X, pa.Z }, sq);
                if (db < snapRadius || db > lenB - snapRadius) continue;
                if (sq < bestSq)
                {
                    bestSq = sq;
                    bestA = da;
                    bestB = db;
                }
            }
            if (bestSq >= (crossingRadius * 0.5f) * (crossingRadius * 0.5f))
                continue;
            const auto posA = roads[a].FrameAtDistance(bestA).Position;
            const auto posB = roads[b].FrameAtDistance(bestB).Position;
            const auto midpoint = (posA + posB) * 0.5f;
            const uint32_t nodeId = FindOrCreateNode(midpoint, snapRadius);
            splits[a].push_back({ bestA, nodeId });
            splits[b].push_back({ bestB, nodeId });
            RoadIntersection intersection;
            intersection.Id = static_cast<uint32_t>(m_intersections.size()) + 1u;
            intersection.NodeId = nodeId;
            intersection.Position = midpoint;
            intersection.Radius = crossingRadius;
            m_intersections.push_back(intersection);
        }
    }

    // Step 4: sort/deduplicate splits and emit edges between consecutive nodes.
    for (std::size_t r = 0; r < roads.size(); ++r)
    {
        const RoadSpline& road = roads[r];
        if (!road.IsValid()) continue;
        auto& list = splits[r];
        std::sort(list.begin(), list.end(),
            [](const SplitPoint& a, const SplitPoint& b)
            { return a.ArcLength < b.ArcLength; });
        std::vector<SplitPoint> unique;
        for (const SplitPoint& split : list)
        {
            if (!unique.empty() &&
                (split.ArcLength - unique.back().ArcLength < snapRadius ||
                 split.NodeId == unique.back().NodeId))
            {
                continue;
            }
            unique.push_back(split);
        }
        const uint32_t roadId = road.GetId() != 0u
            ? road.GetId() : static_cast<uint32_t>(r) + 1u;
        const uint32_t edgeCount = road.IsClosed()
            ? static_cast<uint32_t>(unique.size())
            : (unique.size() > 1u ? static_cast<uint32_t>(unique.size() - 1u) : 0u);
        for (uint32_t k = 0; k < edgeCount; ++k)
        {
            const SplitPoint& from = unique[k];
            const SplitPoint& to = unique[(k + 1u) % unique.size()];
            if (from.NodeId == to.NodeId) continue;
            RoadEdge edge;
            edge.Id = static_cast<uint32_t>(m_edges.size()) + 1u;
            edge.From = from.NodeId;
            edge.To = to.NodeId;
            edge.RoadId = roadId;
            edge.Length = to.ArcLength >= from.ArcLength
                ? to.ArcLength - from.ArcLength
                : road.GetTotalLength() - from.ArcLength + to.ArcLength;
            m_edges.push_back(edge);
            m_totalEdgeLength += edge.Length;

            auto& fromNode = m_nodes[from.NodeId - 1u];
            auto& toNode = m_nodes[to.NodeId - 1u];
            fromNode.Neighbors.push_back(to.NodeId);
            fromNode.EdgeIds.push_back(edge.Id);
            toNode.Neighbors.push_back(from.NodeId);
            toNode.EdgeIds.push_back(edge.Id);
        }
    }

    // Attach all incident edge ids to intersection nodes.
    for (RoadIntersection& intersection : m_intersections)
    {
        for (const RoadEdge& edge : m_edges)
        {
            if (edge.From == intersection.NodeId || edge.To == intersection.NodeId)
            {
                intersection.EdgeIds.push_back(edge.Id);
            }
        }
    }
}

std::vector<std::vector<uint32_t>> RoadNetwork::GetConnectedComponents() const
{
    std::vector<std::vector<uint32_t>> components;
    std::vector<bool> visited(m_nodes.size() + 1u, false);
    for (const RoadNode& start : m_nodes)
    {
        if (visited[start.Id]) continue;
        std::vector<uint32_t> component;
        std::queue<uint32_t> pending;
        pending.push(start.Id);
        visited[start.Id] = true;
        while (!pending.empty())
        {
            const uint32_t id = pending.front();
            pending.pop();
            component.push_back(id);
            const RoadNode* node = FindNode(id);
            if (!node) continue;
            for (uint32_t neighbor : node->Neighbors)
            {
                if (neighbor < visited.size() && !visited[neighbor])
                {
                    visited[neighbor] = true;
                    pending.push(neighbor);
                }
            }
        }
        std::sort(component.begin(), component.end());
        components.push_back(std::move(component));
    }
    return components;
}

bool RoadNetwork::AreConnected(uint32_t nodeA, uint32_t nodeB) const
{
    if (!FindNode(nodeA) || !FindNode(nodeB)) return false;
    std::vector<bool> visited(m_nodes.size() + 1u, false);
    std::queue<uint32_t> pending;
    pending.push(nodeA);
    visited[nodeA] = true;
    while (!pending.empty())
    {
        const uint32_t id = pending.front();
        pending.pop();
        if (id == nodeB) return true;
        const RoadNode* node = FindNode(id);
        if (!node) continue;
        for (uint32_t neighbor : node->Neighbors)
        {
            if (neighbor < visited.size() && !visited[neighbor])
            {
                visited[neighbor] = true;
                pending.push(neighbor);
            }
        }
    }
    return false;
}

uint32_t RoadNetwork::FindNearestRoad(float x, float z, float& outDistance) const
{
    // Requires roads via the owning RoadSystem; returns 0 when called directly
    // on a bare network (topology stores edges rather than spline geometry).
    outDistance = 1.0e30f;
    uint32_t bestRoad = 0u;
    for (const RoadEdge& edge : m_edges)
    {
        const RoadNode* from = FindNode(edge.From);
        const RoadNode* to = FindNode(edge.To);
        if (!from || !to) continue;
        const float dx = to->Position.X - from->Position.X;
        const float dz = to->Position.Z - from->Position.Z;
        const float lenSq = dx * dx + dz * dz;
        float t = lenSq > 1e-6f
            ? ((x - from->Position.X) * dx + (z - from->Position.Z) * dz) / lenSq
            : 0.0f;
        t = Math::Clamp(t, 0.0f, 1.0f);
        const float px = from->Position.X + t * dx;
        const float pz = from->Position.Z + t * dz;
        const float ex = px - x;
        const float ez = pz - z;
        const float dist = std::sqrt(ex * ex + ez * ez);
        if (dist < outDistance)
        {
            outDistance = dist;
            bestRoad = edge.RoadId;
        }
    }
    return bestRoad;
}

} // namespace Aether::World
