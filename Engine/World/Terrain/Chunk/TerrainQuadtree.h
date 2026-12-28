#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Terrain/Chunk/TerrainChunk.h"

namespace Aether::World
{

struct TerrainQuadtreeStats
{
    uint32_t LeafCount = 0;
    uint32_t SplitCount = 0;
    uint32_t MaxDepthReached = 0;
    uint32_t LodDifference = 0;
};

// Distance-driven quadtree LOD selection with split/merge hysteresis and
// neighbor-level difference <= 1 enforcement.
class TerrainQuadtree
{
public:
    explicit TerrainQuadtree(TerrainChunkConfig config = {});

    const TerrainChunkConfig& GetConfig() const noexcept { return m_config; }
    void SetConfig(const TerrainChunkConfig& config) noexcept { m_config = config; }

    std::vector<TerrainChunkKey> Select(const Math::Vector3& cameraPos) const
    {
        TerrainQuadtreeStats stats;
        return Select(cameraPos, stats);
    }
    std::vector<TerrainChunkKey> Select(
        const Math::Vector3& cameraPos, TerrainQuadtreeStats& stats) const;

    static Math::Vector3 ChunkCenter(
        const TerrainChunkKey& key, const TerrainChunkConfig& config) noexcept;
    static bool AreAdjacent(const TerrainChunkKey& a, const TerrainChunkKey& b) noexcept;
    static uint32_t NeighborLodDifference(
        const std::vector<TerrainChunkKey>& leaves,
        const TerrainChunkConfig& config = {}) noexcept;

private:
    struct Node
    {
        TerrainChunkKey Key;
        float MinX = 0.0f;
        float MinZ = 0.0f;
        float Size = 0.0f;
        uint32_t Depth = 0;
    };

    Node MakeNode(const TerrainChunkKey& key) const noexcept;
    float DistanceToNode(const Math::Vector3& cameraPos, const Node& node) const noexcept;
    bool ShouldSplit(const Math::Vector3& cameraPos, const Node& node) const noexcept;
    void CollectLeaves(const Math::Vector3& cameraPos, const Node& node,
        std::vector<TerrainChunkKey>& leaves) const;
    static const TerrainChunkKey* FindLeafContaining(
        const std::vector<TerrainChunkKey>& leaves, float x, float z,
        const TerrainChunkConfig& config);
    static void ForEachEdgeNeighbor(
        const std::vector<TerrainChunkKey>& leaves,
        const TerrainChunkKey& key, const TerrainChunkConfig& config,
        const std::function<void(const TerrainChunkKey&)>& visitor);

    TerrainChunkConfig m_config;
    mutable std::vector<TerrainChunkKey> m_previousLeaves;
    mutable std::vector<TerrainChunkKey> m_splitNodes;
};

} // namespace Aether::World
