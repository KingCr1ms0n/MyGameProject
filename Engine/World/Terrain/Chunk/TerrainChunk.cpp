#include "World/Terrain/Chunk/TerrainChunk.h"

#include <algorithm>
#include <cmath>

#include "World/Terrain/ITerrainQuery.h"

namespace Aether::World
{

namespace
{

uint32_t LevelCount(uint32_t level)
{
    return level >= 31u ? 0u : (1u << level);
}

uint32_t GridIndex(uint32_t segments, uint32_t x, uint32_t z) noexcept
{
    return z * (segments + 1u) + x;
}

// Samples the coarser LOD's piecewise-linear triangle surface at a fine grid
// vertex. Using the same diagonal split as the chunk triangulation guarantees
// that geomorph(alpha=0) matches the coarser chunk with no pop or seam.
float SampleCoarseTriangle(const std::vector<float>& heights,
    uint32_t segments, uint32_t stride, uint32_t x, uint32_t z) noexcept
{
    const uint32_t x0 = (x / stride) * stride;
    const uint32_t z0 = (z / stride) * stride;
    const uint32_t x1 = std::min(x0 + stride, segments);
    const uint32_t z1 = std::min(z0 + stride, segments);
    const float u = static_cast<float>(x - x0) / static_cast<float>(std::max(1u, x1 - x0));
    const float v = static_cast<float>(z - z0) / static_cast<float>(std::max(1u, z1 - z0));
    const float h00 = heights[GridIndex(segments, x0, z0)];
    const float h10 = heights[GridIndex(segments, x1, z0)];
    const float h01 = heights[GridIndex(segments, x0, z1)];
    const float h11 = heights[GridIndex(segments, x1, z1)];
    if (x1 == x0 && z1 == z0) return h00;
    if (x1 == x0) return h00 + (h01 - h00) * v;
    if (z1 == z0) return h00 + (h10 - h00) * u;
    // Triangles (i00, i01, i10) and (i10, i01, i11) split along u + v = 1.
    return u + v <= 1.0f
        ? h00 + (h10 - h00) * u + (h01 - h00) * v
        : h11 + (h01 - h11) * (1.0f - u) + (h10 - h11) * (1.0f - v);
}

void AppendSkirtEdge(TerrainChunk& chunk, uint32_t edge, uint32_t segments)
{
    const uint32_t start = static_cast<uint32_t>(chunk.Vertices.size());
    const uint32_t edgeVerts = segments + 1u;
    chunk.Vertices.reserve(chunk.Vertices.size() + edgeVerts);
    chunk.SplatWeights.reserve(chunk.SplatWeights.size() + edgeVerts * 4u);

    // Edge traversal order is chosen so (top[i], skirt[i], top[i+1]) faces
    // outward under left-handed (clockwise in NDC) front-facing convention.
    for (uint32_t i = 0; i < edgeVerts; ++i)
    {
        uint32_t x = 0;
        uint32_t z = 0;
        switch (edge)
        {
        case 0: x = segments - i; z = 0; break;         // north (-Z)
        case 1: x = i; z = segments; break;              // south (+Z)
        case 2: x = 0; z = i; break;                     // west (-X)
        default: x = segments; z = segments - i; break;  // east (+X)
        }
        const uint32_t index = GridIndex(segments, x, z);
        const Math::Vector3 top = chunk.Vertices[index];
        chunk.Vertices.push_back({ top.X, top.Y - chunk.SkirtDepth, top.Z });
        for (uint32_t layer = 0; layer < 4u; ++layer)
        {
            chunk.SplatWeights.push_back(chunk.SplatWeights[index * 4u + layer]);
        }
    }

    for (uint32_t i = 0; i < segments; ++i)
    {
        uint32_t x = 0;
        uint32_t z = 0;
        switch (edge)
        {
        case 0: x = segments - i; z = 0; break;
        case 1: x = i; z = segments; break;
        case 2: x = 0; z = i; break;
        default: x = segments; z = segments - i; break;
        }
        const uint32_t top0 = GridIndex(segments, x, z);
        uint32_t nextX = x;
        uint32_t nextZ = z;
        switch (edge)
        {
        case 0: nextX = x - 1u; break;
        case 1: nextX = x + 1u; break;
        case 2: nextZ = z + 1u; break;
        default: nextZ = z - 1u; break;
        }
        const uint32_t top1 = GridIndex(segments, nextX, nextZ);
        const uint32_t skirt0 = start + i;
        const uint32_t skirt1 = start + i + 1u;
        chunk.Indices.push_back(top0);
        chunk.Indices.push_back(skirt0);
        chunk.Indices.push_back(top1);
        chunk.Indices.push_back(top1);
        chunk.Indices.push_back(skirt0);
        chunk.Indices.push_back(skirt1);
    }
}

} // namespace

float TerrainChunk::GeomorphAlpha(float distance) const noexcept
{
    // Alpha 1 = full fine detail, 0 = fully morphed toward coarser surface.
    // Scaling by 2^-level aligns the morph band with the quadtree split band.
    const float scale = std::pow(0.5f, static_cast<float>(Key.Level));
    const float lo = GeomorphNear * scale;
    const float hi = std::max(lo + 1e-4f, GeomorphFar * scale);
    if (distance <= lo) return 1.0f;
    if (distance >= hi) return 0.0f;
    return 1.0f - (distance - lo) / (hi - lo);
}

bool TerrainChunk::IsValid() const noexcept
{
    const uint32_t surface = SurfaceVertexCount();
    return Segments >= 2u && Size > 0.0f &&
        std::isfinite(MinX) && std::isfinite(MinZ) && std::isfinite(Size) &&
        Vertices.size() >= surface &&
        SplatWeights.size() >= static_cast<std::size_t>(surface) * 4u &&
        GeomorphHeights.size() == surface &&
        CollisionIndices.size() == static_cast<std::size_t>(Segments) * Segments * 6u &&
        !Indices.empty() && Indices.size() % 3u == 0u;
}

bool TerrainChunkBuilder::Build(const ITerrainQuery& terrain,
    const TerrainChunkKey& key, const TerrainChunkConfig& config,
    TerrainChunk& out)
{
    if (!terrain.HasTerrain() || config.RootSize <= 0.0f ||
        config.RootSegments < 2u || key.Level >= config.MaxDepth)
    {
        return false;
    }

    TerrainChunk chunk;
    chunk.Key = key;
    chunk.Segments = config.RootSegments;
    chunk.Size = config.RootSize / static_cast<float>(LevelCount(key.Level));
    chunk.MinX = static_cast<float>(key.X) * chunk.Size;
    chunk.MinZ = static_cast<float>(key.Z) * chunk.Size;
    chunk.SkirtDepth = config.EnableSkirts ? config.SkirtDepth : 0.0f;
    chunk.GeomorphNear = config.SplitDistance;
    chunk.GeomorphFar = std::max(config.MergeDistance, config.SplitDistance + 1e-4f);

    const uint32_t segments = chunk.Segments;
    const uint32_t surface = chunk.SurfaceVertexCount();
    const float step = chunk.Size / static_cast<float>(segments);
    chunk.Vertices.reserve(surface);
    chunk.SplatWeights.reserve(static_cast<std::size_t>(surface) * 4u);
    chunk.GeomorphHeights.reserve(surface);
    std::vector<float> fineHeights(surface, 0.0f);

    for (uint32_t z = 0; z <= segments; ++z)
    {
        for (uint32_t x = 0; x <= segments; ++x)
        {
            const float px = chunk.MinX + static_cast<float>(x) * step;
            const float pz = chunk.MinZ + static_cast<float>(z) * step;
            const float h = terrain.HeightAt(px, pz);
            chunk.Vertices.push_back({ px, h, pz });
            fineHeights[GridIndex(segments, x, z)] = h;
            float fWeights[4] = {};
            terrain.LayerAt(px, pz, fWeights, 4);
            for (uint32_t layer = 0; layer < 4u; ++layer)
            {
                chunk.SplatWeights.push_back(static_cast<uint8_t>(
                    std::clamp(std::lround(fWeights[layer] * 255.0f), 0L, 255L)));
            }
        }
    }

    if (config.EnableGeomorph)
    {
        for (uint32_t z = 0; z <= segments; ++z)
        {
            for (uint32_t x = 0; x <= segments; ++x)
            {
                chunk.GeomorphHeights.push_back(
                    SampleCoarseTriangle(fineHeights, segments, 2u, x, z));
            }
        }
    }
    else
    {
        chunk.GeomorphHeights = fineHeights;
    }

    chunk.CollisionIndices.reserve(static_cast<std::size_t>(segments) * segments * 6u);
    chunk.Indices.reserve(static_cast<std::size_t>(segments) * segments * 6u);
    for (uint32_t z = 0; z < segments; ++z)
    {
        for (uint32_t x = 0; x < segments; ++x)
        {
            const uint32_t i00 = GridIndex(segments, x, z);
            const uint32_t i10 = i00 + 1u;
            const uint32_t i01 = i00 + segments + 1u;
            const uint32_t i11 = i01 + 1u;
            chunk.CollisionIndices.push_back(i00);
            chunk.CollisionIndices.push_back(i01);
            chunk.CollisionIndices.push_back(i10);
            chunk.CollisionIndices.push_back(i10);
            chunk.CollisionIndices.push_back(i01);
            chunk.CollisionIndices.push_back(i11);
        }
    }
    chunk.Indices = chunk.CollisionIndices;

    if (config.EnableSkirts && chunk.SkirtDepth > 0.0f)
    {
        for (uint32_t edge = 0; edge < 4u; ++edge)
        {
            if (config.SkirtEdges[edge])
            {
                AppendSkirtEdge(chunk, edge, segments);
            }
        }
    }

    if (!chunk.IsValid()) return false;
    out = std::move(chunk);
    return true;
}

bool TerrainChunkBuilder::BuildHlodMesh(const ITerrainQuery& terrain,
    uint32_t hlodLevel, const TerrainChunkConfig& config,
    TerrainChunk& out)
{
    if (!terrain.HasTerrain() || config.RootSize <= 0.0f) return false;
    TerrainChunkConfig merged = config;
    merged.EnableSkirts = false;
    merged.EnableGeomorph = false;
    merged.RootSegments = std::max(2u, config.RootSegments >> hlodLevel);
    TerrainChunkKey root{ 0, 0, 0 };
    return Build(terrain, root, merged, out);
}

} // namespace Aether::World
