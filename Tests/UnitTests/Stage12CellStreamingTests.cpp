#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "Game/GameConfig.h"
#include "Resource/Streaming/ResourceStreamer.h"
#include "World/WorldPartition.h"
#include "World/WorldStreamingController.h"

namespace
{

using Aether::Resource::ResourceStreamer;
using Aether::Resource::StreamingConfig;
using Aether::Resource::StreamingResourceState;
using Aether::World::CellAssetProvider;
using Aether::World::CellId;
namespace CellLayer = Aether::World::CellLayer;
using Aether::World::CellStreamingAsset;
using Aether::World::WorldPartition;
using Aether::World::WorldSpace;
using Aether::World::WorldStreamingController;

struct AssetCounters
{
    std::atomic<int> PrepareCount{ 0 };
    std::atomic<int> CommitCount{ 0 };
    std::atomic<int> ReleaseCount{ 0 };
};

CellStreamingAsset MakeAsset(const std::string& id,
    uint64_t sizeBytes, const Aether::Math::Vector3& position,
    const std::shared_ptr<AssetCounters>& counters)
{
    CellStreamingAsset asset;
    asset.Id = id;
    asset.DebugName = id;
    asset.SizeBytes = sizeBytes;
    asset.WorldPosition = position;
    asset.Prepare = [counters]() -> std::shared_ptr<void>
    {
        counters->PrepareCount.fetch_add(1, std::memory_order_relaxed);
        return std::make_shared<uint32_t>(0xDEADBEEFu);
    };
    asset.Commit = [counters](const std::shared_ptr<void>& payload) -> bool
    {
        if (!payload || *static_cast<const uint32_t*>(payload.get()) != 0xDEADBEEFu)
        {
            return false;
        }
        counters->CommitCount.fetch_add(1, std::memory_order_relaxed);
        return true;
    };
    asset.Release = [counters]()
    {
        counters->ReleaseCount.fetch_add(1, std::memory_order_relaxed);
    };
    return asset;
}

StreamingConfig MakeConfig(bool enabled = true)
{
    StreamingConfig config;
    config.Enabled = enabled;
    config.BudgetBytes = 1024ull * 1024ull;
    config.MaxLoadsPerFrame = 4;
    config.MaxEvictionsPerFrame = 4;
    config.LoadDistance = 160.0f;
    config.UnloadDistance = 240.0f;
    config.CooldownFrames = 1;
    return config;
}

void SpinUntilResident(WorldStreamingController& controller,
    const StreamingConfig& config, std::size_t expected, int maxFrames = 100)
{
    for (int frame = 0; frame < maxFrames; ++frame)
    {
        controller.Update({ 0.0f, 0.0f, 0.0f }, config);
        if (controller.GetStats().ResidentCount >= expected)
        {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

TEST(Stage12CellStreamingTests, CellActivationRegistersAndLoadsAssets)
{
    WorldPartition partition(WorldSpace(64.0f));
    ResourceStreamer streamer;
    WorldStreamingController controller(partition, streamer);
    controller.SetAutoPartitionUpdate(false);
    auto counters = std::make_shared<AssetCounters>();
    const CellId cell = partition.GetSpace().ToCellId({ 0, 0 });

    controller.SetAssetProvider([&](CellId id)
    {
        EXPECT_EQ(id, cell);
        return std::vector<CellStreamingAsset>{
            MakeAsset("albedo", 4096, partition.GetSpace().CellCenter({ 0, 0 }), counters),
            MakeAsset("normal", 4096, partition.GetSpace().CellCenter({ 0, 0 }), counters)
        };
    });

    ASSERT_TRUE(partition.ActivateCell(cell));
    partition.GetLifecycle().Dispatch();
    EXPECT_EQ(controller.GetPendingEventCount(), 1u);
    EXPECT_EQ(controller.GetManagedCellCount(), 0u);

    const StreamingConfig config = MakeConfig();
    SpinUntilResident(controller, config, 2u);
    EXPECT_EQ(controller.GetPendingEventCount(), 0u);
    EXPECT_EQ(controller.GetManagedCellCount(), 1u);
    EXPECT_EQ(streamer.GetStats().TotalCount, 2u);
    EXPECT_EQ(streamer.GetStats().ResidentCount, 2u);
    EXPECT_GT(streamer.GetStats().TotalPrepareMilliseconds, 0.0);
    EXPECT_EQ(counters->PrepareCount.load(), 2);
    EXPECT_EQ(counters->CommitCount.load(), 2);
    EXPECT_EQ(streamer.GetState("Cell:" + std::to_string(cell.Value()) + ":albedo"),
        StreamingResourceState::Resident);
}

TEST(Stage12CellStreamingTests, CellDeactivationUnregistersAndReleasesAssets)
{
    WorldPartition partition(WorldSpace(64.0f));
    ResourceStreamer streamer;
    WorldStreamingController controller(partition, streamer);
    controller.SetAutoPartitionUpdate(false);
    auto counters = std::make_shared<AssetCounters>();
    const CellId cell = partition.GetSpace().ToCellId({ 0, 0 });
    controller.SetAssetProvider([&](CellId)
    {
        return std::vector<CellStreamingAsset>{
            MakeAsset("terrain", 4096, partition.GetSpace().CellCenter({ 0, 0 }), counters)
        };
    });

    const StreamingConfig config = MakeConfig();
    ASSERT_TRUE(partition.ActivateCell(cell));
    partition.GetLifecycle().Dispatch();
    SpinUntilResident(controller, config, 1u);
    EXPECT_EQ(counters->CommitCount.load(), 1);

    ASSERT_TRUE(partition.DeactivateCell(cell));
    partition.GetLifecycle().Dispatch();
    controller.Update({ 0.0f, 0.0f, 0.0f }, config);
    EXPECT_EQ(controller.GetManagedCellCount(), 0u);
    EXPECT_EQ(streamer.GetStats().TotalCount, 0u);
    EXPECT_EQ(streamer.GetStats().ResidentCount, 0u);
    EXPECT_EQ(counters->ReleaseCount.load(), 1);
}

TEST(Stage12CellStreamingTests, BudgetPressureDegradesAndEvicts)
{
    WorldPartition partition(WorldSpace(64.0f));
    ResourceStreamer streamer;
    WorldStreamingController controller(partition, streamer);
    controller.SetAutoPartitionUpdate(false);
    auto counters = std::make_shared<AssetCounters>();
    const std::vector<CellId> cells = {
        partition.GetSpace().ToCellId({ 0, 0 }),
        partition.GetSpace().ToCellId({ 1, 0 }),
        partition.GetSpace().ToCellId({ 0, 1 }),
        partition.GetSpace().ToCellId({ 1, 1 })
    };
    controller.SetAssetProvider([&](CellId id)
    {
        return std::vector<CellStreamingAsset>{
            MakeAsset("tile", 40000, partition.GetSpace().CellCenter(
                WorldSpace::FromCellId(id)), counters)
        };
    });

    StreamingConfig config = MakeConfig();
    config.BudgetBytes = 160000; // fits all four tiles
    config.MaxLoadsPerFrame = 4;
    config.MaxEvictionsPerFrame = 2;
    config.LoadDistance = 200.0f;
    for (CellId id : cells)
    {
        ASSERT_TRUE(partition.ActivateCell(id));
    }
    partition.GetLifecycle().Dispatch();
    SpinUntilResident(controller, config, 4u);
    EXPECT_EQ(streamer.GetStats().ResidentCount, 4u);

    // Budget drop forces eviction of low-priority resident tiles.
    config.BudgetBytes = 80000;
    for (int frame = 0; frame < 20; ++frame)
    {
        controller.Update({ 0.0f, 0.0f, 0.0f }, config);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_GT(controller.GetDegradeLevel(), 0u);
    EXPECT_LE(streamer.GetStats().ResidentBytes, config.BudgetBytes);
    EXPECT_GT(counters->ReleaseCount.load(), 0);
}

TEST(Stage12CellStreamingTests, FrameThrottleAndCooldownAreHonored)
{
    WorldPartition partition(WorldSpace(64.0f));
    ResourceStreamer streamer;
    WorldStreamingController controller(partition, streamer);
    controller.SetAutoPartitionUpdate(false);
    auto counters = std::make_shared<AssetCounters>();
    controller.SetAssetProvider([&](CellId id)
    {
        std::vector<CellStreamingAsset> assets;
        for (int i = 0; i < 4; ++i)
        {
            assets.push_back(MakeAsset("a" + std::to_string(i), 1024,
                partition.GetSpace().CellCenter(WorldSpace::FromCellId(id)), counters));
        }
        return assets;
    });

    ASSERT_TRUE(partition.ActivateCell(partition.GetSpace().ToCellId({ 0, 0 })));
    partition.GetLifecycle().Dispatch();
    StreamingConfig config = MakeConfig();
    config.MaxLoadsPerFrame = 1;
    config.CooldownFrames = 3;
    controller.Update({ 0.0f, 0.0f, 0.0f }, config);
    EXPECT_EQ(streamer.GetStats().LoadsThisFrame, 1u);
    for (int frame = 0; frame < 10; ++frame)
    {
        controller.Update({ 0.0f, 0.0f, 0.0f }, config);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(streamer.GetStats().ResidentCount, 4u);

    config.Enabled = false;
    controller.Update({ 0.0f, 0.0f, 0.0f }, config);
    EXPECT_EQ(streamer.GetStats().ResidentCount, 0u);
    EXPECT_EQ(counters->ReleaseCount.load(), 4);

    config.Enabled = true;
    controller.Update({ 0.0f, 0.0f, 0.0f }, config);
    EXPECT_EQ(streamer.GetStats().LoadsThisFrame, 0u); // cooldown blocks immediate reload
}

TEST(Stage12CellStreamingTests, LayerChangedRebuildsCellRegistrations)
{
    WorldPartition partition(WorldSpace(64.0f));
    ResourceStreamer streamer;
    WorldStreamingController controller(partition, streamer);
    controller.SetAutoPartitionUpdate(false);
    auto counters = std::make_shared<AssetCounters>();
    const CellId cell = partition.GetSpace().ToCellId({ 0, 0 });
    bool includeWater = false;
    controller.SetAssetProvider([&](CellId)
    {
        std::vector<CellStreamingAsset> assets = {
            MakeAsset("terrain", 1024,
                partition.GetSpace().CellCenter({ 0, 0 }), counters)
        };
        if (includeWater)
        {
            assets.push_back(MakeAsset("water", 1024,
                partition.GetSpace().CellCenter({ 0, 0 }), counters));
        }
        return assets;
    });

    ASSERT_TRUE(partition.ActivateCell(cell, CellLayer::Terrain));
    partition.GetLifecycle().Dispatch();
    const StreamingConfig config = MakeConfig();
    SpinUntilResident(controller, config, 1u);
    EXPECT_EQ(streamer.GetStats().TotalCount, 1u);

    includeWater = true;
    ASSERT_TRUE(partition.SetCellLayers(cell, CellLayer::Terrain | CellLayer::Water));
    partition.GetLifecycle().Dispatch();
    SpinUntilResident(controller, config, 2u);
    EXPECT_EQ(streamer.GetStats().TotalCount, 2u);
    EXPECT_EQ(counters->ReleaseCount.load(), 1);
}

TEST(Stage12CellStreamingTests, DisabledAndPartitionUpdateControls)
{
    WorldPartition partition(WorldSpace(64.0f));
    ResourceStreamer streamer;
    WorldStreamingController controller(partition, streamer);
    controller.SetAutoPartitionUpdate(true);
    auto counters = std::make_shared<AssetCounters>();
    controller.SetAssetProvider([&](CellId id)
    {
        return std::vector<CellStreamingAsset>{
            MakeAsset("prop", 1024, partition.GetSpace().CellCenter(
                WorldSpace::FromCellId(id)), counters)
        };
    });

    StreamingConfig config = MakeConfig(false);
    controller.Update({ 0.0f, 0.0f, 0.0f }, config);
    EXPECT_EQ(partition.GetActiveCellCount(), 0u);

    config.Enabled = true;
    SpinUntilResident(controller, config, 1u);
    EXPECT_GT(partition.GetActiveCellCount(), 0u);

    controller.SetAutoPartitionUpdate(false);
    config.Enabled = false;
    controller.Update({ 10000.0f, 0.0f, 0.0f }, config);
    EXPECT_EQ(streamer.GetStats().ResidentCount, 0u);
    EXPECT_GT(partition.GetActiveCellCount(), 0u); // no automatic cell churn
}

TEST(Stage12CellStreamingTests, GameConfigStreamingFieldsRoundTrip)
{
    Aether::Game::GameConfig config;
    EXPECT_FALSE(config.Render.ResourceStreamingEnabled);
    EXPECT_FLOAT_EQ(config.Render.StreamingLoadDistance, 160.0f);
    EXPECT_FLOAT_EQ(config.Render.StreamingUnloadDistance, 240.0f);
    EXPECT_EQ(config.Render.StreamingMaxEvictionsPerFrame, 2u);
    EXPECT_EQ(config.Render.StreamingCooldownFrames, 4u);

    const Aether::Scene::Serialization::JsonValue json = config.ToJson();
    Aether::Game::GameConfig parsed;
    parsed.Load(json);
    EXPECT_FLOAT_EQ(parsed.Render.StreamingLoadDistance, 160.0f);
    EXPECT_FLOAT_EQ(parsed.Render.StreamingUnloadDistance, 240.0f);
    EXPECT_EQ(parsed.Render.StreamingMaxEvictionsPerFrame, 2u);
    EXPECT_EQ(parsed.Render.StreamingCooldownFrames, 4u);
}

} // namespace
