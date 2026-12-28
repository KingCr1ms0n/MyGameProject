#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Optimization/MemoryBudgetManager.h"
#include "Renderer/Optimization/LargeScaleOptimizer.h"
#include "Renderer/Renderer.h"
#include "Resource/Import/ImageCodec.h"
#include "Resource/Streaming/ResourceStreamer.h"

namespace
{

using namespace Aether;
using namespace Aether::Imaging;

constexpr uint32_t kWidth = 32u;
constexpr uint32_t kHeight = 24u;
constexpr uint32_t kPixelStride = 4u;

std::vector<uint8_t> MakeSolidRgba(uint8_t r, uint8_t g, uint8_t b)
{
    std::vector<uint8_t> data(static_cast<std::size_t>(kWidth) * kHeight * 4, 0);
    for (std::size_t i = 0; i < data.size(); i += 4)
    {
        data[i] = r; data[i + 1] = g; data[i + 2] = b; data[i + 3] = 255;
    }
    return data;
}

} // namespace

TEST(Stage11RenderRegression, IdenticalImagesPassTolerance)
{
    const auto a = MakeSolidRgba(96, 132, 178);
    const auto metrics = ComputeImageDiff(
        a.data(), kWidth * kPixelStride, a.data(), kWidth * kPixelStride,
        kWidth, kHeight);
    EXPECT_EQ(metrics.TotalPixels, kWidth * kHeight);
    EXPECT_FLOAT_EQ(metrics.MeanAbsoluteError, 0.0f);
    EXPECT_FLOAT_EQ(metrics.RootMeanSquareError, 0.0f);
    EXPECT_EQ(metrics.P95ChannelDiff, 0u);
    EXPECT_EQ(metrics.P99ChannelDiff, 0u);
    EXPECT_EQ(metrics.MaxChannelDiff, 0u);
    EXPECT_EQ(metrics.OutlierPixels, 0u);
    EXPECT_EQ(metrics.DifferentPixels, 0u);
    EXPECT_TRUE(IsWithinTolerance(metrics));
    EXPECT_FALSE(FormatImageDiff(metrics).empty());
}

TEST(Stage11RenderRegression, SmallDriverNoisePassesTolerance)
{
    auto a = MakeSolidRgba(96, 132, 178);
    auto b = a;
    // Perturb 2% of pixels by <= 3 levels, resembling driver/FP jitter.
    for (uint32_t i = 0; i < kWidth * kHeight / 50; ++i)
    {
        const std::size_t offset = static_cast<std::size_t>(i) * 19 * 4;
        b[offset] = static_cast<uint8_t>(std::min(255, b[offset] + 3));
        b[offset + 1] = static_cast<uint8_t>(std::max(0, b[offset + 1] - 2));
    }
    const auto metrics = ComputeImageDiff(
        a.data(), kWidth * kPixelStride, b.data(), kWidth * kPixelStride,
        kWidth, kHeight);
    EXPECT_LT(metrics.MeanAbsoluteError, 0.2f);
    EXPECT_EQ(metrics.P95ChannelDiff, 0u);
    EXPECT_EQ(metrics.OutlierPixels, 0u);
    EXPECT_TRUE(IsWithinTolerance(metrics));
}

TEST(Stage11RenderRegression, GlobalShiftIsRejected)
{
    const auto a = MakeSolidRgba(96, 132, 178);
    const auto b = MakeSolidRgba(156, 192, 238);
    const auto metrics = ComputeImageDiff(
        a.data(), kWidth * kPixelStride, b.data(), kWidth * kPixelStride,
        kWidth, kHeight);
    EXPECT_NEAR(metrics.MeanAbsoluteError, 60.0f, 0.01f);
    EXPECT_EQ(metrics.P95ChannelDiff, 60u);
    EXPECT_EQ(metrics.MaxChannelDiff, 60u);
    EXPECT_FLOAT_EQ(metrics.OutlierRatio, 1.0f);
    EXPECT_FALSE(IsWithinTolerance(metrics));
}

