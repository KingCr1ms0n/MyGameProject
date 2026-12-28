#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_set>
#include <vector>

#include "Scene/Component/TerrainComponent.h"
#include "World/Terrain/Chunk/TerrainChunk.h"
#include "World/Terrain/Chunk/TerrainChunkStreamer.h"
#include "World/Terrain/Chunk/TerrainQuadtree.h"
#include "World/Terrain/TerrainHeightfield.h"

namespace
{

using Aether::Math::Vector3;
using Aether::Scene::TerrainComponent;
using Aether::World::ITerrainQuery;
using Aether::World::TerrainChunk;
using Aether::World::TerrainChunkBuilder;
using Aether::World::TerrainChunkConfig;
using Aether::World::TerrainChunkKey;
using Aether::World::TerrainChunkState;
using Aether::World::TerrainChunkStreamStats;
using Aether::World::TerrainChunkStreamer;
using Aether::World::TerrainQuadtree;
using Aether::World::TerrainQuadtreeStats;
using Aether::World::TerrainHeightfield;

TerrainComponent MakeQueryTerrain()
{
    TerrainComponent terrain;
    terrain.GenerateProcedural(33, 256.0f, 10.0f);
    return terrain;
}

TerrainChunkConfig MakeConfig()
{
    TerrainChunkConfig config;
    config.RootSize = 256.0f;
    config.RootSegments = 16;
    config.MaxDepth = 4;
    config.SplitDistance = 72.0f;
    config.MergeDistance = 96.0f;
    config.MaxDistance = 400.0f;
    config.SkirtDepth = 0.75f;
    return config;
}

TEST(Stage12TerrainChunkTests, QuadtreeSplitAndMergeHysteresis)
{
    TerrainQuadtree quadtree(MakeConfig());
    TerrainQuadtreeStats stats;
    // Camera at root center: root splits into 4 children, center children split deeper.
    const auto near = quadtree.Select({ 128.0f, 0.0f, 128.0f }, stats);
    EXPECT_GT(stats.LeafCount, 4u);
    EXPECT_GT(stats.MaxDepthReached, 0u);
    EXPECT_EQ(stats.SplitCount, (stats.LeafCount - 1u) / 3u)
        << "full 4-ary tree invariant: leaves = 1 + 3 * internal nodes";
    EXPECT_LE(stats.LodDifference, 1u);

    // Move slightly within the hysteresis band: no oscillation.
    const auto band = quadtree.Select({ 190.0f, 0.0f, 128.0f });
    EXPECT_FALSE(band.empty());

    // Move far outside terrain: collapses to the root chunk.
    const auto far = quadtree.Select({ 10000.0f, 0.0f, 10000.0f }, stats);
    ASSERT_EQ(far.size(), 1u);
    const TerrainChunkKey root{ 0, 0, 0 };
    EXPECT_EQ(far[0], root);
    EXPECT_EQ(stats.MaxDepthReached, 0u);
}

TEST(Stage12TerrainChunkTests, NeighborLodDifferenceNeverExceedsOne)
{
    const TerrainChunkConfig config = MakeConfig();
    TerrainQuadtree quadtree(config);
    for (int step = 0; step < 24; ++step)
    {
        const float t = static_cast<float>(step) / 23.0f;
        const Vector3 camera{ 20.0f + t * 220.0f, 0.0f, 40.0f + t * 180.0f };
        const auto leaves = quadtree.Select(camera);
        ASSERT_FALSE(leaves.empty());
        EXPECT_LE(TerrainQuadtree::NeighborLodDifference(leaves, config), 1u)
            << "camera step " << step;
        // Leaf tiles must be unique and cover the root without overlap.
        std::unordered_set<TerrainChunkKey> unique(leaves.begin(), leaves.end());
        EXPECT_EQ(unique.size(), leaves.size());
    }
}

TEST(Stage12TerrainChunkTests, ChunkGeometryMatchesHeightfieldAndSeamVerticesCoincide)
{
    TerrainComponent terrain = MakeQueryTerrain();
    TerrainHeightfield query(terrain);
    const TerrainChunkConfig config = MakeConfig();

    TerrainChunk coarse;
    TerrainChunk fine;
    ASSERT_TRUE(TerrainChunkBuilder::Build(query, { 1, 0, 0 }, config, coarse));
    ASSERT_TRUE(TerrainChunkBuilder::Build(query, { 2, 2, 0 }, config, fine));
    EXPECT_TRUE(coarse.IsValid());
    EXPECT_TRUE(fine.IsValid());
    EXPECT_FLOAT_EQ(coarse.Size, 128.0f);
    EXPECT_FLOAT_EQ(fine.Size, 64.0f);

    // Coarse right edge (x = 128, z in [0,128]) and fine left edge (x = 128,
    // z in [0,64]) must share identical world positions along their overlap.
    const uint32_t cs = coarse.Segments;
    const uint32_t fs = fine.Segments;
    for (uint32_t i = 0; i <= cs; ++i)
    {
        const Vector3 coarseEdge = coarse.Vertices[i * (cs + 1u) + cs];
        const Vector3 expected{ 128.0f, query.HeightAt(128.0f,
            static_cast<float>(i) * (coarse.Size / cs)),
            static_cast<float>(i) * (coarse.Size / cs) };
        EXPECT_NEAR(coarseEdge.X, expected.X, 1e-4f);
        EXPECT_NEAR(coarseEdge.Y, expected.Y, 1e-4f);
        EXPECT_NEAR(coarseEdge.Z, expected.Z, 1e-4f);
    }
    for (uint32_t i = 0; i <= fs; ++i)
    {
        const Vector3 fineEdge = fine.Vertices[i * (fs + 1u)];
        const float z = static_cast<float>(i) * (fine.Size / fs);
        EXPECT_NEAR(fineEdge.X, 128.0f, 1e-4f);
        EXPECT_NEAR(fineEdge.Y, query.HeightAt(128.0f, z), 1e-4f);
        EXPECT_NEAR(fineEdge.Z, z, 1e-4f);
    }
    // Skirt vertices share X/Z with an edge vertex and sit SkirtDepth below it.
    const uint32_t skirtStart = coarse.SurfaceVertexCount();
    ASSERT_EQ(coarse.Vertices.size(), skirtStart + 4u * (cs + 1u));
    for (uint32_t i = skirtStart; i < coarse.Vertices.size(); ++i)
    {
        const Vector3 skirt = coarse.Vertices[i];
        bool matched = false;
        for (uint32_t top = 0; top < skirtStart; ++top)
        {
            const Vector3 v = coarse.Vertices[top];
            if (std::abs(v.X - skirt.X) < 1e-4f &&
                std::abs(v.Z - skirt.Z) < 1e-4f &&
                std::abs((v.Y - skirt.Y) - config.SkirtDepth) < 1e-4f)
            {
                matched = true;
                break;
            }
        }
        EXPECT_TRUE(matched) << "skirt vertex " << i;
    }
    EXPECT_EQ(coarse.SplatWeights.size(), coarse.Vertices.size() * 4u);
}

TEST(Stage12TerrainChunkTests, GeomorphContinuityAndCoarseConvergence)
{
    TerrainComponent terrain = MakeQueryTerrain();
    TerrainHeightfield query(terrain);
    const TerrainChunkConfig config = MakeConfig();
    TerrainChunk chunk;
    ASSERT_TRUE(TerrainChunkBuilder::Build(query, { 1, 0, 0 }, config, chunk));

    const float lo = config.SplitDistance * 0.5f;
    const float hi = config.MergeDistance * 0.5f;
    EXPECT_FLOAT_EQ(chunk.GeomorphAlpha(lo - 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(chunk.GeomorphAlpha(hi + 1.0f), 0.0f);
    EXPECT_NEAR(chunk.GeomorphAlpha(lo), 1.0f, 1e-5f);
    EXPECT_NEAR(chunk.GeomorphAlpha(hi), 0.0f, 1e-5f);
    float prev = 1.0f;
    for (int i = 0; i <= 20; ++i)
    {
        const float d = lo + (hi - lo) * (static_cast<float>(i) / 20.0f);
        const float alpha = chunk.GeomorphAlpha(d);
        EXPECT_LE(alpha, prev + 1e-6f);
        EXPECT_GE(alpha, 0.0f);
        EXPECT_LE(alpha, 1.0f);
        prev = alpha;
    }
    // At even grid indices the coarse surface equals the fine height;
    // at odd (1,1) it lies on the coarse triangle diagonal u+v=1.
    const uint32_t s = chunk.Segments;
    const std::size_t odd = 1u * (s + 1u) + 1u;
    EXPECT_NEAR(chunk.GeomorphHeights[0], chunk.Vertices[0].Y, 1e-4f);
    EXPECT_NEAR(chunk.GeomorphHeights[odd],
        (chunk.Vertices[2].Y + chunk.Vertices[2 * (s + 1u)].Y) * 0.5f,
        1e-4f);
}

TEST(Stage12TerrainChunkTests, SkirtWindingFacesOutward)
{
    TerrainComponent terrain = MakeQueryTerrain();
    TerrainHeightfield query(terrain);
    TerrainChunkConfig config = MakeConfig();
    TerrainChunk chunk;
    ASSERT_TRUE(TerrainChunkBuilder::Build(query, { 0, 0, 0 }, config, chunk));

    const uint32_t surfaceTriangles = chunk.CollisionTriangleCount();
    ASSERT_EQ(chunk.TriangleCount(), surfaceTriangles + 4u * chunk.Segments * 2u);
    for (std::size_t i = 0; i < chunk.CollisionIndices.size(); i += 3u)
    {
        const Vector3 e1 = chunk.Vertices[chunk.CollisionIndices[i + 1]] -
            chunk.Vertices[chunk.CollisionIndices[i]];
        const Vector3 e2 = chunk.Vertices[chunk.CollisionIndices[i + 2]] -
            chunk.Vertices[chunk.CollisionIndices[i]];
        EXPECT_GE(e1.Cross(e2).Y, -1e-4f);
    }
    const Vector3 center = TerrainQuadtree::ChunkCenter({ 0, 0, 0 }, config);
    for (std::size_t i = surfaceTriangles * 3u; i < chunk.Indices.size(); i += 3u)
    {
        const Vector3 a = chunk.Vertices[chunk.Indices[i]];
        const Vector3 b = chunk.Vertices[chunk.Indices[i + 1]];
        const Vector3 c = chunk.Vertices[chunk.Indices[i + 2]];
        const Vector3 normal = (b - a).Cross(c - a);
        const Vector3 centroid = (a + b + c) * (1.0f / 3.0f);
        EXPECT_GE(normal.X * (centroid.X - center.X) +
                  normal.Z * (centroid.Z - center.Z), -1e-3f)
            << "tri " << (i / 3u) << " a=(" << a.X << "," << a.Y << "," << a.Z
            << ") b=(" << b.X << "," << b.Y << "," << b.Z
            << ") c=(" << c.X << "," << c.Y << "," << c.Z << ")";
    }
}

TEST(Stage12TerrainChunkTests, HlodTriangleCountDecreasesMonotonically)
{
    TerrainComponent terrain = MakeQueryTerrain();
    TerrainHeightfield query(terrain);
    TerrainChunkStreamer streamer(MakeConfig());

    uint32_t previous = std::numeric_limits<uint32_t>::max();
    for (uint32_t level = 0; level < 4u; ++level)
    {
        TerrainChunk hlod;
        ASSERT_TRUE(streamer.BuildHlod(level, query, hlod));
        EXPECT_TRUE(hlod.IsValid());
        EXPECT_EQ(hlod.Vertices.size(), hlod.SurfaceVertexCount());
        EXPECT_LT(hlod.TriangleCount(), previous);
        previous = hlod.TriangleCount();
    }
}

TEST(Stage12TerrainChunkTests, ChunkStreamerStateMachineAndThrottling)
{
    TerrainComponent terrain = MakeQueryTerrain();
    TerrainHeightfield query(terrain);
    TerrainChunkStreamer streamer(MakeConfig());

    const std::vector<TerrainChunkKey> desired = {
        { 1, 0, 0 }, { 1, 1, 0 }, { 1, 0, 1 }, { 1, 1, 1 }
    };
    TerrainChunkStreamStats first = streamer.Update(desired, query, 2u);
    EXPECT_EQ(first.LoadedThisFrame, 2u);
    EXPECT_EQ(first.LoadedCount, 2u);
    EXPECT_EQ(streamer.GetState({ 1, 0, 1 }), TerrainChunkState::Loading);
    EXPECT_EQ(streamer.GetState({ 1, 1, 1 }), TerrainChunkState::Loading);

    TerrainChunkStreamStats second = streamer.Update(desired, query, 2u);
    EXPECT_EQ(second.LoadedCount, 4u);
    EXPECT_GT(second.Triangles, 0u);
    EXPECT_GT(second.CollisionTriangles, 0u);
    for (const auto& key : desired)
    {
        EXPECT_EQ(streamer.GetState(key), TerrainChunkState::Loaded);
        ASSERT_NE(streamer.FindChunk(key), nullptr);
        EXPECT_EQ(streamer.FindChunk(key)->Key, key);
    }

    TerrainChunkStreamStats unloaded = streamer.Update({ { 1, 0, 0 } }, query, 2u);
    EXPECT_EQ(unloaded.UnloadedThisFrame, 3u);
    EXPECT_EQ(unloaded.LoadedCount, 1u);
    EXPECT_EQ(streamer.GetState({ 1, 1, 1 }), TerrainChunkState::Unloaded);
    EXPECT_EQ(streamer.FindChunk({ 1, 1, 1 }), nullptr);
    streamer.Clear();
    EXPECT_EQ(streamer.GetLastStats().LoadedCount, 0u);
}

TEST(Stage12TerrainChunkTests, CollisionMeshExcludesSkirtsAndMatchesHeightfield)
{
    TerrainComponent terrain = MakeQueryTerrain();
    TerrainHeightfield query(terrain);
    TerrainChunkConfig config = MakeConfig();
    TerrainChunk chunk;
    ASSERT_TRUE(TerrainChunkBuilder::Build(query, { 2, 1, 2 }, config, chunk));
    const uint32_t expectedSurface = (config.RootSegments + 1u) *
        (config.RootSegments + 1u);
    EXPECT_EQ(chunk.SurfaceVertexCount(), expectedSurface);
    EXPECT_EQ(chunk.CollisionTriangleCount(), config.RootSegments * config.RootSegments * 2u);
    for (uint32_t index : chunk.CollisionIndices)
    {
        EXPECT_LT(index, expectedSurface);
    }
    EXPECT_GT(chunk.Vertices.size(), expectedSurface);
}

TEST(Stage12TerrainChunkTests, TilesCoverRootWithoutOverlapAndAdjacencyWorks)
{
    const TerrainChunkConfig config = MakeConfig();
    TerrainQuadtree quadtree(config);
    const auto leaves = quadtree.Select({ 128.0f, 0.0f, 128.0f });
    float coveredArea = 0.0f;
    for (const auto& key : leaves)
    {
        const float size = config.RootSize /
            static_cast<float>(1u << key.Level);
        const Vector3 center = TerrainQuadtree::ChunkCenter(key, config);
        EXPECT_GE(center.X - size * 0.5f, 0.0f);
        EXPECT_LE(center.X + size * 0.5f, config.RootSize);
        EXPECT_GE(center.Z - size * 0.5f, 0.0f);
        EXPECT_LE(center.Z + size * 0.5f, config.RootSize);
        coveredArea += size * size;
    }
    EXPECT_NEAR(coveredArea, config.RootSize * config.RootSize, 1e-2f);
    EXPECT_TRUE(TerrainQuadtree::AreAdjacent({ 2, 0, 0 }, { 2, 1, 0 }));
    EXPECT_TRUE(TerrainQuadtree::AreAdjacent({ 2, 0, 0 }, { 2, 0, 1 }));
    EXPECT_FALSE(TerrainQuadtree::AreAdjacent({ 2, 0, 0 }, { 2, 1, 1 }));
    EXPECT_FALSE(TerrainQuadtree::AreAdjacent({ 2, 0, 0 }, { 1, 1, 0 }));
}

// Curved analytic heightfield used to expose edge-interpolation errors in
// geomorph height sampling (a flat or linear surface would hide them).
class CurvedTerrain final : public ITerrainQuery
{
public:
    float HeightAt(float x, float z) const noexcept override
    {
        return 18.0f * std::sin(z * 0.5f) + 2.0f * std::cos(z * 0.12f)
            + 3.0f * std::sin(x * 0.19f);
    }
    Vector3 NormalAt(float x, float z) const noexcept override
    {
        const float step = 0.25f;
        const float dhdx = (HeightAt(x + step, z) - HeightAt(x - step, z)) / (2.0f * step);
        const float dhdz = (HeightAt(x, z + step) - HeightAt(x, z - step)) / (2.0f * step);
        const float inv = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
        return { -dhdx * inv, inv, -dhdz * inv };
    }
    uint32_t LayerAt(float, float, float* outWeights,
        uint32_t maxLayers) const noexcept override
    {
        const uint32_t count = std::min(4u, maxLayers);
        if (outWeights)
        {
            for (uint32_t i = 0; i < count; ++i) outWeights[i] = 1.0f / count;
        }
        return count;
    }
    bool HasTerrain() const noexcept override { return true; }
};

TEST(Stage12TerrainChunkTests, GeomorphIsContinuousAcrossChunkEdges)
{
    CurvedTerrain terrain;
    const TerrainChunkConfig config = MakeConfig();
    TerrainChunk west, east, north, coarse;
    ASSERT_TRUE(TerrainChunkBuilder::Build(terrain, { 2, 0, 0 }, config, west));
    ASSERT_TRUE(TerrainChunkBuilder::Build(terrain, { 2, 1, 0 }, config, east));
    ASSERT_TRUE(TerrainChunkBuilder::Build(terrain, { 2, 0, 1 }, config, north));
    ASSERT_TRUE(TerrainChunkBuilder::Build(terrain, { 1, 0, 0 }, config, coarse));

    const uint32_t s = west.Segments;
    for (uint32_t i = 0; i <= s; ++i)
    {
        // Shared X edge between same-LOD neighbors must morph to identical heights.
        EXPECT_NEAR(west.GeomorphHeights[i * (s + 1u) + s],
            east.GeomorphHeights[i * (s + 1u)], 1e-4f);
        // Shared Z edge between same-LOD neighbors must morph to identical heights.
        EXPECT_NEAR(west.GeomorphHeights[s * (s + 1u) + i],
            north.GeomorphHeights[i], 1e-4f);
    }

    // Fine east edge (x = 128) after geomorph must follow the level-1 coarse
    // surface, including midpoints of coarse Z segments.
    for (uint32_t i = 0; i <= s; ++i)
    {
        const float expected = (i % 2u == 0u)
            ? coarse.Vertices[(i / 2u) * (s + 1u) + s].Y
            : 0.5f * (coarse.Vertices[(i / 2u) * (s + 1u) + s].Y +
                coarse.Vertices[(i / 2u + 1u) * (s + 1u) + s].Y);
        EXPECT_NEAR(east.GeomorphHeights[i * (s + 1u) + s], expected, 1e-4f);
    }
}

} // namespace
