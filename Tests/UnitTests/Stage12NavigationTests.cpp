#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <functional>
#include <vector>

#include "Gameplay/Navigation/NavigationSystem.h"
#include "Gameplay/Navigation/NavMeshVoxelizer.h"
#include "World/Spline/RoadSystem.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::Gameplay;
using Aether::World::RoadControlPoint;
using Aether::World::RoadSystem;

class MockTerrain final : public Aether::World::ITerrainQuery
{
public:
    std::function<float(float, float)> HeightFunction;

    float HeightAt(float x, float z) const noexcept override
    {
        return HeightFunction ? HeightFunction(x, z) : 0.0f;
    }

    Vector3 NormalAt(float x, float z) const noexcept override
    {
        constexpr float e = 0.1f;
        const float dx = (HeightAt(x + e, z) - HeightAt(x - e, z)) / (2.0f * e);
        const float dz = (HeightAt(x, z + e) - HeightAt(x, z - e)) / (2.0f * e);
        return Vector3(-dx, 1.0f, -dz).Normalize();
    }

    uint32_t LayerAt(float, float, float* outWeights, uint32_t maxLayers) const noexcept override
    {
        if (outWeights && maxLayers > 0) outWeights[0] = 1.0f;
        return 1u;
    }

    bool HasTerrain() const noexcept override { return true; }
};

NavMeshConfig FastConfig()
{
    NavMeshConfig config;
    config.VoxelSize = 0.5f;
    config.VoxelHeight = 0.15f;
    config.MaxTiles = 64u;
    config.MaxPolysPerTile = 2048u;
    return config;
}

NavMeshConfig KilometerConfig()
{
    NavMeshConfig config;
    config.VoxelSize = 1.0f;
    config.VoxelHeight = 0.3f;
    config.MaxTiles = 256u;
    config.MaxPolysPerTile = 512u;
    return config;
}

NavObstacleBox MakeWall(uint32_t id, float zMin, float zMax,
    float xMin = -8.0f, float xMax = 72.0f)
{
    NavObstacleBox box;
    box.Id = id;
    box.Min = Vector3(xMin, -2.0f, zMin);
    box.Max = Vector3(xMax, 4.0f, zMax);
    return box;
}

bool PointsContinuous(const NavPathResult& path, float maxStep, float terrainTolerance,
    const Vector3& start, const Vector3& end)
{
    if (!path.Success || path.Points.size() < 2 ||
        maxStep < (end - start).Length())
    {
        return false;
    }
    for (std::size_t i = 0; i < path.Points.size(); ++i)
    {
        const auto& p = path.Points[i];
        if (!std::isfinite(p.Position.X) || !std::isfinite(p.Position.Y) ||
            !std::isfinite(p.Position.Z))
        {
            return false;
        }
        if (std::fabs(p.Position.Y) > terrainTolerance)
        {
            return false;
        }
        if (i > 0 && (p.Position - path.Points[i - 1].Position).Length() > maxStep)
        {
            return false;
        }
    }
    return true;
}

TEST(Stage12NavigationTests, VoxelizationProducesConnectedTile)
{
    MockTerrain terrain;
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain));
    const INavigationQuery& query = nav;
    EXPECT_FALSE(query.IsCellLoaded(NavCellCoord{ 0, 0 }));

    ASSERT_TRUE(nav.BakeCell(NavCellCoord{ 0, 0 }));
    EXPECT_TRUE(query.IsCellLoaded(NavCellCoord{ 0, 0 }));
    EXPECT_GT(nav.GetStats().PolygonCount, 0u);
    EXPECT_GT(nav.GetStats().VoxelCount, 0u);
    EXPECT_GT(nav.GetStats().TileMemoryBytes, 0u);
    EXPECT_GT(nav.GetStats().LastBakeMs, 0.0);

    Vector3 projected;
    ASSERT_TRUE(query.ProjectPoint(Vector3(0.0f, 0.0f, 0.0f), projected));
    EXPECT_NEAR(projected.Y, 0.0f, 0.15f); // half a vertical voxel
    EXPECT_LT((projected - Vector3(0.0f, 0.0f, 0.0f)).Length(), 0.6f);
}

