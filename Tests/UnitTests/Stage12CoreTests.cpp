#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Core/Config/Config.h"
#include "Core/Events/EventBus.h"
#include "Core/FileSystem/FileSystem.h"
#include "Core/Memory/MemoryAccountant.h"
#include "Core/Threading/TaskGraph.h"
#include "Core/Time/TimeSystem.h"
#include "Resource/Asset/AssetManager.h"

namespace
{

using namespace Aether;

struct CoreTestEvent
{
    int Value = 0;
};

struct OtherTestEvent
{
    std::string Name;
};

} // namespace

TEST(TaskGraphTests, DependenciesRunBeforeDependent)
{
    Threading::TaskGraph graph(2);
    std::vector<int> order;
    std::mutex mutex;

    const auto a = graph.Submit([&]()
    {
        std::lock_guard<std::mutex> lock(mutex);
        order.push_back(1);
    });
    const auto b = graph.Submit([&]()
    {
        std::lock_guard<std::mutex> lock(mutex);
        order.push_back(2);
    }, {a});
    const auto c = graph.Submit([&]()
    {
        std::lock_guard<std::mutex> lock(mutex);
        order.push_back(3);
    }, {a, b});

    graph.Wait(c);
    EXPECT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 3);
    EXPECT_EQ(graph.GetState(c), Threading::TaskState::Completed);
    EXPECT_EQ(graph.GetCompletedTaskCount(), 3u);
}

TEST(TaskGraphTests, CancelCascadesToDependents)
{
    Threading::TaskGraph graph(2);
    std::atomic<int> downstreamRuns{0};

    const auto gate = graph.Submit([]() {});
    const auto child = graph.Submit([&]() { ++downstreamRuns; }, {gate});
    const auto grandChild = graph.Submit([&]() { ++downstreamRuns; }, {child});

    EXPECT_TRUE(graph.Cancel(gate));
    graph.WaitAll();

    EXPECT_EQ(graph.GetState(gate), Threading::TaskState::Cancelled);
    EXPECT_EQ(graph.GetState(child), Threading::TaskState::Cancelled);
    EXPECT_EQ(graph.GetState(grandChild), Threading::TaskState::Cancelled);
    EXPECT_EQ(downstreamRuns.load(), 0);
    EXPECT_EQ(graph.GetActiveTaskCount(), 0u);
}

TEST(TaskGraphTests, CancelTokenSkipsSubmissionWork)
{
    Threading::TaskGraph graph(2);
    auto flag = std::make_shared<std::atomic_bool>(false);
    Threading::CancelToken token(flag);
    std::atomic<int> runs{0};

    const auto id = graph.Submit([&]() { ++runs; }, {}, token);
    token.Cancel();
    graph.WaitAll();

    EXPECT_EQ(graph.GetState(id), Threading::TaskState::Cancelled);
    EXPECT_EQ(runs.load(), 0);
}

TEST(TaskGraphTests, FrameSyncPointPrunesCompletedTasks)
{
    Threading::TaskGraph graph(2);
    graph.BeginFrame(7);
    std::atomic<int> total{0};
    for (int i = 0; i < 32; ++i)
    {
        graph.Submit([&]() { ++total; });
    }
    graph.WaitForFrameTasks();

    EXPECT_EQ(graph.GetFrameNumber(), 7u);
    EXPECT_EQ(total.load(), 32);
    EXPECT_EQ(graph.GetPendingTaskCount(), 0u);
    EXPECT_EQ(graph.GetActiveTaskCount(), 0u);
    EXPECT_TRUE(graph.IsDone(Threading::kInvalidTaskId));
}

TEST(TaskGraphTests, TenThousandConcurrentTasksHaveNoDataRace)
{
    Threading::TaskGraph graph(4);
    constexpr int kTaskCount = 10000;
    std::atomic<uint64_t> counter{0};

    std::vector<Threading::TaskId> ids;
    ids.reserve(kTaskCount);
    for (int i = 0; i < kTaskCount; ++i)
    {
        ids.push_back(graph.Submit([&]()
        {
            counter.fetch_add(1, std::memory_order_relaxed);
        }));
    }
    graph.WaitAll();
    graph.PruneCompleted();

    EXPECT_EQ(counter.load(), static_cast<uint64_t>(kTaskCount));
    EXPECT_EQ(graph.GetCompletedTaskCount(), static_cast<uint64_t>(kTaskCount));
    EXPECT_EQ(graph.GetActiveTaskCount(), 0u);
    EXPECT_TRUE(graph.IsDone(ids.back()));
}