TEST(Stage11RenderRegression, LocalizedShaftOrShadowRegressionIsRejected)
{
    auto a = MakeSolidRgba(110, 120, 140);
    auto b = a;
    // A 20% rectangular region losing volumetric shafts / PCSS shadow.
    for (uint32_t y = 0; y < kHeight / 2; ++y)
    {
        for (uint32_t x = 0; x < kWidth / 2 + 2; ++x)
        {
            const std::size_t offset =
                (static_cast<std::size_t>(y) * kWidth + x) * 4;
            b[offset] = 170;
            b[offset + 1] = 165;
            b[offset + 2] = 150;
        }
    }
    const auto metrics = ComputeImageDiff(
        a.data(), kWidth * kPixelStride, b.data(), kWidth * kPixelStride,
        kWidth, kHeight);
    EXPECT_NEAR(metrics.OutlierRatio,
        static_cast<float>((kWidth / 2 + 2) * (kHeight / 2)) /
        static_cast<float>(kWidth * kHeight), 0.0001f);
    EXPECT_EQ(metrics.P95ChannelDiff, 60u);
    EXPECT_FALSE(IsWithinTolerance(metrics));
}

TEST(Stage11RenderRegression, CustomRowStrideHandlesPaddedRows)
{
    const uint32_t paddedStride = kWidth * 4 + 32;
    std::vector<uint8_t> a(static_cast<std::size_t>(paddedStride) * kHeight, 7);
    std::vector<uint8_t> b = a;
    constexpr uint32_t changedX = 9;
    constexpr uint32_t changedY = 11;
    b[static_cast<std::size_t>(changedY) * paddedStride + changedX * 4] = 42;
    auto metrics = ComputeImageDiff(
        a.data(), paddedStride, b.data(), paddedStride, kWidth, kHeight, 4, 3, 20u);
    EXPECT_EQ(metrics.DifferentPixels, 1u);
    EXPECT_EQ(metrics.MaxChannelDiff, 35u);
    EXPECT_EQ(metrics.OutlierPixels, 1u);
    EXPECT_TRUE(IsWithinTolerance(metrics)); // 1 / 768 = 0.13% < 0.5%

    metrics = ComputeImageDiff(
        a.data(), paddedStride, b.data(), paddedStride, kWidth, kHeight, 4, 3, 40u);
    EXPECT_EQ(metrics.OutlierPixels, 0u);
}

TEST(Stage11RenderRegression, PngRoundTripPreservesRgbaPixels)
{
    const auto path = std::filesystem::path(AETHER_TEST_TEMP_DIR) /
                      "Stage11GoldenPngRoundtrip.png";
    std::vector<uint8_t> image(static_cast<std::size_t>(kWidth) * kHeight * 4);
    for (uint32_t y = 0; y < kHeight; ++y)
    {
        for (uint32_t x = 0; x < kWidth; ++x)
        {
            const std::size_t offset =
                (static_cast<std::size_t>(y) * kWidth + x) * 4;
            image[offset] = static_cast<uint8_t>(x * 7);
            image[offset + 1] = static_cast<uint8_t>(y * 9);
            image[offset + 2] = static_cast<uint8_t>((x + y) * 3);
            image[offset + 3] = 255;
        }
    }
    ASSERT_TRUE(Resource::SavePngRGBA8(path, kWidth, kHeight, image.data()));
    const Resource::Rgba8Image loaded = Resource::LoadPngRGBA8(path);
    ASSERT_TRUE(loaded.Valid());
    EXPECT_EQ(loaded.Width, kWidth);
    EXPECT_EQ(loaded.Height, kHeight);
    EXPECT_EQ(loaded.Pixels, image);

    const Resource::Rgba8Image missing =
        Resource::LoadPngRGBA8(std::filesystem::path(AETHER_TEST_TEMP_DIR) / "NoSuchBaseline.png");
    EXPECT_FALSE(missing.Valid());
}