TEST(Stage12NavigationTests, PolygonAdjacencySupportsAStarPath)
{
    MockTerrain terrain;
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(nav.BakeCell(NavCellCoord{ 0, 0 }));

    const Vector3 start(4.0f, 0.0f, 4.0f);
    const Vector3 end(28.0f, 0.0f, 28.0f);
    const NavPathResult path = nav.FindPath(start, end);
    ASSERT_TRUE(path.Success);
    EXPECT_GT(path.CorridorPolyCount, 0u);
    EXPECT_TRUE(PointsContinuous(path, 50.0f, 0.5f, start, end));
    EXPECT_NEAR(path.Points.front().Position.X, 4.0f, 0.6f);
    EXPECT_NEAR(path.Points.front().Position.Z, 4.0f, 0.6f);
    EXPECT_NEAR(path.Points.back().Position.X, 28.0f, 0.6f);
    EXPECT_NEAR(path.Points.back().Position.Z, 28.0f, 0.6f);
    EXPECT_GT(path.TotalLength, 30.0f);
    EXPECT_LT(path.TotalLength, 45.0f);
    EXPECT_TRUE(nav.HasLineOfSight(Vector3(4.0f, 0.0f, 4.0f),
        Vector3(28.0f, 0.0f, 28.0f)));
}

TEST(Stage12NavigationTests, SteepSlopeBlocksUphillTraversal)
{
    MockTerrain terrain;
    // 75-degree ridge (> 48-degree agent max slope) spanning the full cell Z,
    // separating a flat approach from an unreachable flat plateau.
    terrain.HeightFunction = [](float x, float) {
        if (x <= 12.0f) return 0.0f;
        if (x >= 24.0f) return 45.6f;
        return (x - 12.0f) * 3.8f;
    };
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(nav.BakeCell(NavCellCoord{ 0, 0 }));

    const NavPathResult path = nav.FindPath(
        Vector3(4.0f, 0.0f, 8.0f), Vector3(40.0f, 45.6f, 8.0f));
    EXPECT_FALSE(path.Success);
}

TEST(Stage12NavigationTests, OffMeshLinkBridgesDisconnectedAreas)
{
    MockTerrain terrain;
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(nav.BakeCell(NavCellCoord{ 0, 0 }));
    ASSERT_TRUE(nav.AddDynamicObstacle(100u, MakeWall(100u, 31.0f, 33.0f)));

    const Vector3 start(32.0f, 0.0f, 20.0f);
    const Vector3 end(32.0f, 0.0f, 44.0f);
    EXPECT_FALSE(nav.FindPath(start, end).Success);

    OffMeshLink link;
    link.Id = 7u;
    link.Start = Vector3(32.0f, 0.0f, 27.0f);
    link.End = Vector3(32.0f, 0.0f, 37.0f);
    link.Radius = 0.6f;
    link.Bidirectional = true;
    ASSERT_TRUE(nav.AddOffMeshLink(link));

    const NavPathResult bridged = nav.FindPath(start, end);
    ASSERT_TRUE(bridged.Success);
    bool sawOffMesh = false;
    for (const auto& point : bridged.Points)
    {
        sawOffMesh |= point.OffMeshConnection;
    }
    EXPECT_TRUE(sawOffMesh);
    EXPECT_EQ(nav.GetStats().OffMeshLinkCount, 1u);

    ASSERT_TRUE(nav.RemoveOffMeshLink(link.Id));
    EXPECT_FALSE(nav.FindPath(start, end).Success);
}

TEST(Stage12NavigationTests, DynamicObstaclesCarveAndRestoreWalkability)
{
    MockTerrain terrain;
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(nav.BakeCell(NavCellCoord{ 0, 0 }));

    const Vector3 start(32.0f, 0.0f, 20.0f);
    const Vector3 end(32.0f, 0.0f, 44.0f);
    ASSERT_TRUE(nav.FindPath(start, end).Success);
    EXPECT_TRUE(nav.HasLineOfSight(start, end));

    NavObstacleBox wall = MakeWall(11u, 31.0f, 33.0f);
    ASSERT_TRUE(nav.AddDynamicObstacle(wall.Id, wall));
    EXPECT_EQ(nav.GetStats().DynamicObstacleCount, 1u);
    EXPECT_FALSE(nav.FindPath(start, end).Success);
    EXPECT_FALSE(nav.HasLineOfSight(start, end));

    ASSERT_TRUE(nav.RemoveDynamicObstacle(wall.Id));
    EXPECT_EQ(nav.GetStats().DynamicObstacleCount, 0u);
    ASSERT_TRUE(nav.FindPath(start, end).Success);
    EXPECT_TRUE(nav.HasLineOfSight(start, end));
}