TEST(EventBusTests, TypedPublishUnsubscribeAndDeferredDispatch)
{
    Events::EventBus bus;
    int sum = 0;
    int otherCount = 0;

    const auto first = bus.Subscribe<CoreTestEvent>([&](const CoreTestEvent& e) { sum += e.Value; });
    const auto second = bus.Subscribe<CoreTestEvent>([&](const CoreTestEvent& e) { sum += e.Value * 10; });
    const auto third = bus.Subscribe<OtherTestEvent>([&](const OtherTestEvent&) { ++otherCount; });

    EXPECT_EQ(bus.GetSubscriptionCount(), 3u);
    bus.Publish(CoreTestEvent{3});
    EXPECT_EQ(sum, 33);

    bus.Enqueue(CoreTestEvent{2});
    bus.Enqueue(OtherTestEvent{"queued"});
    EXPECT_EQ(bus.GetQueuedCount(), 2u);
    EXPECT_EQ(bus.Dispatch(), 2u);
    EXPECT_EQ(bus.GetQueuedCount(), 0u);
    EXPECT_EQ(sum, 55);
    EXPECT_EQ(otherCount, 1);

    EXPECT_TRUE(bus.Unsubscribe(second));
    bus.Publish(CoreTestEvent{1});
    EXPECT_EQ(sum, 56);
    EXPECT_TRUE(bus.Unsubscribe(first));
    EXPECT_TRUE(bus.Unsubscribe(third));
    EXPECT_EQ(bus.GetSubscriptionCount(), 0u);
}

TEST(TimeSystemTests, FixedStepTimeScaleAndManualAdvance)
{
    Time::TimeSystem clock;
    clock.SetFixedDelta(0.016f);
    clock.SetTimeScale(2.0f);
    clock.Update();
    EXPECT_EQ(clock.GetFrameCount(), 0u); // first Update establishes origin
    clock.Update();
    EXPECT_NEAR(clock.GetDeltaTime(), 0.032f, 1e-5f);
    EXPECT_NEAR(clock.GetElapsedTime(), 0.032f, 1e-5f);
    EXPECT_NEAR(clock.GetSnapshot().Fps, 62.5f, 0.01f);

    clock.AdvanceManual(0.5f);
    EXPECT_NEAR(clock.GetDeltaTime(), 1.0f, 1e-5f);
    EXPECT_NEAR(clock.GetElapsedTime(), 1.032f, 1e-5f);
    EXPECT_EQ(clock.GetFrameCount(), 2u);

    clock.Reset();
    EXPECT_EQ(clock.GetFrameCount(), 0u);
    EXPECT_FLOAT_EQ(clock.GetElapsedTime(), 0.0f);
}

TEST(FileSystemTests, ReadWriteEnumerateAndDirectoryWatch)
{
    using namespace Aether::FileSystem;
    const std::filesystem::path root =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage12CoreFileSystemTest";
    EnsureDirectory(root);
    const auto file = root / "asset.cfg";

    Aether::FileSystem::FileSystem watcher;
    std::vector<FileChangeEvent> events;
    const WatchId watch = watcher.WatchDirectory(root,
        [&](const FileChangeEvent& event) { events.push_back(event); });
    ASSERT_NE(watch, kInvalidWatch);
    EXPECT_EQ(watcher.PollWatches(), 0u); // initial snapshot does not emit events

    ASSERT_TRUE(WriteAllBytes(file, {1, 2, 3, 4}));
    EXPECT_EQ(ReadAllBytes(file), (std::vector<uint8_t>{1, 2, 3, 4}));
    EXPECT_EQ(GetFileSize(file), 4u);
    EXPECT_EQ(EnumerateFiles(root).size(), 1u);
    EXPECT_EQ(watcher.PollWatches(), 1u);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events.back().Type, FileEventType::Created);

    std::error_code ec;
    const auto stamp = std::filesystem::last_write_time(file, ec);
    ASSERT_FALSE(ec);
    std::filesystem::last_write_time(file, stamp + std::chrono::seconds(5), ec);
    ASSERT_FALSE(ec);
    EXPECT_EQ(watcher.PollWatches(), 1u);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events.back().Type, FileEventType::Modified);

    std::filesystem::remove(file, ec);
    ASSERT_FALSE(ec);
    EXPECT_EQ(watcher.PollWatches(), 1u);
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events.back().Type, FileEventType::Deleted);

    EXPECT_TRUE(watcher.Unwatch(watch));
    EXPECT_EQ(watcher.GetWatchCount(), 0u);
}