TEST(Stage11RenderRegression, LargeScaleLodSelectionByDistance)
{
    using namespace Aether::Renderer;
    Mesh lod0, lod1, lod2;
    LargeScaleOptimizer optimizer;
    optimizer.RegisterLodChain(&lod0, &lod1, &lod2);

    Camera camera;
    camera.Position = { 0.0f, 0.0f, 0.0f };
    camera.LookAt({ 0.0f, 0.0f, -1.0f });
    camera.SetAspect(4.0f / 3.0f);

    LargeScaleConfig config;
    config.Enabled = true;
    config.LodDistance0 = 12.0f;
    config.LodDistance1 = 26.0f;
    config.MaxDistance = 120.0f;

    std::vector<RenderItem> input;
    for (float z : { -5.0f, -18.0f, -40.0f })
    {
        RenderItem item;
        item.Mesh = &lod0;
        item.Model = Math::Matrix4x4::Translation(0.0f, 0.0f, z);
        input.push_back(item);
    }
    std::vector<RenderItem> output;
    std::vector<uint32_t> indices;
    optimizer.Optimize(camera, input, config, output, indices);
    ASSERT_EQ(output.size(), 3u);
    // Batching groups by mesh pointer, whose relative order is build-config
    // dependent; verify each original item received its distance-based LOD.
    std::vector<uint32_t> sortedIndices = indices;
    std::sort(sortedIndices.begin(), sortedIndices.end());
    EXPECT_EQ(sortedIndices, (std::vector<uint32_t>{ 0, 1, 2 }));
    for (std::size_t i = 0; i < output.size(); ++i)
    {
        const Mesh* expected = indices[i] == 0u ? &lod0
            : (indices[i] == 1u ? &lod1 : &lod2);
        EXPECT_EQ(output[i].Mesh, expected);
    }

    config.LodEnabled = false;
    optimizer.Optimize(camera, input, config, output, indices);
    ASSERT_EQ(output.size(), 3u);
    for (const auto& item : output)
    {
        EXPECT_EQ(item.Mesh, &lod0);
    }
}

TEST(Stage11RenderRegression, LargeScaleDistanceAndScreenSizeCulling)
{
    using namespace Aether::Renderer;
    Mesh lod0, lod1, lod2;
    LargeScaleOptimizer optimizer;
    optimizer.RegisterLodChain(&lod0, &lod1, &lod2);

    Camera camera;
    camera.Position = { 0.0f, 0.0f, 0.0f };
    camera.LookAt({ 0.0f, 0.0f, -1.0f });
    camera.SetAspect(4.0f / 3.0f);

    LargeScaleConfig config;
    config.Enabled = true;
    config.LodDistance0 = 12.0f;
    config.LodDistance1 = 26.0f;
    config.MaxDistance = 40.0f;

    std::vector<RenderItem> input;
    for (float z : { -8.0f, -30.0f, -80.0f })
    {
        RenderItem item;
        item.Mesh = &lod0;
        item.Model = Math::Matrix4x4::Translation(0.0f, 0.0f, z);
        input.push_back(item);
    }
    std::vector<RenderItem> output;
    std::vector<uint32_t> indices;
    optimizer.Optimize(camera, input, config, output, indices);
    ASSERT_EQ(output.size(), 2u);
    EXPECT_EQ(indices[0], 0u);
    EXPECT_EQ(indices[1], 1u);

    config.ScreenSizeThreshold = 0.3f;
    optimizer.Optimize(camera, input, config, output, indices);
    ASSERT_EQ(output.size(), 1u);
    EXPECT_EQ(indices[0], 0u);
}

