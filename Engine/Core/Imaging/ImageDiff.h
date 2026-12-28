#pragma once

#include <cstdint>
#include <string>

namespace Aether::Imaging
{

// Tolerance-aware comparison metrics for fixed-scene render regression tests.
// GPU vendors, drivers and floating-point evaluation order can produce small
// per-pixel differences; exact byte equality is intentionally not required.
struct ImageDiffMetrics
{
    float MeanAbsoluteError = 0.0f;   // mean per-channel absolute error in [0, 255]
    float RootMeanSquareError = 0.0f; // per-channel RMSE in [0, 255]
    uint32_t P95ChannelDiff = 0;      // 95th percentile of per-channel abs diffs
    uint32_t P99ChannelDiff = 0;      // 99th percentile of per-channel abs diffs
    uint32_t MaxChannelDiff = 0;      // worst single-channel abs diff
    float OutlierRatio = 0.0f;        // fraction of pixels exceeding OutlierThreshold
    uint32_t OutlierPixels = 0;
    uint32_t DifferentPixels = 0;
    uint32_t TotalPixels = 0;
};

struct ImageDiffTolerance
{
    // Allows small per-pixel drift from GPU vendors, driver revisions and
    // floating-point evaluation order while rejecting real rendering regressions.
    float MaxMeanAbsoluteError = 1.0f;
    uint32_t MaxP95ChannelDiff = 6u;
    float MaxOutlierRatio = 0.005f;
    uint32_t OutlierThreshold = 20u;
};

// Compares compareChannels leading bytes of each pixel (typically RGB of an
// RGBA8 image). rowStrideA/B are the byte distance between consecutive rows;
// pixelStride is the byte distance between adjacent pixels within a row.
ImageDiffMetrics ComputeImageDiff(
    const uint8_t* a, uint32_t rowStrideA,
    const uint8_t* b, uint32_t rowStrideB,
    uint32_t width, uint32_t height,
    uint32_t pixelStride = 4u,
    uint32_t compareChannels = 3u,
    uint32_t outlierThreshold = 20u);

bool IsWithinTolerance(
    const ImageDiffMetrics& metrics, const ImageDiffTolerance& tolerance = {});

std::string FormatImageDiff(
    const ImageDiffMetrics& metrics, const ImageDiffTolerance& tolerance = {});

} // namespace Aether::Imaging