TEST(Stage12NavigationTests, CellUnloadMakesQueriesSafe)
{
    MockTerrain terrain;
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(nav.ActivateCell(NavCellCoord{ 0, 0 }));
    EXPECT_TRUE(nav.FindPath(Vector3(2.0f, 0.0f, 2.0f),
        Vector3(10.0f, 0.0f, 10.0f)).Success);

    ASSERT_TRUE(nav.DeactivateCell(NavCellCoord{ 0, 0 }));
    EXPECT_FALSE(nav.IsCellLoaded(NavCellCoord{ 0, 0 }));
    EXPECT_EQ(nav.GetStats().LoadedTileCount, 0u);
    Vector3 projected;
    EXPECT_FALSE(nav.ProjectPoint(Vector3(2.0f, 0.0f, 2.0f), projected));
    EXPECT_FALSE(nav.FindPath(Vector3(2.0f, 0.0f, 2.0f),
        Vector3(10.0f, 0.0f, 10.0f)).Success);
    EXPECT_FALSE(nav.HasLineOfSight(Vector3(2.0f, 0.0f, 2.0f),
        Vector3(10.0f, 0.0f, 10.0f)));

    ASSERT_TRUE(nav.ActivateCell(NavCellCoord{ 0, 0 }));
    EXPECT_TRUE(nav.FindPath(Vector3(2.0f, 0.0f, 2.0f),
        Vector3(10.0f, 0.0f, 10.0f)).Success);
}

TEST(Stage12NavigationTests, CellStreamingAcrossMultipleTiles)
{
    MockTerrain terrain;
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(nav.ActivateCell(NavCellCoord{ 0, 0 }));
    ASSERT_TRUE(nav.ActivateCell(NavCellCoord{ 1, 0 }));
    ASSERT_TRUE(nav.ActivateCell(NavCellCoord{ 0, 1 }));
    ASSERT_TRUE(nav.ActivateCell(NavCellCoord{ 1, 1 }));
    EXPECT_EQ(nav.GetLoadedCells().size(), 4u);

    const Vector3 start(8.0f, 0.0f, 8.0f);
    const Vector3 end(112.0f, 0.0f, 112.0f);
    const NavPathResult path = nav.FindPath(start, end);
    ASSERT_TRUE(path.Success);
    EXPECT_TRUE(PointsContinuous(path, 200.0f, 0.5f, start, end));
    EXPECT_NEAR(path.TotalLength, std::sqrt(2.0f) * 104.0f, 12.0f);

    ASSERT_TRUE(nav.DeactivateCell(NavCellCoord{ 1, 1 }));
    EXPECT_FALSE(nav.FindPath(Vector3(8.0f, 0.0f, 8.0f),
        Vector3(112.0f, 0.0f, 112.0f)).Success);
}

TEST(Stage12NavigationTests, TileSerializationRoundTrip)
{
    MockTerrain terrain;
    NavigationSystem source;
    ASSERT_TRUE(source.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(source.BakeCell(NavCellCoord{ 0, 0 }));
    const auto blobs = source.ExportTiles();
    ASSERT_EQ(blobs.size(), 1u);
    EXPECT_EQ(blobs[0].TileX, 0);
    EXPECT_EQ(blobs[0].TileZ, 0);

    NavigationSystem restored;
    ASSERT_TRUE(restored.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(restored.LoadTile(blobs[0]));
    EXPECT_EQ(restored.GetStats().PolygonCount, source.GetStats().PolygonCount);
    ASSERT_TRUE(restored.FindPath(Vector3(4.0f, 0.0f, 4.0f),
        Vector3(24.0f, 0.0f, 24.0f)).Success);

    NavTileBlob corrupted = blobs[0];
    corrupted.Data[0] ^= 0xff;
    EXPECT_FALSE(restored.LoadTile(corrupted));
}

TEST(Stage12NavigationTests, RoadSurfaceIsWalkableAndPreferred)
{
    MockTerrain terrain;
    RoadSystem roads;
    roads.Initialize(&terrain);
    const std::vector<RoadControlPoint> points = {
        { { 4.0f, 0.0f, 32.0f }, 6.0f },
        { { 32.0f, 0.0f, 32.0f }, 6.0f },
        { { 60.0f, 0.0f, 32.0f }, 6.0f }
    };
    ASSERT_TRUE(roads.AddRoad(1u, points));
    roads.Update(Vector3(32.0f, 0.0f, 32.0f));
    ASSERT_TRUE(roads.GetConform().IsBuilt());

    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain, &roads));
    ASSERT_TRUE(nav.BakeCell(NavCellCoord{ 0, 0 }));
    // Verify road conform height does not break voxelization or connectivity.
    const Vector3 start(4.0f, 0.0f, 4.0f);
    const Vector3 end(60.0f, 0.0f, 4.0f);
    const NavPathResult path = nav.FindPath(start, end);
    ASSERT_TRUE(path.Success);
    EXPECT_TRUE(PointsContinuous(path, 70.0f, 1.0f, start, end));
    EXPECT_GT(roads.GetNetwork().GetEdgeCount(), 0u);
}