TEST(Stage11RenderRegression, LargeScaleBatchSortingAndStats)
{
    using namespace Aether::Renderer;
    Mesh meshA, meshB;
    LargeScaleOptimizer optimizer;
    Camera camera;
    camera.Position = { 0.0f, 0.0f, 0.0f };
    camera.LookAt({ 0.0f, 0.0f, -1.0f });
    camera.SetAspect(4.0f / 3.0f);

    LargeScaleConfig config;
    config.Enabled = true;
    config.BatchByMesh = true;

    std::vector<RenderItem> input;
    for (int i = 0; i < 4; ++i)
    {
        RenderItem item;
        item.Mesh = (i % 2 == 0) ? &meshA : &meshB;
        item.Model = Math::Matrix4x4::Translation(
            static_cast<float>(i) * 2.0f - 3.0f, 0.0f, -8.0f);
        input.push_back(item);
    }
    std::vector<RenderItem> output;
    std::vector<uint32_t> indices;
    LargeScaleStats stats;
    optimizer.Optimize(camera, input, config, output, indices, stats);
    ASSERT_EQ(output.size(), 4u);
    EXPECT_EQ(stats.InputCount, 4u);
    EXPECT_EQ(stats.VisibleCount, 4u);
    // Verify contiguous mesh groups without assuming pointer ordering.
    EXPECT_EQ(output[0].Mesh, output[1].Mesh);
    EXPECT_EQ(output[2].Mesh, output[3].Mesh);
    EXPECT_NE(output[0].Mesh, output[2].Mesh);
    std::vector<uint32_t> groupAIndices = { indices[0], indices[1] };
    std::vector<uint32_t> groupBIndices = { indices[2], indices[3] };
    std::sort(groupAIndices.begin(), groupAIndices.end());
    std::sort(groupBIndices.begin(), groupBIndices.end());
    if (output[0].Mesh == &meshA)
    {
        EXPECT_EQ(groupAIndices, (std::vector<uint32_t>{ 0, 2 }));
        EXPECT_EQ(groupBIndices, (std::vector<uint32_t>{ 1, 3 }));
    }
    else
    {
        EXPECT_EQ(groupAIndices, (std::vector<uint32_t>{ 1, 3 }));
        EXPECT_EQ(groupBIndices, (std::vector<uint32_t>{ 0, 2 }));
    }
}

void PumpStreamingFrames(Aether::Resource::ResourceStreamer& streamer,
    const Aether::Math::Vector3& camera,
    const Aether::Resource::StreamingConfig& config,
    uint32_t frames)
{
    for (uint32_t i = 0; i < frames; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        streamer.Update(camera, config);
    }
}

TEST(Stage11RenderRegression, StreamingPriorityBudgetAndEviction)
{
    using namespace Aether::Resource;
    ResourceStreamer streamer;
    constexpr uint64_t kEntryBytes = 1024u;
    int32_t committed = 0;
    int32_t released = 0;
    for (uint32_t i = 0; i < 4; ++i)
    {
        StreamingResourceDesc desc;
        desc.Id = "res_" + std::to_string(i);
        desc.SizeBytes = kEntryBytes;
        desc.WorldPosition = { 0.0f, 0.0f, -static_cast<float>(i) * 10.0f };
        desc.Prepare = []() -> std::shared_ptr<void>
        {
            return std::make_shared<uint32_t>(0x1234u);
        };
        desc.Commit = [&committed](const std::shared_ptr<void>& payload)
        {
            if (payload && *static_cast<const uint32_t*>(payload.get()) == 0x1234u)
            {
                ++committed;
                return true;
            }
            return false;
        };
        desc.Release = [&released]() { ++released; };
        ASSERT_TRUE(streamer.Register(desc));
    }

    StreamingConfig config;
    config.Enabled = true;
    config.BudgetBytes = kEntryBytes * 4u;
    config.MaxLoadsPerFrame = 4;
    config.MaxEvictionsPerFrame = 4;
    config.LoadDistance = 100.0f;
    config.UnloadDistance = 120.0f;
    config.CooldownFrames = 0;

    const Math::Vector3 camera{ 0.0f, 0.0f, 0.0f };
    PumpStreamingFrames(streamer, camera, config, 2u);
    EXPECT_EQ(committed, 4);
    EXPECT_EQ(streamer.GetStats().ResidentCount, 4u);

    config.BudgetBytes = kEntryBytes * 2u;
    PumpStreamingFrames(streamer, camera, config, 1u);
    EXPECT_EQ(streamer.GetStats().ResidentCount, 2u);
    EXPECT_EQ(streamer.GetStats().ResidentBytes, kEntryBytes * 2u);
    EXPECT_EQ(released, 2);
    const auto resident = streamer.GetResidentIds();
    ASSERT_EQ(resident.size(), 2u);
    EXPECT_EQ(resident[0], "res_0");
    EXPECT_EQ(resident[1], "res_1");

    config.Enabled = false;
    streamer.Update(camera, config);
    EXPECT_EQ(streamer.GetStats().ResidentCount, 0u);
    EXPECT_EQ(released, 4);
    EXPECT_EQ(streamer.GetState("res_0"), StreamingResourceState::Unloaded);
}

