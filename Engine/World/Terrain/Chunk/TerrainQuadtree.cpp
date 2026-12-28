#include "World/Terrain/Chunk/TerrainQuadtree.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Aether::World
{

namespace
{

struct KeyHash
{
    std::size_t operator()(const TerrainChunkKey& key) const noexcept
    {
        const uint64_t a = (static_cast<uint64_t>(key.Level) << 32) | key.X;
        const uint64_t b = static_cast<uint64_t>(key.Z) + 0x9e3779b97f4a7c15ULL;
        return static_cast<std::size_t>(a ^ (b + (a << 6) + (a >> 2)));
    }
};

bool ContainsKey(const std::vector<TerrainChunkKey>& list, const TerrainChunkKey& key)
{
    return std::find(list.begin(), list.end(), key) != list.end();
}

} // namespace

TerrainQuadtree::TerrainQuadtree(TerrainChunkConfig config)
    : m_config(std::move(config))
{
}

TerrainQuadtree::Node TerrainQuadtree::MakeNode(const TerrainChunkKey& key) const noexcept
{
    const float size = m_config.RootSize /
        static_cast<float>(key.Level >= 31u ? 0u : (1u << key.Level));
    return { key, static_cast<float>(key.X) * size,
        static_cast<float>(key.Z) * size, size, key.Level };
}

Math::Vector3 TerrainQuadtree::ChunkCenter(
    const TerrainChunkKey& key, const TerrainChunkConfig& config) noexcept
{
    const float size = config.RootSize /
        static_cast<float>(key.Level >= 31u ? 0u : (1u << key.Level));
    return { static_cast<float>(key.X) * size + size * 0.5f, 0.0f,
        static_cast<float>(key.Z) * size + size * 0.5f };
}

float TerrainQuadtree::DistanceToNode(
    const Math::Vector3& cameraPos, const Node& node) const noexcept
{
    const float maxX = node.MinX + node.Size;
    const float maxZ = node.MinZ + node.Size;
    const float dx = std::max(std::max(node.MinX - cameraPos.X,
        cameraPos.X - maxX), 0.0f);
    const float dz = std::max(std::max(node.MinZ - cameraPos.Z,
        cameraPos.Z - maxZ), 0.0f);
    return std::sqrt(dx * dx + dz * dz);
}

bool TerrainQuadtree::ShouldSplit(
    const Math::Vector3& cameraPos, const Node& node) const noexcept
{
    if (node.Depth >= m_config.MaxDepth) return false;
    const float distance = DistanceToNode(cameraPos, node);
    if (distance >= m_config.MaxDistance) return false;
    const float scale = std::pow(0.5f, static_cast<float>(node.Depth));
    const float splitThreshold = m_config.SplitDistance * scale;
    const float mergeThreshold = std::max(
        m_config.MergeDistance, m_config.SplitDistance) * scale;
    const bool wasLeaf = ContainsKey(m_previousLeaves, node.Key);
    const bool wasSplit = ContainsKey(m_splitNodes, node.Key);
    if (wasLeaf && !wasSplit)
    {
        return distance < splitThreshold;
    }
    if (wasSplit)
    {
        return distance < mergeThreshold;
    }
    return distance < splitThreshold;
}

void TerrainQuadtree::CollectLeaves(const Math::Vector3& cameraPos,
    const Node& node, std::vector<TerrainChunkKey>& leaves) const
{
    if (!ShouldSplit(cameraPos, node))
    {
        leaves.push_back(node.Key);
        return;
    }
    const uint32_t childLevel = node.Key.Level + 1u;
    const float childSize = node.Size * 0.5f;
    const uint32_t baseX = node.Key.X * 2u;
    const uint32_t baseZ = node.Key.Z * 2u;
    for (uint32_t z = 0; z < 2u; ++z)
    {
        for (uint32_t x = 0; x < 2u; ++x)
        {
            const TerrainChunkKey childKey{ childLevel, baseX + x, baseZ + z };
            const Node child{ childKey, node.MinX + static_cast<float>(x) * childSize,
                node.MinZ + static_cast<float>(z) * childSize,
                childSize, childLevel };
            CollectLeaves(cameraPos, child, leaves);
        }
    }
}

const TerrainChunkKey* TerrainQuadtree::FindLeafContaining(
    const std::vector<TerrainChunkKey>& leaves, float x, float z,
    const TerrainChunkConfig& config)
{
    for (const TerrainChunkKey& key : leaves)
    {
        const float size = config.RootSize /
            static_cast<float>(key.Level >= 31u ? 0u : (1u << key.Level));
        const float minX = static_cast<float>(key.X) * size;
        const float minZ = static_cast<float>(key.Z) * size;
        if (x >= minX && x < minX + size && z >= minZ && z < minZ + size)
        {
            return &key;
        }
    }
    return nullptr;
}

bool TerrainQuadtree::AreAdjacent(
    const TerrainChunkKey& a, const TerrainChunkKey& b) noexcept
{
    if (a.Level != b.Level) return false;
    const int64_t ax = static_cast<int64_t>(a.X);
    const int64_t az = static_cast<int64_t>(a.Z);
    const int64_t bx = static_cast<int64_t>(b.X);
    const int64_t bz = static_cast<int64_t>(b.Z);
    return (std::abs(ax - bx) == 1 && az == bz) ||
           (std::abs(az - bz) == 1 && ax == bx);
}

void TerrainQuadtree::ForEachEdgeNeighbor(
    const std::vector<TerrainChunkKey>& leaves,
    const TerrainChunkKey& key, const TerrainChunkConfig& config,
    const std::function<void(const TerrainChunkKey&)>& visitor)
{
    const float size = config.RootSize /
        static_cast<float>(key.Level >= 31u ? 0u : (1u << key.Level));
    const float minX = static_cast<float>(key.X) * size;
    const float minZ = static_cast<float>(key.Z) * size;
    const float eps = config.RootSize * 1e-5f;
    constexpr float kFractions[5] = { 0.1f, 0.3f, 0.5f, 0.7f, 0.9f };
    for (float fraction : kFractions)
    {
        const float px = minX + size * fraction;
        const float pz = minZ + size * fraction;
        const float probes[4][2] = {
            { px, minZ - eps }, { px, minZ + size + eps },
            { minX - eps, pz }, { minX + size + eps, pz }
        };
        for (const auto& probe : probes)
        {
            if (const TerrainChunkKey* neighbor =
                FindLeafContaining(leaves, probe[0], probe[1], config))
            {
                visitor(*neighbor);
            }
        }
    }
}

uint32_t TerrainQuadtree::NeighborLodDifference(
    const std::vector<TerrainChunkKey>& leaves,
    const TerrainChunkConfig& config) noexcept
{
    if (leaves.empty()) return 0;
    uint32_t maxDiff = 0;
    for (const TerrainChunkKey& key : leaves)
    {
        ForEachEdgeNeighbor(leaves, key, config,
            [&](const TerrainChunkKey& neighbor)
            {
                maxDiff = std::max(maxDiff,
                    key.Level > neighbor.Level
                        ? key.Level - neighbor.Level
                        : neighbor.Level - key.Level);
            });
    }
    return maxDiff;
}

std::vector<TerrainChunkKey> TerrainQuadtree::Select(
    const Math::Vector3& cameraPos, TerrainQuadtreeStats& stats) const
{
    std::vector<TerrainChunkKey> leaves;
    CollectLeaves(cameraPos, MakeNode({ 0, 0, 0 }), leaves);

    // Enforce |LOD(A) - LOD(B)| <= 1 along every edge segment by refining any
    // leaf that borders a more-than-one-level finer neighbor.
    for (uint32_t pass = 0; pass < 64u; ++pass)
    {
        std::vector<TerrainChunkKey> next = leaves;
        bool refined = false;
        for (const TerrainChunkKey& key : leaves)
        {
            bool needsRefine = false;
            ForEachEdgeNeighbor(next, key, m_config,
                [&](const TerrainChunkKey& neighbor)
                {
                    if (neighbor.Level > key.Level + 1u) needsRefine = true;
                });
            if (needsRefine && key.Level < m_config.MaxDepth)
            {
                const uint32_t childLevel = key.Level + 1u;
                const uint32_t baseX = key.X * 2u;
                const uint32_t baseZ = key.Z * 2u;
                next.erase(std::remove(next.begin(), next.end(), key), next.end());
                for (uint32_t z = 0; z < 2u; ++z)
                {
                    for (uint32_t x = 0; x < 2u; ++x)
                    {
                        next.push_back({ childLevel, baseX + x, baseZ + z });
                    }
                }
                refined = true;
            }
        }
        leaves = std::move(next);
        if (!refined) break;
    }

    std::sort(leaves.begin(), leaves.end());
    leaves.erase(std::unique(leaves.begin(), leaves.end()), leaves.end());

    std::unordered_set<TerrainChunkKey, KeyHash> splitSet;
    uint32_t maxDepth = 0;
    for (const TerrainChunkKey& key : leaves)
    {
        maxDepth = std::max(maxDepth, key.Level);
        for (uint32_t level = 0; level < key.Level; ++level)
        {
            const uint32_t shift = key.Level - level;
            splitSet.insert({ level, key.X >> shift, key.Z >> shift });
        }
    }
    m_previousLeaves = leaves;
    m_splitNodes.assign(splitSet.begin(), splitSet.end());

    stats.LeafCount = static_cast<uint32_t>(leaves.size());
    stats.SplitCount = static_cast<uint32_t>(splitSet.size());
    stats.MaxDepthReached = maxDepth;
    stats.LodDifference = NeighborLodDifference(leaves);
    return leaves;
}

} // namespace Aether::World
