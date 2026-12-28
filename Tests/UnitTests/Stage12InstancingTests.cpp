#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Instancing/InstanceBatchBuilder.h"
#include "Renderer/Instancing/InstanceTypes.h"
#include "Renderer/Optimization/MemoryBudgetManager.h"

namespace
{

using Aether::Math::Matrix4x4;
using Aether::Math::Vector4;
using Aether::Renderer::IndirectDrawCommand;
using Aether::Renderer::InstanceBatch;
using Aether::Renderer::InstanceBatchBuilder;
using Aether::Renderer::InstanceBatchBuildResult;
using Aether::Renderer::InstanceBatchLimits;
using Aether::Renderer::InstanceBufferData;
using Aether::Renderer::InstanceCullContext;
using Aether::Renderer::InstanceCullingConfig;
using Aether::Renderer::InstanceSource;
using Aether::Renderer::InstanceType;
using Aether::Renderer::MemoryBudgetManager;
using Aether::Renderer::MemoryOptimizationConfig;
using Aether::Renderer::Mesh;

Mesh g_meshA;
Mesh g_meshB;

InstanceSource MakeSource(const Mesh* mesh, InstanceType type,
    float x, float z, float radius = 0.5f, bool castShadow = true)
{
    InstanceSource source;
    source.Geometry = mesh;
    source.Type = type;
    source.Model = Matrix4x4::Translation(x, 0.0f, z);
    source.NormalMatrix = Matrix4x4::Identity();
    source.Bounds = { x, 0.0f, z, radius };
    source.CastShadow = castShadow;
    return source;
}

TEST(Stage12InstancingTests, InstanceBufferLayoutMatchesGpuCullingContract)
{
    EXPECT_EQ(sizeof(InstanceBufferData), 176u);
    EXPECT_EQ(sizeof(IndirectDrawCommand), 20u);
    EXPECT_EQ(offsetof(InstanceBufferData, World), 0u);
    EXPECT_EQ(offsetof(InstanceBufferData, NormalMatrix), 64u);
    EXPECT_EQ(offsetof(InstanceBufferData, BaseColor), 128u);
    EXPECT_EQ(offsetof(InstanceBufferData, Bounds), 144u);
    EXPECT_EQ(offsetof(InstanceBufferData, GroupIndex), 160u);
    EXPECT_EQ(offsetof(InstanceBufferData, IndexCount), 164u);
    EXPECT_EQ(offsetof(InstanceBufferData, FirstIndex), 168u);
    EXPECT_EQ(offsetof(InstanceBufferData, VertexCount), 172u);
}

TEST(Stage12InstancingTests, BatchGroupsByMeshMaterialAndType)
{
    std::vector<InstanceSource> sources = {
        MakeSource(&g_meshA, InstanceType::StaticMesh, 0.0f, 0.0f),
        MakeSource(&g_meshA, InstanceType::StaticMesh, 2.0f, 0.0f),
        MakeSource(&g_meshA, InstanceType::Vegetation, 4.0f, 0.0f),
        MakeSource(&g_meshB, InstanceType::StaticMesh, 6.0f, 0.0f),
    };
    const auto result = InstanceBatchBuilder::Build(sources);
    ASSERT_EQ(result.Batches.size(), 3u);
    EXPECT_EQ(result.Instances.size(), 4u);
    EXPECT_EQ(result.DroppedCount, 0u);
    EXPECT_EQ(result.Batches[0].Key.Geometry, &g_meshA);
    EXPECT_EQ(result.Batches[0].Key.Type, InstanceType::StaticMesh);
    EXPECT_EQ(result.Batches[0].Count, 2u);
    EXPECT_EQ(result.Batches[1].Key.Type, InstanceType::Vegetation);
    EXPECT_EQ(result.Batches[1].Count, 1u);
    EXPECT_EQ(result.Batches[2].Key.Geometry, &g_meshB);
    EXPECT_EQ(result.Batches[2].Count, 1u);
    EXPECT_GT(result.CpuBytes, 0u);
}

TEST(Stage12InstancingTests, BatchesAreContiguousAndGroupIndexIsAssigned)
{
    std::vector<InstanceSource> sources;
    for (int i = 0; i < 6; ++i)
    {
        sources.push_back(MakeSource(i % 2 == 0 ? &g_meshA : &g_meshB,
            InstanceType::StaticMesh, static_cast<float>(i), 0.0f));
    }
    const auto result = InstanceBatchBuilder::Build(sources);
    ASSERT_EQ(result.Batches.size(), 2u);
    EXPECT_EQ(result.Batches[0].Offset, 0u);
    EXPECT_EQ(result.Batches[0].Count, 3u);
    EXPECT_EQ(result.Batches[1].Offset, 3u);
    EXPECT_EQ(result.Batches[1].Count, 3u);

    const auto data = InstanceBatchBuilder::BuildInstanceData(result);
    ASSERT_EQ(data.size(), 6u);
    std::vector<float> xs;
    for (uint32_t i = 0; i < 6u; ++i)
    {
        EXPECT_EQ(data[i].GroupIndex, i < 3u ? 0u : 1u);
        EXPECT_EQ(data[i].FirstIndex, 0u);
        xs.push_back(data[i].Bounds.X);
    }
    std::sort(xs.begin(), xs.end());
    for (uint32_t i = 0; i < 6u; ++i)
    {
        EXPECT_FLOAT_EQ(xs[i], static_cast<float>(i));
    }
}

TEST(Stage12InstancingTests, PerTypeCullingDistanceAndScreenSizeAreApplied)
{
    InstanceCullingConfig config;
    config.RuleFor(InstanceType::Vegetation).MaxDistance = 10.0f;
    config.RuleFor(InstanceType::Vegetation).ScreenSizeThreshold = 1.5f;
    config.RuleFor(InstanceType::StaticMesh).MaxDistance = 100.0f;

    std::vector<InstanceSource> sources = {
        MakeSource(&g_meshA, InstanceType::Vegetation, 2.0f, 0.0f, 0.5f),
        MakeSource(&g_meshA, InstanceType::Vegetation, 25.0f, 0.0f, 0.5f),
        MakeSource(&g_meshA, InstanceType::StaticMesh, 25.0f, 0.0f, 0.5f),
    };
    InstanceCullContext context;
    context.EnableDistanceCulling = true;
    context.CameraPosition = { 0.0f, 0.0f, 0.0f, 1.0f };
    const auto result = InstanceBatchBuilder::Build(sources, config, {}, context);
    ASSERT_EQ(result.Batches.size(), 2u);
    EXPECT_EQ(result.Batches[0].Key.Type, InstanceType::Vegetation);
    EXPECT_EQ(result.Batches[0].Count, 1u);
    EXPECT_EQ(result.Batches[1].Key.Type, InstanceType::StaticMesh);
    EXPECT_EQ(result.Batches[1].Count, 1u);
    EXPECT_EQ(result.Instances.size(), 2u); // near vegetation + static mesh
    EXPECT_EQ(result.DroppedCount, 1u);

    // Screen-size threshold from the active rule drops small distant instances.
    const Matrix4x4 identity = Matrix4x4::Identity();
    context.ViewProjection = &identity;
    const auto screenResult = InstanceBatchBuilder::Build(sources, config, {}, context);
    EXPECT_EQ(screenResult.Instances.size(), 1u);
    EXPECT_EQ(screenResult.Batches[0].Key.Type, InstanceType::StaticMesh);
    EXPECT_EQ(screenResult.DroppedCount, 2u);
}

TEST(Stage12InstancingTests, PerTypeShadowRuleAndEnabledFlagAreApplied)
{
    InstanceCullingConfig config;
    config.RuleFor(InstanceType::Water).CastShadow = false;
    config.RuleFor(InstanceType::Road).Enabled = false;

    std::vector<InstanceSource> sources = {
        MakeSource(&g_meshA, InstanceType::Water, 0.0f, 0.0f),
        MakeSource(&g_meshA, InstanceType::StaticMesh, 1.0f, 0.0f, 0.5f, false),
        MakeSource(&g_meshA, InstanceType::StaticMesh, 2.0f, 0.0f, 0.5f, true),
        MakeSource(&g_meshA, InstanceType::Road, 3.0f, 0.0f),
    };
    InstanceCullContext context;
    context.ShadowPass = true;
    const auto result = InstanceBatchBuilder::Build(sources, config, {}, context);
    ASSERT_EQ(result.Batches.size(), 1u);
    EXPECT_EQ(result.Instances.size(), 1u);
    EXPECT_FLOAT_EQ(result.Instances[0].Bounds.X, 2.0f);
    EXPECT_EQ(result.DroppedCount, 3u);

    const auto colorPass = InstanceBatchBuilder::Build(sources, config);
    EXPECT_EQ(colorPass.Instances.size(), 3u); // road disabled, others kept
}

TEST(Stage12InstancingTests, BatchLimitsAndDeterministicOrdering)
{
    std::vector<InstanceSource> sources;
    for (int i = 0; i < 12; ++i)
    {
        sources.push_back(MakeSource(&g_meshA, InstanceType::StaticMesh,
            static_cast<float>(i), 0.0f));
        sources.push_back(MakeSource(&g_meshB, InstanceType::StaticMesh,
            static_cast<float>(i), 1.0f));
    }
    InstanceBatchLimits limits;
    limits.MaxGroups = 1u;
    limits.MaxInstancesPerGroup = 5u;
    const auto first = InstanceBatchBuilder::Build(sources, {}, limits);
    const auto second = InstanceBatchBuilder::Build(sources, {}, limits);
    ASSERT_EQ(first.Batches.size(), 1u);
    EXPECT_EQ(first.Batches[0].Count, 5u);
    EXPECT_EQ(first.Instances.size(), 5u);
    EXPECT_EQ(first.DroppedCount, 19u);
    EXPECT_EQ(first.CpuBytes, second.CpuBytes);
    EXPECT_EQ(first.Instances[0].Bounds.X, second.Instances[0].Bounds.X);
}

TEST(Stage12InstancingTests, IndirectCommandsGenerateFromVisibleCounts)
{
    std::vector<InstanceBatch> batches(3);
    batches[0].IndexCount = 36u;
    batches[1].IndexCount = 12u;
    batches[2].IndexCount = 2880u;
    const auto commands = InstanceBatchBuilder::GenerateIndirectCommands(
        batches, { 7u, 0u, 300u }, 256u);
    ASSERT_EQ(commands.size(), 3u);
    EXPECT_EQ(commands[0].IndexCountPerInstance, 36u);
    EXPECT_EQ(commands[0].InstanceCount, 7u);
    EXPECT_EQ(commands[1].InstanceCount, 0u);
    EXPECT_EQ(commands[2].IndexCountPerInstance, 2880u);
    EXPECT_EQ(commands[2].InstanceCount, 256u); // clamped per-group cap
}

TEST(Stage12InstancingTests, GlobalOverrideAppliesToAllTypes)
{
    InstanceCullingConfig config;
    InstanceCullContext context;
    context.EnableDistanceCulling = true;
    context.MaxDistance = 12.0f;
    std::vector<InstanceSource> sources = {
        MakeSource(&g_meshA, InstanceType::StaticMesh, 5.0f, 0.0f, 0.5f),
        MakeSource(&g_meshB, InstanceType::Vegetation, 20.0f, 0.0f, 0.5f),
    };
    const auto result = InstanceBatchBuilder::Build(sources, config, {}, context);
    EXPECT_EQ(result.Instances.size(), 1u);
    EXPECT_EQ(result.DroppedCount, 1u);
}

TEST(Stage12InstancingTests, Stress100kBatchBuildAndMemoryEstimate)
{
    constexpr uint32_t kTotal = 100000u;
    constexpr uint32_t kGroups = 2u;
    constexpr uint32_t kPerGroup = kTotal / kGroups;
    std::vector<InstanceSource> sources;
    sources.reserve(kTotal);
    for (uint32_t i = 0; i < kTotal; ++i)
    {
        const uint32_t group = i % kGroups;
        const Mesh* mesh = group % 2u == 0u ? &g_meshA : &g_meshB;
        sources.push_back(MakeSource(mesh, InstanceType::Vegetation,
            static_cast<float>(i % 200u), static_cast<float>(i / 200u)));
    }
    InstanceBatchLimits limits;
    limits.MaxGroups = kGroups;
    limits.MaxInstancesPerGroup = kPerGroup;
    const auto result = InstanceBatchBuilder::Build(sources, {}, limits);
    EXPECT_EQ(result.Batches.size(), kGroups);
    EXPECT_EQ(result.Instances.size(), kTotal);
    EXPECT_EQ(result.DroppedCount, 0u);

    const uint64_t gpuBytes = static_cast<uint64_t>(kTotal) * sizeof(InstanceBufferData);
    EXPECT_LE(gpuBytes, 18ull * 1024ull * 1024ull); // ~16.8 MB within budget
    EXPECT_LE(result.CpuBytes, 20ull * 1024ull * 1024ull);
}

TEST(Stage12InstancingTests, MemoryBudgetManagerTracksInstancingAllocations)
{
    MemoryBudgetManager budget;
    const uint64_t instanceBytes = 100000ull * sizeof(InstanceBufferData);
    const uint64_t indirectBytes = 64ull * 256ull * sizeof(IndirectDrawCommand);
    ASSERT_TRUE(budget.Register("Instancing.InstanceBuffer", instanceBytes));
    ASSERT_TRUE(budget.Register("Instancing.IndirectArgs", indirectBytes));
    budget.Evaluate({});
    const auto stats = budget.GetStats();
    EXPECT_EQ(stats.TrackedBytes, instanceBytes + indirectBytes);
    EXPECT_EQ(stats.AllocationCount, 2u);

    MemoryOptimizationConfig config;
    config.BudgetBytes = 32ull * 1024ull * 1024ull;
    budget.Evaluate(config);
    EXPECT_EQ(budget.GetDegradeLevel(), 0u); // ~17.3 MB < 90% of 32 MB
    EXPECT_TRUE(budget.Unregister("Instancing.InstanceBuffer"));
    budget.Evaluate(config);
    EXPECT_EQ(budget.GetStats().TrackedBytes, indirectBytes);
}

} // namespace
