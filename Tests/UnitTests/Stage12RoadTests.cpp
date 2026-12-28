#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Spline/RoadSpline.h"
#include "World/Spline/RoadSystem.h"
#include "World/Spline/RoadTerrainConform.h"
#include "World/Spline/RoadTypes.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using Aether::Math::Vector3;
using Aether::World::ITerrainQuery;
using Aether::World::RoadCell;
using Aether::World::RoadConfig;
using Aether::World::RoadControlPoint;
using Aether::World::RoadSpline;
using Aether::World::RoadSystem;
using Aether::World::RoadTerrainConform;

class RollingTerrain final : public ITerrainQuery
{
public:
    float HeightAt(float x, float z) const noexcept override
    {
        return 2.0f * std::sin(x * 0.035f) +
               1.5f * std::cos(z * 0.045f) +
               0.015f * x;
    }
    Vector3 NormalAt(float x, float z) const noexcept override
    {
        const float step = 0.25f;
        const float dhdx = (HeightAt(x + step, z) - HeightAt(x - step, z)) / (2.0f * step);
        const float dhdz = (HeightAt(x, z + step) - HeightAt(x, z - step)) / (2.0f * step);
        return Vector3{ -dhdx, 1.0f, -dhdz }.Normalize();
    }
    uint32_t LayerAt(float, float, float* outWeights, uint32_t maxLayers) const noexcept override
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

class FlatTerrain final : public ITerrainQuery
{
public:
    explicit FlatTerrain(float height = 0.0f) : m_height(height) {}
    float HeightAt(float, float) const noexcept override { return m_height; }
    Vector3 NormalAt(float, float) const noexcept override { return { 0.0f, 1.0f, 0.0f }; }
    uint32_t LayerAt(float, float, float*, uint32_t) const noexcept override { return 0u; }
    bool HasTerrain() const noexcept override { return true; }
private:
    float m_height;
};

std::vector<RoadControlPoint> MakeStraightRoad(float x, float width = 6.0f)
{
    return {
        { { x, 0.0f, 0.0f },  width, 1.0f, 0.0f, 0.0f },
        { { x, 0.0f, 20.0f }, width, 1.0f, 0.0f, 0.0f },
        { { x, 0.0f, 40.0f }, width, 1.0f, 0.0f, 0.0f },
        { { x, 0.0f, 60.0f }, width, 1.0f, 0.0f, 0.0f }
    };
}

void ActivateGrid(RoadSystem& system, int32_t from, int32_t to)
{
    uint32_t id = 1u;
    for (int32_t z = from; z <= to; ++z)
    {
        for (int32_t x = from; x <= to; ++x)
        {
            system.ActivateCell(id++, x, z);
        }
    }
}

TEST(Stage12RoadTests, CatmullRomPassesThroughControlPointsDeterministically)
{
    RoadSpline spline;
    const auto points = MakeStraightRoad(12.0f);
    spline.Initialize(1u, points, false, 24u);
    ASSERT_TRUE(spline.IsValid());
    EXPECT_GT(spline.GetTotalLength(), 59.0f);
    EXPECT_LT(spline.GetTotalLength(), 62.0f);
    for (std::size_t i = 0; i < points.size(); ++i)
    {
        const float u = static_cast<float>(i);
        const float distance = spline.GetDistanceAtParam(u);
        const auto p = spline.PositionAtDistance(distance);
        EXPECT_NEAR(p.X, points[i].Position.X, 1e-3f) << "control point " << i;
        EXPECT_NEAR(p.Z, points[i].Position.Z, 1e-3f) << "control point " << i;
    }
    for (float u = 0.0f; u <= 3.0f; u += 0.25f)
    {
        EXPECT_NEAR(spline.EvaluateRaw(u).X,
            spline.PositionAtDistance(spline.GetDistanceAtParam(u)).X, 1e-3f);
    }
}

TEST(Stage12RoadTests, ArcLengthParameterizationIsMonotonicAndUniform)
{
    RoadSpline spline;
    spline.Initialize(2u, {
        { { 0.0f, 0.0f, 0.0f }, 6.0f, 1.0f, 0.0f, 0.0f },
        { { 8.0f, 0.0f, 20.0f }, 6.0f, 1.0f, 0.0f, 0.0f },
        { { -6.0f, 0.0f, 45.0f }, 5.0f, 1.0f, 0.0f, 0.0f },
        { { 4.0f, 0.0f, 70.0f }, 5.0f, 1.0f, 0.0f, 0.0f }
    }, false, 32u);
    ASSERT_TRUE(spline.IsValid());
    const float total = spline.GetTotalLength();
    float previous = 0.0f;
    for (uint32_t i = 0; i <= 60; ++i)
    {
        const float d = total * static_cast<float>(i) / 60.0f;
        const float u = spline.GetParamAtDistance(d);
        EXPECT_GE(u, previous - 1e-6f);
        EXPECT_NEAR(spline.GetDistanceAtParam(u), d, 0.05f);
        previous = u;
    }
    const auto a = spline.PositionAtDistance(total * 0.25f);
    const auto b = spline.PositionAtDistance(total * 0.25f + 1.0f);
    EXPECT_NEAR((b - a).Length(), 1.0f, 0.02f);
}

TEST(Stage12RoadTests, TangentNormalAndBankedFrameAreContinuous)
{
    RoadSpline spline;
    spline.Initialize(3u, {
        { { 0.0f, 0.0f, 0.0f }, 6.0f, 1.0f, 0.0f, 0.0f },
        { { 0.0f, 0.0f, 20.0f }, 6.0f, 1.0f, 0.08f, 0.0f },
        { { 6.0f, 0.0f, 40.0f }, 6.0f, 1.0f, 0.08f, 0.0f },
        { { 6.0f, 0.0f, 60.0f }, 6.0f, 1.0f, 0.0f, 0.0f }
    }, false, 24u);
    ASSERT_TRUE(spline.IsValid());
    for (float u = 1.0f; u < 3.0f; u += 1.0f)
    {
        const float d = spline.GetDistanceAtParam(u);
        const auto before = spline.FrameAtDistance(d - 0.05f);
        const auto after = spline.FrameAtDistance(d + 0.05f);
        EXPECT_LT((before.Tangent - after.Tangent).Length(), 0.03f) << "u=" << u;
        EXPECT_LT((before.Normal - after.Normal).Length(), 0.03f) << "u=" << u;
        EXPECT_LT((before.Right - after.Right).Length(), 0.03f) << "u=" << u;
    }
    for (float d = 0.0f; d < spline.GetTotalLength(); d += 1.5f)
    {
        const auto frame = spline.FrameAtDistance(d);
        EXPECT_NEAR(frame.Tangent.Dot(frame.Right), 0.0f, 1e-4f);
        EXPECT_NEAR(frame.Tangent.Dot(frame.Normal), 0.0f, 1e-4f);
        EXPECT_NEAR(frame.Right.Dot(frame.Normal), 0.0f, 1e-4f);
        EXPECT_GT(frame.Normal.Y, 0.9f);
    }
}

TEST(Stage12RoadTests, TerrainConformancePreventsInterpenetrationAndBlendsEdges)
{
    RollingTerrain terrain;
    RoadSystem system;
    RoadConfig config;
    config.CellSize = 64.0f;
    config.StationSpacing = 2.0f;
    config.ConformOffset = 0.05f;
    system.Initialize(&terrain, config);
    ASSERT_TRUE(system.AddRoad(1u, MakeStraightRoad(16.0f)));
    ActivateGrid(system, 0, 1);
    system.Update({ 16.0f, 10.0f, 30.0f });

    const auto& stations = system.GetConform().GetStations();
    ASSERT_FALSE(stations.empty());
    EXPECT_LE(system.GetStats().MaxClearanceError, 1e-4f);
    for (const auto& station : stations)
    {
        for (std::size_t j = 0; j < Aether::World::RoadStations::Count; ++j)
        {
            const auto& sample = station.Samples[j];
            const float absN = std::fabs(Aether::World::RoadStations::Lateral[j]);
            if (absN <= 1.0f)
            {
                EXPECT_GE(sample.SurfaceHeight - sample.TerrainHeight,
                    config.ConformOffset - 1e-3f);
            }
            if (absN >= Aether::World::RoadStations::BlendRatio)
            {
                EXPECT_NEAR(sample.SurfaceHeight - sample.TerrainHeight,
                    config.ConformOffset * 0.5f, 1e-3f);
            }
        }
    }
    ASSERT_FALSE(system.GetMesh().IsEmpty());
    for (const auto& vertex : system.GetMesh().Vertices)
    {
        EXPECT_GE(vertex.Position.Y - terrain.HeightAt(
            vertex.Position.X, vertex.Position.Z), -1e-3f);
    }
}

TEST(Stage12RoadTests, EarthworksRecordCutAndFillWithLocalizedInfluence)
{
    RollingTerrain terrain;
    RoadTerrainConform conform;
    RoadConfig config;
    config.StationSpacing = 2.0f;
    config.SmoothingRadius = 8.0f;
    config.MaxGrade = 0.18f;
    RoadSpline spline;
    spline.Initialize(1u, MakeStraightRoad(16.0f), false, 24u);
    conform.Build({ spline }, terrain, config);
    ASSERT_GT(conform.GetStationCount(), 20u);
    EXPECT_GT(conform.GetCutVolume(), 0.0f);
    EXPECT_GT(conform.GetFillVolume(), 0.0f);
    float maxCutFill = 0.0f;
    bool hasCut = false;
    bool hasFill = false;
    for (const auto& station : conform.GetStations())
    {
        maxCutFill = std::max(maxCutFill, std::fabs(station.SignedCutFill));
        hasCut = hasCut || station.SignedCutFill < 0.0f;
        hasFill = hasFill || station.SignedCutFill > 0.0f;
    }
    EXPECT_GT(maxCutFill, 0.05f);
    EXPECT_TRUE(hasCut || hasFill);
    EXPECT_FLOAT_EQ(conform.EarthworkHeightAt(-200.0f, -200.0f), 0.0f);
    EXPECT_NE(conform.EarthworkHeightAt(16.0f, 30.0f), 0.0f);
}

TEST(Stage12RoadTests, SurfaceWeightsAreNormalizedAndUVFollowsWorldMeters)
{
    using Aether::World::RoadTerrainConform;
    float paved = 0.0f, shoulder = 0.0f, natural = 0.0f;
    RoadTerrainConform::SurfaceWeights(0.0f, paved, shoulder, natural);
    EXPECT_FLOAT_EQ(paved, 1.0f);
    EXPECT_FLOAT_EQ(shoulder, 0.0f);
    RoadTerrainConform::SurfaceWeights(1.125f, paved, shoulder, natural);
    EXPECT_NEAR(paved + shoulder + natural, 1.0f, 1e-5f);
    EXPECT_GT(shoulder, 0.0f);
    RoadTerrainConform::SurfaceWeights(1.6f, paved, shoulder, natural);
    EXPECT_FLOAT_EQ(natural, 1.0f);

    FlatTerrain flat(1.0f);
    RoadSystem system;
    RoadConfig config;
    config.TextureTileMeters = 4.0f;
    config.CrownHeight = 0.0f;
    system.Initialize(&flat, config);
    system.AddRoad(1u, MakeStraightRoad(0.0f));
    ActivateGrid(system, 0, 1);
    system.Update({ 0.0f, 10.0f, 30.0f });
    const auto& mesh = system.GetMesh();
    ASSERT_FALSE(mesh.IsEmpty());
    // Adjacent UV.y steps should equal stationSpacing / textureTileMeters.
    std::vector<float> vValues;
    for (const auto& vertex : mesh.Vertices)
    {
        if (std::fabs(vertex.Position.X) < 1e-4f && vertex.EdgeMask < 0.01f)
            vValues.push_back(vertex.UV.Y);
    }
    ASSERT_GT(vValues.size(), 5u);
    std::sort(vValues.begin(), vValues.end());
    EXPECT_NEAR(vValues[1] - vValues[0], config.StationSpacing / config.TextureTileMeters, 1e-3f);
}

TEST(Stage12RoadTests, NetworkMergesEndpointsDetectsJunctionAndConnectivity)
{
    RollingTerrain terrain;
    RoadSystem system;
    RoadConfig config;
    config.NodeSnapRadius = 3.0f;
    config.IntersectionRadius = 4.0f;
    system.Initialize(&terrain, config);
    ASSERT_TRUE(system.AddRoad(1u, MakeStraightRoad(0.0f)));
    // Shares control point (0,0,20) with road 1 -> T-junction + endpoint merge.
    ASSERT_TRUE(system.AddRoad(2u, {
        { { 0.0f, 0.0f, 20.0f }, 5.0f, 1.0f, 0.0f, 0.0f },
        { { 30.0f, 0.0f, 20.0f }, 5.0f, 1.0f, 0.0f, 0.0f },
        { { 60.0f, 0.0f, 20.0f }, 5.0f, 1.0f, 0.0f, 0.0f }
    }));
    ActivateGrid(system, 0, 1);
    system.Update({ 20.0f, 10.0f, 20.0f });

    const auto& network = system.GetNetwork();
    EXPECT_GE(network.GetNodeCount(), 4u);
    EXPECT_GE(network.GetEdgeCount(), 3u);
    EXPECT_GE(network.GetIntersectionCount(), 1u);
    for (const auto& intersection : network.GetIntersections())
    {
        ASSERT_NE(network.FindNode(intersection.NodeId), nullptr);
        EXPECT_FALSE(intersection.EdgeIds.empty());
    }
    const auto components = network.GetConnectedComponents();
    ASSERT_EQ(components.size(), 1u);
    EXPECT_EQ(components[0].size(), network.GetNodeCount());
    for (const auto& node : network.GetNodes())
    {
        EXPECT_EQ(node.Neighbors.size(), node.EdgeIds.size());
        EXPECT_TRUE(network.AreConnected(network.GetNodes().front().Id, node.Id));
    }
    float nearestDistance = 0.0f;
    EXPECT_EQ(network.FindNearestRoad(0.0f, 35.0f, nearestDistance), 1u);
    EXPECT_LT(nearestDistance, 1.0f);
}

TEST(Stage12RoadTests, CellOwnershipAndDeactivationReleasesRoadGeometry)
{
    FlatTerrain flat(0.0f);
    RoadSystem system;
    RoadConfig config;
    config.CellSize = 32.0f;
    system.Initialize(&flat, config);
    system.AddRoad(1u, MakeStraightRoad(0.0f));
    system.ActivateCell(10u, 0, 0);
    system.ActivateCell(11u, 0, 1);
    system.ActivateCell(10u, 0, 0);
    EXPECT_EQ(system.GetCellCount(), 2u);
    EXPECT_TRUE(system.HasCell(10u));
    const RoadCell* cell = system.FindCell(11u);
    ASSERT_NE(cell, nullptr);
    EXPECT_FLOAT_EQ(cell->Origin.Y, 32.0f);

    system.Update({ 16.0f, 10.0f, 16.0f });
    EXPECT_FALSE(system.GetMesh().IsEmpty());
    EXPECT_EQ(system.GetStats().RoadCellCount, system.GetMesh().Cells.size());
    system.DeactivateCell(10u);
    system.DeactivateCell(11u);
    system.Update({ 16.0f, 10.0f, 16.0f });
    EXPECT_TRUE(system.GetMesh().IsEmpty());
    EXPECT_EQ(system.GetStats().TriangleCount, 0u);
    EXPECT_EQ(system.GetStats().VertexCount, 0u);
    EXPECT_FALSE(system.IsInitialized() == false);
    system.Shutdown();
    EXPECT_FALSE(system.IsInitialized());
    EXPECT_EQ(system.GetRoadCount(), 0u);
}

TEST(Stage12RoadTests, RebuildIsDeterministicAndDistanceCulled)
{
    FlatTerrain flat(0.0f);
    RoadSystem system;
    RoadConfig config;
    config.CellSize = 64.0f;
    config.MaxCullDistance = 80.0f;
    system.Initialize(&flat, config);
    system.AddRoad(1u, MakeStraightRoad(0.0f));
    ActivateGrid(system, 0, 1);
    system.Update({ 0.0f, 10.0f, 30.0f });
    const auto first = system.GetMesh();
    ASSERT_FALSE(first.IsEmpty());
    const uint32_t rebuildCount = system.GetRebuildCount();

    system.Update({ 0.0f, 10.0f, 30.0f });
    EXPECT_EQ(system.GetRebuildCount(), rebuildCount + 1u);
    EXPECT_EQ(first.Indices, system.GetMesh().Indices);
    ASSERT_EQ(first.Vertices.size(), system.GetMesh().Vertices.size());
    for (std::size_t i = 0; i < first.Vertices.size(); ++i)
    {
        EXPECT_FLOAT_EQ(first.Vertices[i].Position.Y,
            system.GetMesh().Vertices[i].Position.Y);
        EXPECT_FLOAT_EQ(first.Vertices[i].CutFill,
            system.GetMesh().Vertices[i].CutFill);
    }
    system.Update({ 5000.0f, 10.0f, 5000.0f });
    EXPECT_TRUE(system.GetMesh().IsEmpty());
}

TEST(Stage12RoadTests, ClosedSplineWrapsAndMaxGradeIsRespected)
{
    RoadSpline spline;
    spline.Initialize(7u, {
        { { 0.0f, 0.0f, 0.0f }, 6.0f, 1.0f, 0.0f, 0.0f },
        { { 40.0f, 0.0f, 0.0f }, 6.0f, 1.0f, 0.0f, 0.0f },
        { { 40.0f, 0.0f, 40.0f }, 6.0f, 1.0f, 0.0f, 0.0f },
        { { 0.0f, 0.0f, 40.0f }, 6.0f, 1.0f, 0.0f, 0.0f }
    }, true, 16u);
    ASSERT_TRUE(spline.IsValid());
    const auto start = spline.FrameAtDistance(0.0f).Position;
    const auto end = spline.FrameAtDistance(spline.GetTotalLength()).Position;
    EXPECT_NEAR(start.X, end.X, 1e-3f);
    EXPECT_NEAR(start.Z, end.Z, 1e-3f);

    RollingTerrain terrain;
    RoadTerrainConform conform;
    RoadConfig config;
    config.StationSpacing = 2.0f;
    config.SmoothingRadius = 6.0f;
    config.MaxGrade = 0.15f;
    conform.Build({ spline }, terrain, config);
    const auto& stations = conform.GetStations();
    ASSERT_GT(stations.size(), 10u);
    for (std::size_t i = 1u; i < stations.size(); ++i)
    {
        const float ds = stations[i].ArcLength - stations[i - 1u].ArcLength;
        const float slope = std::fabs(stations[i].ProfileHeight -
            stations[i - 1u].ProfileHeight) / std::max(0.001f, ds);
        EXPECT_LE(slope, config.MaxGrade + 1e-4f);
    }
}

} // namespace
