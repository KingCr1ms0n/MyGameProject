#pragma once

#include <compare>
#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"

namespace Aether::World
{

class ITerrainQuery;

// OW-011: quadtree chunk address (level 0 = root, x/z in [0, 2^level)).
struct TerrainChunkKey
{
    uint32_t Level = 0;
    uint32_t X = 0;
    uint32_t Z = 0;

    friend constexpr bool operator==(TerrainChunkKey, TerrainChunkKey) noexcept = default;
    friend constexpr auto operator<=>(TerrainChunkKey, TerrainChunkKey) noexcept = default;
};

struct TerrainChunkConfig
{
    float RootSize = 256.0f;
    uint32_t RootSegments = 8;
    uint32_t MaxDepth = 4;
    float SplitDistance = 72.0f;
    float MergeDistance = 96.0f; // hysteresis: must be > SplitDistance
    float MaxDistance = 320.0f;
    float SkirtDepth = 0.5f;
    bool EnableSkirts = true;
    // Per-edge skirt switches in order north(-Z), south(+Z), west(-X), east(+X).
    // Disabling skirts on same-LOD internal edges avoids hidden overdraw.
    bool SkirtEdges[4] = { true, true, true, true };
    bool EnableGeomorph = true;
};

// One renderable + collidable terrain chunk. Vertices[0 .. SurfaceVertexCount)
// form the (Segments+1)^2 heightfield grid; trailing vertices are skirts that
// hide T-junction cracks between adjacent chunks of different LOD levels.
struct TerrainChunk
{
    TerrainChunkKey Key;
    float MinX = 0.0f;
    float MinZ = 0.0f;
    float Size = 0.0f;
    uint32_t Segments = 0;
    float SkirtDepth = 0.0f;
    float GeomorphNear = 72.0f;
    float GeomorphFar = 96.0f;
    std::vector<Math::Vector3> Vertices;
    std::vector<uint8_t> SplatWeights; // 4 normalized uint8 weights per vertex
    std::vector<uint32_t> Indices;     // surface + skirts
    std::vector<uint32_t> CollisionIndices; // surface only (no skirts)
    // Coarser-LOD surface height for each grid vertex; used by geomorph blending.
    std::vector<float> GeomorphHeights;

    uint32_t SurfaceVertexCount() const noexcept
    {
        return (Segments + 1u) * (Segments + 1u);
    }
    uint32_t TriangleCount() const noexcept
    {
        return static_cast<uint32_t>(Indices.size() / 3u);
    }
    uint32_t CollisionTriangleCount() const noexcept
    {
        return static_cast<uint32_t>(CollisionIndices.size() / 3u);
    }
    float GeomorphAlpha(float distance) const noexcept;
    bool IsValid() const noexcept;
};

// Generates chunk geometry, skirts, splat weights, geomorph heights and
// collision indices from the frozen ITerrainQuery contract.
class TerrainChunkBuilder
{
public:
    static bool Build(const ITerrainQuery& terrain,
        const TerrainChunkKey& key, const TerrainChunkConfig& config,
        TerrainChunk& out);

    static bool BuildHlodMesh(const ITerrainQuery& terrain,
        uint32_t hlodLevel, const TerrainChunkConfig& config,
        TerrainChunk& out);
};

} // namespace Aether::World

namespace std
{
template <>
struct hash<Aether::World::TerrainChunkKey>
{
    std::size_t operator()(const Aether::World::TerrainChunkKey& key) const noexcept
    {
        const uint64_t a = (static_cast<uint64_t>(key.Level) << 32) | key.X;
        const uint64_t b = static_cast<uint64_t>(key.Z) + 0x9e3779b97f4a7c15ULL;
        return static_cast<std::size_t>(a ^ (b + (a << 6) + (a >> 2)));
    }
};
} // namespace std
