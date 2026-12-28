#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Water/WaterBuoyancy.h"
#include "World/Water/WaterShoreline.h"
#include "World/Water/WaterSystem.h"
#include "World/Water/WaterWaves.h"

namespace
{

using Aether::Math::Vector3;
using Aether::World::ITerrainQuery;
using Aether::World::WaterBuoyancy;
using Aether::World::WaterBuoyancyResult;
using Aether::World::WaterCell;
using Aether::World::WaterConfig;
using Aether::World::WaterShoreline;
using Aether::World::WaterSystem;
using Aether::World::WaterWaveParams;
using Aether::World::WaterWaves;

class BasinTerrain final : public ITerrainQuery
{
public:
    // A smooth basin: center at (128,128) is 4 m below water, edges rise above.
    float HeightAt(float x, float z) const noexcept override
    {
        const float dx = (x - 128.0f) / 60.0f;
        const float dz = (z - 128.0f) / 60.0f;
        return -4.0f + 5.0f * (dx * dx + dz * dz);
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
    explicit FlatTerrain(float height = -2.0f) : m_height(height) {}
    float HeightAt(float, float) const noexcept override { return m_height; }
    Vector3 NormalAt(float, float) const noexcept override { return { 0.0f, 1.0f, 0.0f }; }
    uint32_t LayerAt(float, float, float*, uint32_t) const noexcept override { return 0u; }
    bool HasTerrain() const noexcept override { return true; }
private:
    float m_height;
};

TEST(Stage12WaterTests, GerstnerWavesAreDeterministicAndBounded)
{
    WaterWaveParams params;
    params.TimeSeconds = 3.75f;
    Vector3 dispA, normalA, dispB, normalB;
    float crestA = 0.0f, crestB = 0.0f;
    WaterWaves::Sample(17.5f, 42.25f, params, dispA, normalA, crestA);
    WaterWaves::Sample(17.5f, 42.25f, params, dispB, normalB, crestB);
    EXPECT_FLOAT_EQ(dispA.X, dispB.X);
    EXPECT_FLOAT_EQ(dispA.Y, dispB.Y);
    EXPECT_FLOAT_EQ(dispA.Z, dispB.Z);
    EXPECT_FLOAT_EQ(crestA, crestB);

    float maxAmplitude = 0.0f;
    for (const auto& wave : params.Waves) maxAmplitude += wave.Amplitude;
    for (float t = 0.0f; t < 20.0f; t += 0.7f)
    {
        params.TimeSeconds = t;
        for (float x = 0.0f; x < 64.0f; x += 8.0f)
        {
            const float elevation = WaterWaves::ElevationAt(x, 31.0f, params);
            EXPECT_LE(std::abs(elevation), maxAmplitude + 1e-5f);
        }
    }
    EXPECT_GT(normalA.Y, 0.0f);
}

TEST(Stage12WaterTests, WaveHeightMatchesDisplacementAndNormalPointsUp)
{
    WaterWaveParams params;
    params.WaterLevel = 1.25f;
    params.TimeSeconds = 1.5f;
    Vector3 disp, normal;
    float crest = 0.0f;
    WaterWaves::Sample(23.0f, -11.0f, params, disp, normal, crest);
    EXPECT_NEAR(WaterWaves::HeightAt(23.0f, -11.0f, params),
        params.WaterLevel + disp.Y, 1e-5f);
    EXPECT_NEAR(normal.Normalize().Y, normal.Y, 1e-5f);
    EXPECT_GE(crest, 0.0f);
    EXPECT_LE(crest, 1.0f);
}

TEST(Stage12WaterTests, ShorelineDepthAndFoamClassification)
{
    BasinTerrain terrain;
    constexpr float waterLevel = 0.0f;
    EXPECT_NEAR(WaterShoreline::DepthAt(128.0f, 128.0f, waterLevel, terrain), 4.0f, 1e-5f);
    EXPECT_TRUE(WaterShoreline::IsUnderwater(128.0f, 128.0f, waterLevel, terrain));
    EXPECT_FALSE(WaterShoreline::IsUnderwater(0.0f, 0.0f, waterLevel, terrain));
    EXPECT_TRUE(WaterShoreline::IsShoreline(128.0f + 53.5f, 128.0f,
        waterLevel, terrain, 1.5f));
    EXPECT_FALSE(WaterShoreline::IsShoreline(128.0f, 128.0f,
        waterLevel, terrain, 1.5f));
    EXPECT_GT(WaterShoreline::FoamWeight(0.2f, 1.5f, 0.0f),
        WaterShoreline::FoamWeight(1.0f, 1.5f, 0.0f));
    EXPECT_FLOAT_EQ(WaterShoreline::FoamWeight(-1.0f, 1.5f, 0.0f), 1.0f);
    EXPECT_NEAR(WaterShoreline::DepthTintFactor(1.25f, 2.5f), 0.5f, 1e-5f);
}

TEST(Stage12WaterTests, BuoyancyEquilibriumAndSubmersion)
{
    WaterConfig config;
    WaterWaveParams waves;
    waves.TimeSeconds = 0.0f;
    const float volume = 1.0f;
    const float radius = std::cbrt(volume * 3.0f / (4.0f * 3.14159265358979323846f));
    const float mass = config.BuoyancyDensity * volume * 0.5f;
    const float gravity = WaterWaves::kGravity;

    // At neutral equilibrium the displaced water mass equals body mass.
    const float equilibriumY = waves.WaterLevel + radius - 2.0f * radius * (mass /
        (config.BuoyancyDensity * volume));
    const auto result = WaterBuoyancy::Evaluate(
        { 0.0f, equilibriumY, 0.0f }, Vector3::Zero(), volume, mass, config, waves);
    EXPECT_TRUE(result.IsSubmerged);
    EXPECT_NEAR(result.SubmersionRatio, 0.5f, 1e-4f);
    EXPECT_NEAR(result.Force.Y, mass * gravity, 0.1f);

    // Fully submerged body with positive upward velocity is damped.
    const auto damped = WaterBuoyancy::Evaluate(
        { 0.0f, -10.0f, 0.0f }, { 0.0f, 2.0f, 0.0f }, volume, mass, config, waves);
    const auto still = WaterBuoyancy::Evaluate(
        { 0.0f, -10.0f, 0.0f }, Vector3::Zero(), volume, mass, config, waves);
    EXPECT_LT(damped.Force.Y, still.Force.Y);
}

TEST(Stage12WaterTests, BuoyancyImpulseAppliesOnlyWhenSubmerged)
{
    WaterConfig config;
    WaterWaveParams waves;
    const auto above = WaterBuoyancy::Evaluate(
        { 0.0f, 10.0f, 0.0f }, Vector3::Zero(), 1.0f, 10.0f, config, waves);
    EXPECT_FALSE(above.IsSubmerged);

    int applyCount = 0;
    Vector3 applied{};
    WaterBuoyancy::Apply(7u, above, 0.016f,
        [&](uint32_t, const Vector3& impulse)
        {
            ++applyCount;
            applied = impulse;
        });
    EXPECT_EQ(applyCount, 0);

    const auto below = WaterBuoyancy::Evaluate(
        { 0.0f, -1.0f, 0.0f }, Vector3::Zero(), 1.0f, 10.0f, config, waves);
    WaterBuoyancy::Apply(7u, below, 0.016f,
        [&](uint32_t id, const Vector3& impulse)
        {
            EXPECT_EQ(id, 7u);
            ++applyCount;
            applied = impulse;
        });
    EXPECT_EQ(applyCount, 1);
    EXPECT_GT(applied.Y, 0.0f);
}

TEST(Stage12WaterTests, CellActivationOwnershipAndDeactivation)
{
    BasinTerrain terrain;
    WaterSystem system;
    WaterConfig config;
    config.CellSize = 32.0f;
    system.Initialize(&terrain, config);
    ASSERT_TRUE(system.IsInitialized());

    system.ActivateCell(101u, 3, 4);
    system.ActivateCell(102u, 4, 4);
    system.ActivateCell(101u, 3, 4); // duplicate is ignored
    EXPECT_EQ(system.GetCellCount(), 2u);
    EXPECT_TRUE(system.HasCell(101u));
    EXPECT_FALSE(system.HasCell(999u));

    const WaterCell* cell = system.FindCell(102u);
    ASSERT_NE(cell, nullptr);
    EXPECT_EQ(cell->CellX, 4);
    EXPECT_EQ(cell->CellZ, 4);
    EXPECT_FLOAT_EQ(cell->Origin.X, 128.0f);
    EXPECT_FLOAT_EQ(cell->Origin.Y, 128.0f);

    const auto ids = system.GetCellIds();
    EXPECT_EQ(ids.size(), 2u);
    system.DeactivateCell(101u);
    EXPECT_FALSE(system.HasCell(101u));
    EXPECT_EQ(system.GetCellCount(), 1u);
    system.Shutdown();
    EXPECT_FALSE(system.IsInitialized());
}

TEST(Stage12WaterTests, WaterMeshClipsDryTerrainAndTracksStats)
{
    BasinTerrain terrain;
    WaterSystem system;
    WaterConfig config;
    config.CellSize = 64.0f;
    config.CellSegments = 8u;
    system.Initialize(&terrain, config);
    system.ActivateCell(1u, 2, 2); // covers x,z in [128,192], partially dry
    system.Update({ 128.0f, 10.0f, 128.0f }, 0.0f);

    const auto& mesh = system.GetMesh();
    ASSERT_FALSE(mesh.IsEmpty());
    EXPECT_EQ(mesh.Vertices.size(), 81u);
    EXPECT_LT(mesh.Indices.size(), 8u * 8u * 6u); // dry triangles clipped
    EXPECT_GT(system.GetStats().WaterCellCount, 0u);
    EXPECT_EQ(system.GetStats().ActiveCellCount, 1u);
    EXPECT_EQ(system.GetStats().TriangleCount, mesh.Indices.size() / 3u);
    EXPECT_GT(system.GetStats().ShoreVertexCount, 0u);
    EXPECT_GT(system.GetStats().MaxDepth, 3.0f);
    for (uint32_t index : mesh.Indices)
    {
        EXPECT_LT(index, mesh.Vertices.size());
    }
}

TEST(Stage12WaterTests, WaterMeshDistanceCullingAndCellUnloadReleasesGeometry)
{
    FlatTerrain terrain(-3.0f);
    WaterSystem system;
    WaterConfig config;
    config.CellSize = 32.0f;
    config.CellSegments = 4u;
    config.MaxCullDistance = 48.0f;
    system.Initialize(&terrain, config);
    system.ActivateCell(1u, 0, 0);
    system.ActivateCell(2u, 10, 10);
    system.Update({ 16.0f, 10.0f, 16.0f }, 0.0f);
    EXPECT_EQ(system.GetStats().ActiveCellCount, 1u);

    system.DeactivateCell(1u);
    system.Update({ 16.0f, 10.0f, 16.0f }, 0.0f);
    EXPECT_TRUE(system.GetMesh().IsEmpty());
    EXPECT_EQ(system.GetStats().TriangleCount, 0u);
    EXPECT_EQ(system.GetStats().VertexCount, 0u);
}

TEST(Stage12WaterTests, WaterMeshRebuildsDeterministicallyForSameTime)
{
    BasinTerrain terrain;
    WaterSystem system;
    WaterConfig config;
    config.CellSize = 64.0f;
    config.CellSegments = 6u;
    system.Initialize(&terrain, config);
    system.ActivateCell(1u, 1, 1);
    system.Update({ 96.0f, 10.0f, 96.0f }, 2.5f);
    const auto first = system.GetMesh();

    system.Update({ 96.0f, 10.0f, 96.0f }, 9.5f);
    system.Update({ 96.0f, 10.0f, 96.0f }, 2.5f);
    const auto second = system.GetMesh();
    ASSERT_EQ(first.Vertices.size(), second.Vertices.size());
    ASSERT_EQ(first.Indices, second.Indices);
    for (std::size_t i = 0; i < first.Vertices.size(); ++i)
    {
        EXPECT_FLOAT_EQ(first.Vertices[i].Position.Y, second.Vertices[i].Position.Y);
        EXPECT_FLOAT_EQ(first.Vertices[i].Foam, second.Vertices[i].Foam);
    }
}

TEST(Stage12WaterTests, BuoyancyFollowsAnimatedWaveSurface)
{
    FlatTerrain terrain(-5.0f);
    WaterSystem system;
    WaterConfig config;
    system.Initialize(&terrain, config);
    const float volume = 1.0f;
    const float mass = config.BuoyancyDensity * volume * 0.6f;
    const Vector3 body{ 12.0f, -0.1f, 8.0f };
    const auto a = system.ComputeBuoyancy(body, Vector3::Zero(), volume, mass);
    const auto b = system.ComputeBuoyancy(body, Vector3::Zero(), volume, mass);
    EXPECT_FLOAT_EQ(a.WaterSurfaceHeight, b.WaterSurfaceHeight);
    EXPECT_NEAR(a.WaterSurfaceHeight,
        system.GetWaveParams().WaterLevel + a.Displacement.Y, 1e-5f);
}

} // namespace