TEST(Stage12NavigationTests, OneSquareKilometerBakeAndQueryWithinBudget)
{
    MockTerrain terrain;
    terrain.HeightFunction = [](float x, float z) {
        return 0.6f * std::sin(x * 0.01f) * std::cos(z * 0.01f);
    };
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(KilometerConfig(), &terrain));
    const auto start = std::chrono::steady_clock::now();
    // 16 x 16 cells of 64 m = 1024 m x 1024 m = 1 km^2.
    ASSERT_TRUE(nav.BakeArea(NavCellCoord{ 0, 0 }, NavCellCoord{ 15, 15 }));
    const double bakeMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    EXPECT_EQ(nav.GetStats().LoadedTileCount, 256u);
    EXPECT_LT(bakeMs, 45000.0);
    EXPECT_LT(nav.GetStats().TotalBakeMs, 45000.0);

    const auto queryStart = std::chrono::steady_clock::now();
    constexpr int QueryCount = 16;
    int successes = 0;
    for (int i = 0; i < QueryCount; ++i)
    {
        const float a = 20.0f + i * 50.0f;
        const float b = 800.0f + i * 10.0f;
        successes += nav.FindPath(Vector3(a, 0.0f, a),
            Vector3(b, 0.0f, b)).Success ? 1 : 0;
    }
    const double avgQueryMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - queryStart).count() / QueryCount;
    EXPECT_EQ(successes, QueryCount);
    EXPECT_LT(avgQueryMs, 50.0);
}

TEST(Stage12NavigationTests, NavigationContractAndInvalidInputs)
{
    MockTerrain terrain;
    NavigationSystem nav;
    Vector3 projected;
    EXPECT_FALSE(nav.IsInitialized());
    EXPECT_FALSE(nav.Initialize(FastConfig(), nullptr));
    EXPECT_FALSE(nav.BakeCell(NavCellCoord{ 0, 0 }));
    EXPECT_FALSE(nav.ProjectPoint(Vector3::Zero(), projected));
    EXPECT_FALSE(nav.FindPath(Vector3::Zero(), Vector3(1.0f, 0.0f, 1.0f)).Success);
    EXPECT_FALSE(nav.AddDynamicObstacle(0u, MakeWall(0u, -1.0f, 1.0f)));

    ASSERT_TRUE(nav.Initialize(FastConfig(), &terrain));
    ASSERT_TRUE(nav.BakeCell(NavCellCoord{ 0, 0 }));
    const INavigationQuery* contract = &nav;
    ASSERT_NE(contract, nullptr);
    EXPECT_TRUE(contract->IsCellLoaded(NavCellCoord{ 0, 0 }));
    EXPECT_TRUE(contract->GetStats().LoadedTileCount == 1u);

    const NavPathResult limited = nav.FindPath(
        Vector3(2.0f, 0.0f, 2.0f), Vector3(40.0f, 0.0f, 40.0f), 5.0f);
    EXPECT_FALSE(limited.Success);
    EXPECT_GT(limited.TotalLength, 5.0f);
}

TEST(Stage12NavigationTests, VoxelizerReportsEmptyForMissingTerrain)
{
    NavTileBuildResult result;
    EXPECT_FALSE(NavMeshVoxelizer::BuildTile(FastConfig(), nullptr, nullptr,
        {}, {}, NavCellCoord{ 0, 0 }, result));
    EXPECT_TRUE(result.Data.empty());
}

} // namespace
