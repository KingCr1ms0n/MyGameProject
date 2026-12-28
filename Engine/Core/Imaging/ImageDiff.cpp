#include "Core/Imaging/ImageDiff.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <sstream>

namespace Aether::Imaging
{

ImageDiffMetrics ComputeImageDiff(
    const uint8_t* a, uint32_t rowStrideA,
    const uint8_t* b, uint32_t rowStrideB,
    uint32_t width, uint32_t height,
    uint32_t pixelStride,
    uint32_t compareChannels,
    uint32_t outlierThreshold)
{
    ImageDiffMetrics result;
    if (!a || !b || width == 0 || height == 0 || compareChannels == 0 ||
        pixelStride < compareChannels ||
        rowStrideA < static_cast<std::size_t>(width - 1) * pixelStride + compareChannels ||
        rowStrideB < static_cast<std::size_t>(width - 1) * pixelStride + compareChannels)
    {
        return result;
    }

    result.TotalPixels = width * height;
    std::array<uint64_t, 256> histogram{};
    uint64_t sumAbs = 0;
    uint64_t sumSquared = 0;
    const uint64_t totalSamples =
        static_cast<uint64_t>(result.TotalPixels) * compareChannels;

    for (uint32_t y = 0; y < height; ++y)
    {
        const uint8_t* rowA = a + static_cast<std::size_t>(y) * rowStrideA;
        const uint8_t* rowB = b + static_cast<std::size_t>(y) * rowStrideB;
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint8_t* pixelA = rowA + static_cast<std::size_t>(x) * pixelStride;
            const uint8_t* pixelB = rowB + static_cast<std::size_t>(x) * pixelStride;
            uint32_t pixelMaxDiff = 0;
            for (uint32_t c = 0; c < compareChannels; ++c)
            {
                const uint32_t diff =
                    static_cast<uint32_t>(std::abs(static_cast<int>(pixelA[c]) -
                                                  static_cast<int>(pixelB[c])));
                ++histogram[diff];
                sumAbs += diff;
                sumSquared += static_cast<uint64_t>(diff) * diff;
                pixelMaxDiff = std::max(pixelMaxDiff, diff);
            }
            if (pixelMaxDiff > 0) ++result.DifferentPixels;
            if (pixelMaxDiff > outlierThreshold) ++result.OutlierPixels;
            result.MaxChannelDiff = std::max(result.MaxChannelDiff, pixelMaxDiff);
        }
    }

    result.MeanAbsoluteError = static_cast<float>(
        static_cast<double>(sumAbs) / static_cast<double>(totalSamples));
    result.RootMeanSquareError = static_cast<float>(std::sqrt(
        static_cast<double>(sumSquared) / static_cast<double>(totalSamples)));
    result.OutlierRatio = static_cast<float>(
        static_cast<double>(result.OutlierPixels) /
        static_cast<double>(result.TotalPixels));

    const auto percentile = [&histogram, totalSamples](double fraction) -> uint32_t
    {
        const uint64_t target = static_cast<uint64_t>(
            std::ceil(fraction * static_cast<double>(totalSamples)));
        uint64_t cumulative = 0;
        for (uint32_t diff = 0; diff < 256; ++diff)
        {
            cumulative += histogram[diff];
            if (cumulative >= target) return diff;
        }
        return 255u;
    };
    result.P95ChannelDiff = percentile(0.95);
    result.P99ChannelDiff = percentile(0.99);
    return result;
}

bool IsWithinTolerance(
    const ImageDiffMetrics& metrics, const ImageDiffTolerance& tolerance)
{
    return metrics.TotalPixels > 0 &&
           metrics.MeanAbsoluteError <= tolerance.MaxMeanAbsoluteError &&
           metrics.P95ChannelDiff <= tolerance.MaxP95ChannelDiff &&
           metrics.OutlierRatio <= tolerance.MaxOutlierRatio;
}

std::string FormatImageDiff(
    const ImageDiffMetrics& metrics, const ImageDiffTolerance& tolerance)
{
    std::ostringstream out;
    out << "MAE=" << metrics.MeanAbsoluteError
        << " RMSE=" << metrics.RootMeanSquareError
        << " P95=" << metrics.P95ChannelDiff
        << " P99=" << metrics.P99ChannelDiff
        << " Max=" << metrics.MaxChannelDiff
        << " outliers=" << metrics.OutlierPixels << "/" << metrics.TotalPixels
        << " (" << (metrics.OutlierRatio * 100.0f) << "%)"
        << " tol[MAE<=" << tolerance.MaxMeanAbsoluteError
        << ",P95<=" << tolerance.MaxP95ChannelDiff
        << ",outlier<=" << (tolerance.MaxOutlierRatio * 100.0f) << "%]";
    return out.str();
}

} // namespace Aether::Imaging
