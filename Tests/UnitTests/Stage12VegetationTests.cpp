#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Vegetation/VegetationDensityMap.h"
#include "World/Vegetation/VegetationScatter.h"
#include "World/Vegetation/VegetationSystem.h"

namespace
{

using Aether::Math::Vector3;
using Aether::Renderer::InstanceCullingConfig;
using Aether::Renderer::InstanceSource;
using Aether::Renderer::InstanceType;
using Aether::World::ITerrainQuery;
using Aether::World::VegetationBiome;
using Aether::World::VegetationDensityMap;
using Aether::World::VegetationScatter;
using Aether::World::VegetationScatterConfig;
using Aether::World::VegetationSpecies;
using Aether::World::VegetationSystem;
using Aether::World::VegetationSystemConfig;
using Aether::World::VegetationWindParams;

class TestTerrain final : public ITerrainQuery
{
public:
    float HeightAt(float x, float z) const noexcept override
    {
        return 2.0f * std::sin(x * 0.08f) + 1.5f * std::cos(z * 0.06f);
    }
    Vector3 NormalAt(float x, float z) const noexcept override
    {
        const float step = 0.25f;
        const float dhdx = (HeightAt(x + step, z) - HeightAt(x - step, z)) / (2.0f * step);
        const float dhdz = (HeightAt(x, z + step) - HeightAt(x, z - step)) / (2.0f * step);
        const float inv = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
        return { -dhdx * inv, inv, -dhdz * inv };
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

VegetationSpecies MakeSpecies(uint32_t id, float density = 0.8f)
{
    VegetationSpecies spec;
    spec.Id = id;
    spec.Name = "TestSpecies";
    spec.Density = density;
    spec.MinHeight = -100.0f;
    spec.MaxHeight = 100.0f;
    spec.MaxSlopeDegrees = 45.0f;
    spec.WindStrength = 0.3f;
    spec.Collidable = false;
    spec.Interactable = false;
    return spec;
}

TEST(Stage12VegetationTests, DensityMapIsDeterministicAndBilinearlySampled)
{
    VegetationDensityMap a, b;
    ASSERT_TRUE(a.Initialize(17, 256.0f, VegetationBiome::Forest, 99u));
    ASSERT_TRUE(b.Initialize(17, 256.0f, VegetationBiome::Forest, 99u));
    EXPECT_FLOAT_EQ(a.Sample(37.0f, 81.0f), b.Sample(37.0f, 81.0f));
    EXPECT_FLOAT_EQ(a.Sample(0.0f, 0.0f), a.At(0, 0));
    EXPECT_FLOAT_EQ(a.Sample(256.0f, 256.0f), a.At(16, 16));
    a.Set(4, 4, 0.25f);
    a.Set(5, 4, 0.75f);
    const float cellStep = 256.0f / 16.0f;
    EXPECT_NEAR(a.Sample(4.5f * cellStep, 4.0f * cellStep), 0.5f, 1e-5f);
}

TEST(Stage12VegetationTests, ScatterIsDeterministicAcrossRepeatedCells)
{
    TestTerrain terrain;
    std::vector<VegetationSpecies> species = { MakeSpecies(1), MakeSpecies(2) };
    VegetationScatterConfig config;
    config.AttemptsPerCell = 24;
    std::vector<Aether::World::VegetationInstance> first, second;
    VegetationScatter::ScatterCell(terrain, 3, -2, 64.0f, species, config, first);
    VegetationScatter::ScatterCell(terrain, 3, -2, 64.0f, species, config, second);
    ASSERT_FALSE(first.empty());
    ASSERT_EQ(first.size(), second.size());
    for (std::size_t i = 0; i < first.size(); ++i)
    {
        EXPECT_FLOAT_EQ(first[i].Position.X, second[i].Position.X);
        EXPECT_FLOAT_EQ(first[i].Position.Z, second[i].Position.Z);
        EXPECT_FLOAT_EQ(first[i].Scale, second[i].Scale);
        EXPECT_EQ(first[i].SpeciesIndex, second[i].SpeciesIndex);
    }
}

TEST(Stage12VegetationTests, ScatterRespectsDensityScaleAndSpeciesDensity)
{
    TestTerrain terrain;
    std::vector<VegetationSpecies> species = { MakeSpecies(1, 0.8f) };
    VegetationScatterConfig low;
    low.AttemptsPerCell = 64;
    low.DensityScale = 0.05f;
    VegetationScatterConfig high = low;
    high.DensityScale = 1.0f;
    std::vector<Aether::World::VegetationInstance> sparse, dense;
    VegetationScatter::ScatterCell(terrain, 0, 0, 64.0f, species, low, sparse);
    VegetationScatter::ScatterCell(terrain, 0, 0, 64.0f, species, high, dense);
    EXPECT_LT(sparse.size(), dense.size());
    EXPECT_GT(dense.size(), 10u);
}

TEST(Stage12VegetationTests, SlopeAndHeightBoundsExcludeUnsuitablePositions)
{
    TestTerrain terrain;
    VegetationSpecies flatOnly = MakeSpecies(1, 1.0f);
    flatOnly.MinHeight = 0.0f;
    flatOnly.MaxHeight = 0.5f;
    flatOnly.MaxSlopeDegrees = 5.0f;
    VegetationScatterConfig config;
    config.AttemptsPerCell = 128;
    std::vector<Aether::World::VegetationInstance> instances;
    VegetationScatter::ScatterCell(terrain, 1, 1, 64.0f, { flatOnly }, config, instances);
    for (const auto& instance : instances)
    {
        EXPECT_GE(instance.Position.Y, flatOnly.MinHeight);
        EXPECT_LE(instance.Position.Y, flatOnly.MaxHeight);
        const Vector3 normal = terrain.NormalAt(instance.Position.X, instance.Position.Z);
        EXPECT_LE(VegetationScatter::ComputeSlopeDegrees(normal), flatOnly.MaxSlopeDegrees);
    }
    EXPECT_TRUE(instances.empty() || instances.size() < 128u);
    EXPECT_NEAR(VegetationScatter::ComputeSlopeDegrees({ 0.0f, 1.0f, 0.0f }), 0.0f, 1e-5f);
    EXPECT_GT(VegetationScatter::ComputeSlopeDegrees({ 1.0f, 0.0f, 0.0f }), 89.0f);
}

TEST(Stage12VegetationTests, LodCrossfadeIsContinuousAndMonotonic)
{
    float prev = 1.0f;
    for (int i = 0; i <= 20; ++i)
    {
        const float d = 32.0f + 64.0f * (static_cast<float>(i) / 20.0f);
        const float alpha = VegetationScatter::ComputeLodAlpha(d, 32.0f, 96.0f);
        EXPECT_LE(alpha, prev + 1e-6f);
        EXPECT_GE(alpha, 0.0f);
        EXPECT_LE(alpha, 1.0f);
        prev = alpha;
    }
    EXPECT_FLOAT_EQ(VegetationScatter::ComputeLodAlpha(0.0f, 32.0f, 96.0f), 1.0f);
    EXPECT_FLOAT_EQ(VegetationScatter::ComputeLodAlpha(200.0f, 32.0f, 96.0f), 0.0f);
    EXPECT_NEAR(VegetationScatter::ComputeLodAlpha(64.0f, 32.0f, 96.0f), 0.5f, 1e-5f);
    EXPECT_EQ(VegetationScatter::SelectLodLevel(10.0f, 32.0f, 96.0f), 0u);
    EXPECT_EQ(VegetationScatter::SelectLodLevel(200.0f, 32.0f, 96.0f), 1u);
}

TEST(Stage12VegetationTests, WindOffsetIsDeterministicAndDisabledByStrength)
{
    VegetationWindParams params;
    params.TimeSeconds = 1.25f;
    params.Strength = 1.0f;
    params.Frequency = 2.0f;
    const Vector3 p = { 12.0f, 3.0f, -7.0f };
    const Vector3 a = VegetationScatter::ComputeWindOffset(p, 0.7f, 0.4f, params);
    const Vector3 b = VegetationScatter::ComputeWindOffset(p, 0.7f, 0.4f, params);
    EXPECT_FLOAT_EQ(a.X, b.X);
    EXPECT_FLOAT_EQ(a.Z, b.Z);
    EXPECT_GT(std::abs(a.X) + std::abs(a.Z), 1e-4f);
    params.Strength = 0.0f;
    const Vector3 disabled = VegetationScatter::ComputeWindOffset(p, 0.7f, 0.4f, params);
    EXPECT_FLOAT_EQ(disabled.X, 0.0f);
    EXPECT_FLOAT_EQ(disabled.Z, 0.0f);
}

TEST(Stage12VegetationTests, CellActivationAndDeactivationStreamInstances)
{
    TestTerrain terrain;
    VegetationDensityMap density;
    ASSERT_TRUE(density.Initialize(9, 256.0f, VegetationBiome::Grassland, 7u));
    VegetationSystem system;
    VegetationSystemConfig config;
    config.CellSize = 64.0f;
    config.Scatter.AttemptsPerCell = 16;
    system.Initialize(&terrain, &density, { MakeSpecies(1) }, config);

    system.ActivateCell(101u, 0, 0);
    system.ActivateCell(102u, 1, 0);
    system.Update({ 0.0f, 0.0f, 0.0f });
    EXPECT_EQ(system.GetStats().ActiveCells, 2u);
    EXPECT_GT(system.GetStats().InstanceCount, 0u);
    EXPECT_EQ(system.GetCellInstanceCount(101u) + system.GetCellInstanceCount(102u),
        system.GetStats().InstanceCount);
    system.DeactivateCell(101u);
    EXPECT_EQ(system.GetCellInstanceCount(101u), 0u);
    EXPECT_EQ(system.GetStats().ActiveCells, 1u);
    system.DeactivateCell(102u);
    system.Update({ 0.0f, 0.0f, 0.0f });
    EXPECT_EQ(system.GetStats().InstanceCount, 0u);
    EXPECT_EQ(system.GetStats().BatchCount, 0u);
}

TEST(Stage12VegetationTests, BatchesMatchInstanceSourcesAndGpuWindData)
{
    TestTerrain terrain;
    VegetationDensityMap density;
    ASSERT_TRUE(density.Initialize(9, 256.0f, VegetationBiome::Forest, 11u));
    VegetationSystem system;
    VegetationSystemConfig config;
    config.CellSize = 64.0f;
    config.Scatter.AttemptsPerCell = 20;
    system.Initialize(&terrain, &density, { MakeSpecies(1), MakeSpecies(2) }, config);
    system.ActivateCell(1u, 0, 0);
    system.Update({ 0.0f, 0.0f, 0.0f }, 3.0f);

    std::vector<InstanceSource> sources;
    InstanceCullingConfig culling;
    system.BuildInstanceSources(sources, &culling);
    const auto windData = system.BuildGpuWindData();
    ASSERT_EQ(sources.size(), system.GetStats().InstanceCount);
    ASSERT_EQ(windData.size(), sources.size());
    for (const auto& batch : system.GetBatches())
    {
        EXPECT_EQ(batch.Key.Type, InstanceType::Vegetation);
        EXPECT_GT(batch.Count, 0u);
        EXPECT_LE(batch.Offset + batch.Count, sources.size());
    }
    EXPECT_FLOAT_EQ(culling.RuleFor(InstanceType::Vegetation).MaxDistance,
        config.MaxCullDistance);
    const uint32_t totalBatchInstances = std::accumulate(system.GetBatches().begin(),
        system.GetBatches().end(), 0u,
        [](uint32_t acc, const auto& b) { return acc + b.Count; });
    EXPECT_EQ(totalBatchInstances, sources.size());
}

TEST(Stage12VegetationTests, CollisionAndInteractionFlagsAreHonored)
{
    TestTerrain terrain;
    VegetationSpecies tree = MakeSpecies(1, 1.0f);
    tree.Collidable = true;
    tree.Interactable = true;
    VegetationSystem system;
    VegetationSystemConfig config;
    config.Scatter.AttemptsPerCell = 32;
    config.Scatter.DensityScale = 1.0f;
    system.Initialize(&terrain, nullptr, { tree }, config);
    system.ActivateCell(1u, 0, 0);
    system.Update({ 0.0f, 0.0f, 0.0f });
    EXPECT_TRUE(system.GetCollidableInstances().empty()); // collision disabled by default
    EXPECT_EQ(system.GetInteractableInstances().size(), system.GetStats().InstanceCount);
    EXPECT_EQ(system.GetStats().CollidableCount, system.GetStats().InstanceCount);

    VegetationSystemConfig enabled = config;
    enabled.CollisionEnabled = true;
    system.Initialize(&terrain, nullptr, { tree }, enabled);
    system.ActivateCell(1u, 0, 0);
    system.Update({ 0.0f, 0.0f, 0.0f });
    EXPECT_EQ(system.GetCollidableInstances().size(), system.GetStats().InstanceCount);
}

TEST(Stage12VegetationTests, DrawCallCountStaysWithinBudgetAt100kInstances)
{
    TestTerrain terrain;
    VegetationDensityMap density;
    ASSERT_TRUE(density.Initialize(17, 512.0f, VegetationBiome::Forest, 5u));
    std::vector<VegetationSpecies> species;
    for (uint32_t i = 0; i < 5u; ++i)
    {
        VegetationSpecies spec = MakeSpecies(i, 0.95f);
        spec.LodNear = 24.0f + i * 4.0f;
        spec.LodFar = 96.0f + i * 4.0f;
        species.push_back(spec);
    }
    VegetationSystem system;
    VegetationSystemConfig config;
    config.CellSize = 32.0f;
    config.MaxDrawCalls = 16u;
    config.Scatter.AttemptsPerCell = 64;
    system.Initialize(&terrain, &density, species, config);
    // 40x40 = 1600 cells * 64 attempts * 5 species ~ 100k candidate instances.
    for (int32_t z = 0; z < 40; ++z)
    {
        for (int32_t x = 0; x < 40; ++x)
        {
            system.ActivateCell(static_cast<uint32_t>(z * 40 + x), x, z);
        }
    }
    system.Update({ 0.0f, 0.0f, 0.0f });
    EXPECT_GT(system.GetStats().InstanceCount, 50000u);
    EXPECT_LE(system.GetStats().DrawCallCount, config.MaxDrawCalls);
    EXPECT_LE(system.GetBatches().size(), 10u); // 5 species x 2 LOD levels
}

TEST(Stage12VegetationTests, PerTypeCullingConfigIsPopulated)
{
    TestTerrain terrain;
    VegetationSystem system;
    VegetationSystemConfig config;
    config.MaxCullDistance = 123.0f;
    config.ScreenSizeThreshold = 0.02f;
    system.Initialize(&terrain, nullptr, { MakeSpecies(1) }, config);
    InstanceCullingConfig culling;
    std::vector<InstanceSource> sources;
    system.BuildInstanceSources(sources, &culling);
    EXPECT_FLOAT_EQ(culling.RuleFor(InstanceType::Vegetation).MaxDistance, 123.0f);
    EXPECT_FLOAT_EQ(culling.RuleFor(InstanceType::Vegetation).ScreenSizeThreshold, 0.02f);
    EXPECT_TRUE(culling.RuleFor(InstanceType::Vegetation).CastShadow);
}

} // namespace