TEST(Stage11RenderRegression, StreamingLoadDistanceAndFrameThrottle)
{
    using namespace Aether::Resource;
    ResourceStreamer streamer;
    auto registerEntry = [&streamer](const std::string& id, float z)
    {
        StreamingResourceDesc desc;
        desc.Id = id;
        desc.SizeBytes = 64u;
        desc.WorldPosition = { 0.0f, 0.0f, z };
        desc.Prepare = []() -> std::shared_ptr<void>
        {
            return std::make_shared<uint32_t>(7u);
        };
        desc.Commit = [](const std::shared_ptr<void>&) { return true; };
        desc.Release = []() {};
        EXPECT_TRUE(streamer.Register(desc));
    };
    registerEntry("near", -5.0f);
    registerEntry("mid", -20.0f);
    registerEntry("far", -200.0f);

    StreamingConfig config;
    config.Enabled = true;
    config.BudgetBytes = 1024u;
    config.MaxLoadsPerFrame = 1;
    config.LoadDistance = 50.0f;
    config.CooldownFrames = 0;

    const Math::Vector3 camera{ 0.0f, 0.0f, 0.0f };
    PumpStreamingFrames(streamer, camera, config, 1u); // start near
    EXPECT_EQ(streamer.GetStats().LoadsThisFrame, 1u);
    EXPECT_EQ(streamer.GetState("far"), StreamingResourceState::Unloaded);
    PumpStreamingFrames(streamer, camera, config, 1u); // commit near, start mid
    EXPECT_EQ(streamer.GetState("near"), StreamingResourceState::Resident);
    EXPECT_EQ(streamer.GetState("far"), StreamingResourceState::Unloaded);
    PumpStreamingFrames(streamer, camera, config, 1u); // commit mid
    EXPECT_EQ(streamer.GetStats().ResidentCount, 2u);
    EXPECT_EQ(streamer.GetState("far"), StreamingResourceState::Unloaded);
}

TEST(Stage11RenderRegression, MemoryBudgetDegradeLevels)
{
    using namespace Aether::Renderer;
    MemoryBudgetManager budget;
    ASSERT_TRUE(budget.Register("Shadows", 64u * 1024u * 1024u));
    ASSERT_TRUE(budget.Register("Targets", 32u * 1024u * 1024u));
    EXPECT_TRUE(budget.Unregister("Targets"));

    MemoryOptimizationConfig config;
    config.Enabled = true;
    config.BudgetBytes = 128u * 1024u * 1024u;
    config.ExternalPressureBytes = 0;
    budget.Evaluate(config);
    EXPECT_EQ(budget.GetStats().TrackedBytes, 64u * 1024u * 1024u);
    EXPECT_EQ(budget.GetStats().AllocationCount, 1u);
    EXPECT_EQ(budget.GetDegradeLevel(), 0u);

    config.ExternalPressureBytes = 60u * 1024u * 1024u; // 124/128 = 0.969
    budget.Evaluate(config);
    EXPECT_EQ(budget.GetDegradeLevel(), 1u);

    config.ExternalPressureBytes = 80u * 1024u * 1024u; // 144/128 > 1.0
    budget.Evaluate(config);
    EXPECT_EQ(budget.GetDegradeLevel(), 2u);

    config.EnableDegrade = false;
    budget.Evaluate(config);
    EXPECT_EQ(budget.GetDegradeLevel(), 0u);

    config.EnableDegrade = true;
    config.Enabled = false;
    budget.Evaluate(config);
    EXPECT_EQ(budget.GetDegradeLevel(), 0u);

    budget.Clear();
    EXPECT_EQ(budget.GetStats().TrackedBytes, 0u);
    EXPECT_EQ(budget.GetStats().AllocationCount, 0u);
}
