#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Resource/Import/ImageCodec.h"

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