TEST(ConfigTests, SectionedRoundTripAndTypedAccessors)
{
    Config::Config config;
    config.LoadFromText(
        "# engine settings\n"
        "[render]\n"
        "width=1920\n"
        "exposure=1.25\n"
        "raytracing=on\n"
        "title=Aether Engine\n");

    EXPECT_EQ(config.GetInt("render.width", 0), 1920);
    EXPECT_FLOAT_EQ(config.GetFloat("render.exposure", 0.0f), 1.25f);
    EXPECT_TRUE(config.GetBool("render.raytracing", false));
    EXPECT_EQ(config.GetString("render.title"), "Aether Engine");
    EXPECT_EQ(config.GetInt("render.missing", 42), 42);
    EXPECT_FALSE(config.GetBool("render.missing", false));

    config.Set("render.width", "1280");
    EXPECT_EQ(config.GetInt("render.width"), 1280);
    EXPECT_TRUE(config.Has("render.width"));
    EXPECT_TRUE(config.Remove("render.width"));
    EXPECT_FALSE(config.Has("render.width"));

    const std::string text = config.ToText();
    Config::Config restored;
    restored.LoadFromText(text);
    EXPECT_FLOAT_EQ(restored.GetFloat("render.exposure"), 1.25f);
    EXPECT_EQ(restored.GetString("render.title"), "Aether Engine");
}

TEST(MemoryAccountantTests, TracksLivePeakAndCategories)
{
    Memory::MemoryAccountant accountant;
    accountant.Allocate("texture", 100);
    accountant.Allocate("texture", 200);
    accountant.Allocate("mesh", 64);

    EXPECT_EQ(accountant.GetStats().LiveBytes, 364u);
    EXPECT_EQ(accountant.GetStats().PeakBytes, 364u);
    EXPECT_EQ(accountant.GetStats().AllocationCount, 3u);
    EXPECT_EQ(accountant.GetCategoryStats("texture").LiveBytes, 300u);

    accountant.Deallocate("texture", 200);
    EXPECT_EQ(accountant.GetStats().LiveBytes, 164u);
    EXPECT_EQ(accountant.GetStats().PeakBytes, 364u);
    EXPECT_EQ(accountant.GetStats().LiveAllocations, 2u);

    {
        Memory::ScopedMemoryRecord record(accountant, "mesh", 32);
        EXPECT_EQ(accountant.GetCategoryStats("mesh").LiveBytes, 96u);
    }
    EXPECT_EQ(accountant.GetCategoryStats("mesh").LiveBytes, 64u);
    EXPECT_EQ(accountant.GetCategories().size(), 2u);
}

TEST(AssetManagerAsyncTests, LoadAsyncRunsOnSharedTaskGraph)
{
    Resource::AssetManager assets;
    assets.RegisterImporter(Resource::AssetType::Texture,
        [](const std::string& path) -> std::shared_ptr<void>
        {
            return std::make_shared<std::string>(path);
        });

    const uint64_t before = Threading::GlobalTaskGraph().GetCompletedTaskCount();
    auto future = assets.LoadAsync<std::string>(Resource::AssetType::Texture, "textures/test.png");
    auto result = future.get();
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(*result, "textures/test.png");
    EXPECT_GT(Threading::GlobalTaskGraph().GetCompletedTaskCount(), before);
}
