#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Profiling/PerformanceBudget.h"

namespace
{

using namespace Aether;
using namespace Aether::Profiling;

constexpr uint64_t kMiB = 1024ull * 1024ull;

void RecordFrames(
    PerformanceBudget& budget,
    int count,
    float cpuMs,
    float gpuMs,
    float wallMs,
    uint64_t memoryBytes = 0ull,
    uint32_t drawCalls = 0u,
    uint64_t triangles = 0ull)
{
    for (int i = 0; i < count; ++i)
    {
        BudgetFrameSample sample;
        sample.CpuFrameMs = cpuMs;
        sample.GpuFrameMs = gpuMs;
        sample.WallFrameMs = wallMs;
        sample.GpuMemoryBytes = memoryBytes;
        sample.DrawCalls = drawCalls;
        sample.Triangles = triangles;
        budget.RecordFrame(sample);
    }
}

TEST(Stage12PerformanceBudget, EmptyReportPassesAndPercentileEdgeCases)
{
    PerformanceBudget budget;
    const BudgetReport empty = budget.Evaluate();
    EXPECT_EQ(empty.FrameCount, 0u);
    EXPECT_TRUE(empty.Passed());
    EXPECT_FLOAT_EQ(empty.CpuP95Ms, 0.0f);
    EXPECT_FLOAT_EQ(ComputePercentile({}, 0.95f), 0.0f);
    EXPECT_NEAR(ComputePercentile({ 10.0f, 20.0f, 30.0f }, 0.95f), 30.0f, 1e-5f);
    EXPECT_NEAR(ComputePercentile({ 10.0f, 20.0f, 30.0f }, 0.50f), 20.0f, 1e-5f);
    EXPECT_NEAR(ComputeLinearSlopePerHour({}, 1.0f), 0.0f, 1e-5f);
}

TEST(Stage12PerformanceBudget, CpuGpuAndWallP95ThresholdAssertions)
{
    PerformanceBudgetLimits limits;
    limits.MaxCpuFrameP95Ms = 20.0f;
    limits.MaxGpuFrameP95Ms = 12.0f;
    limits.MaxWallFrameP95Ms = 22.0f;
    PerformanceBudget budget(limits);

    // 95 frames at 15/8/16 ms, 5 frames at 40/20/45 ms -> P95 is the
    // 95th ordered value: exactly 15/8/16 ms, well within budget.
    RecordFrames(budget, 95, 15.0f, 8.0f, 16.0f);
    RecordFrames(budget, 5, 40.0f, 20.0f, 45.0f);
    BudgetReport report = budget.Evaluate();
    EXPECT_EQ(report.FrameCount, 100u);
    EXPECT_FLOAT_EQ(report.CpuP95Ms, 15.0f);
    EXPECT_FLOAT_EQ(report.GpuP95Ms, 8.0f);
    EXPECT_FLOAT_EQ(report.WallP95Ms, 16.0f);
    EXPECT_LE(report.CpuP95Ms, limits.MaxCpuFrameP95Ms);
    EXPECT_LE(report.GpuP95Ms, limits.MaxGpuFrameP95Ms);
    EXPECT_LE(report.WallP95Ms, limits.MaxWallFrameP95Ms);
    EXPECT_TRUE(report.Passed());

    // Six additional slow frames push P95 above every frame-time budget.
    RecordFrames(budget, 6, 40.0f, 20.0f, 45.0f);
    report = budget.Evaluate();
    EXPECT_GT(report.CpuP95Ms, limits.MaxCpuFrameP95Ms);
    EXPECT_GT(report.GpuP95Ms, limits.MaxGpuFrameP95Ms);
    EXPECT_GT(report.WallP95Ms, limits.MaxWallFrameP95Ms);
    EXPECT_EQ(report.Violations.size(), 3u);
}

TEST(Stage12PerformanceBudget, HitchRatioThresholdAssertion)
{
    PerformanceBudgetLimits limits;
    limits.MaxHitchFrameMs = 100.0f;
    limits.MaxHitchRatio = 0.01f;
    PerformanceBudget budget(limits);

    RecordFrames(budget, 995, 8.0f, 6.0f, 16.0f);
    RecordFrames(budget, 5, 8.0f, 6.0f, 120.0f);
    BudgetReport report = budget.Evaluate();
    EXPECT_EQ(report.HitchFrameCount, 5u);
    EXPECT_LE(report.HitchRatio, limits.MaxHitchRatio);
    EXPECT_TRUE(report.Passed());

    RecordFrames(budget, 15, 8.0f, 6.0f, 120.0f);
    report = budget.Evaluate();
    EXPECT_EQ(report.HitchFrameCount, 20u);
    EXPECT_GT(report.HitchRatio, limits.MaxHitchRatio);
    ASSERT_FALSE(report.Violations.empty());
    EXPECT_EQ(report.Violations.front().Metric, BudgetMetric::HitchRatio);
}

TEST(Stage12PerformanceBudget, DrawCallAndTriangleThresholdAssertions)
{
    PerformanceBudgetLimits limits;
    limits.MaxDrawCalls = 100u;
    limits.MaxTriangles = 1000ull;
    PerformanceBudget budget(limits);

    RecordFrames(budget, 10, 5.0f, 4.0f, 10.0f, 64ull * kMiB, 96u, 900ull);
    BudgetReport report = budget.Evaluate();
    EXPECT_EQ(report.DrawCallsMax, 96u);
    EXPECT_EQ(report.TrianglesMax, 900ull);
    EXPECT_TRUE(report.Passed());

    RecordFrames(budget, 1, 5.0f, 4.0f, 10.0f, 64ull * kMiB, 101u, 1001ull);
    report = budget.Evaluate();
    ASSERT_EQ(report.Violations.size(), 2u);
    EXPECT_EQ(report.Violations[0].Metric, BudgetMetric::DrawCalls);
    EXPECT_EQ(report.Violations[1].Metric, BudgetMetric::Triangles);
}

TEST(Stage12PerformanceBudget, GpuMemoryHighWaterAndMonotonicGrowthDetection)
{
    PerformanceBudgetLimits limits;
    limits.MaxGpuMemoryBytes = 512ull * kMiB;
    limits.MaxGpuMemoryGrowthBytesPerHour = 32.0f * 1024.0f * 1024.0f;
    PerformanceBudget budget(limits);

    // Stable working set: 128 MiB +/- 1 MiB oscillation -> no leak signal.
    for (int i = 0; i < 600; ++i)
    {
        const uint64_t bytes = 128ull * kMiB + ((i % 20) < 10 ? 0ull : kMiB);
        BudgetFrameSample sample;
        sample.CpuFrameMs = 3.0f;
        sample.GpuFrameMs = 2.0f;
        sample.WallFrameMs = 16.0f;
        sample.GpuMemoryBytes = bytes;
        budget.RecordFrame(sample);
    }
    BudgetReport report = budget.Evaluate();
    EXPECT_LE(report.GpuMemoryMax, limits.MaxGpuMemoryBytes);
    EXPECT_NEAR(report.GpuMemoryGrowthBytesPerHour, 0.0f, 1.0f * 1024.0f * 1024.0f);
    EXPECT_TRUE(report.Passed());

    // Monotonic +64 KiB/frame leak over 9.6 s -> ~14.4 GiB/hour slope.
    budget.Reset();
    for (int i = 0; i < 600; ++i)
    {
        BudgetFrameSample sample;
        sample.CpuFrameMs = 3.0f;
        sample.GpuFrameMs = 2.0f;
        sample.WallFrameMs = 16.0f;
        sample.GpuMemoryBytes = 64ull * kMiB + static_cast<uint64_t>(i) * 64ull * 1024ull;
        budget.RecordFrame(sample);
    }
    report = budget.Evaluate();
    EXPECT_GT(report.GpuMemoryNetGrowthBytes, 32ull * kMiB);
    EXPECT_GT(report.GpuMemoryGrowthBytesPerHour, limits.MaxGpuMemoryGrowthBytesPerHour);
    ASSERT_EQ(report.Violations.size(), 1u);
    EXPECT_EQ(report.Violations.front().Metric, BudgetMetric::GpuMemoryGrowth);

    // High-water above absolute VRAM cap must be flagged independently.
    budget.Reset();
    RecordFrames(budget, 4, 3.0f, 2.0f, 16.0f, 600ull * kMiB);
    report = budget.Evaluate();
    ASSERT_FALSE(report.Violations.empty());
    EXPECT_EQ(report.Violations.front().Metric, BudgetMetric::GpuMemoryHighWater);
}

TEST(Stage12PerformanceBudget, FragmentationProxyThresholdAssertion)
{
    PerformanceBudgetLimits limits;
    limits.MaxFragmentationRatio = 0.50f;
    PerformanceBudget budget(limits);

    RecordFrames(budget, 10, 3.0f, 2.0f, 16.0f, 1000ull * kMiB);
    RecordFrames(budget, 10, 3.0f, 2.0f, 16.0f, 600ull * kMiB);
    BudgetReport report = budget.Evaluate();
    EXPECT_NEAR(report.FragmentationRatio, 0.40f, 1e-4f);
    EXPECT_TRUE(report.Passed());

    RecordFrames(budget, 1, 3.0f, 2.0f, 16.0f, 250ull * kMiB);
    report = budget.Evaluate();
    EXPECT_NEAR(report.FragmentationRatio, 0.75f, 1e-4f);
    ASSERT_EQ(report.Violations.size(), 1u);
    EXPECT_EQ(report.Violations.front().Metric, BudgetMetric::Fragmentation);
}

TEST(Stage12PerformanceBudget, ChunkLoadAndStreamingPrepareLatencyAssertions)
{
    PerformanceBudgetLimits limits;
    limits.MaxChunkLoadP95Ms = 25.0f;
    limits.MaxChunkLoadHitchMs = 100.0f;
    limits.MaxStreamingPrepareP95Ms = 50.0f;
    PerformanceBudget budget(limits);

    for (int i = 0; i < 100; ++i)
    {
        BudgetFrameSample sample;
        sample.CpuFrameMs = 4.0f;
        sample.GpuFrameMs = 3.0f;
        sample.WallFrameMs = 16.0f;
        sample.GpuMemoryBytes = 128ull * kMiB;
        if (i < 10)
        {
            sample.ChunkLoads = 1u;
            sample.ChunkLoadMs = 8.0f;
            budget.RecordResourcePrepare(6.0f);
        }
        budget.RecordFrame(sample);
    }
    BudgetReport report = budget.Evaluate();
    EXPECT_EQ(report.ChunkLoadCount, 10u);
    EXPECT_EQ(report.ChunkLoadHitchCount, 0u);
    EXPECT_FLOAT_EQ(report.ChunkLoadP95Ms, 8.0f);
    EXPECT_FLOAT_EQ(report.StreamingPrepareP95Ms, 6.0f);
    EXPECT_TRUE(report.Passed());

    BudgetFrameSample hitch;
    hitch.CpuFrameMs = 120.0f;
    hitch.GpuFrameMs = 3.0f;
    hitch.WallFrameMs = 120.0f;
    hitch.GpuMemoryBytes = 128ull * kMiB;
    hitch.ChunkLoads = 1u;
    hitch.ChunkLoadMs = 130.0f;
    budget.RecordFrame(hitch);
    budget.RecordResourcePrepare(80.0f);

    report = budget.Evaluate();
    EXPECT_EQ(report.ChunkLoadHitchCount, 1u);
    EXPECT_GT(report.ChunkLoadP95Ms, limits.MaxChunkLoadP95Ms);
    EXPECT_GT(report.StreamingPrepareP95Ms, limits.MaxStreamingPrepareP95Ms);
    bool sawChunkLatency = false;
    bool sawPrepareLatency = false;
    for (const BudgetViolation& violation : report.Violations)
    {
        sawChunkLatency |= violation.Metric == BudgetMetric::ChunkLoadLatency;
        sawPrepareLatency |= violation.Metric == BudgetMetric::StreamingPrepareLatency;
    }
    EXPECT_TRUE(sawChunkLatency);
    EXPECT_TRUE(sawPrepareLatency);
}

TEST(Stage12PerformanceBudget, LogSinkCountsWarningsAndErrors)
{
    PerformanceBudgetLimits limits;
    limits.MaxLogErrors = 0u;
    limits.MaxLogWarnings = 0u;
    PerformanceBudget budget(limits);
    budget.InstallLogSink();

    Log::Write(LogLevel::Info, "BudgetTest", "informational");
    Log::Write(LogLevel::Warning, "BudgetTest", "warn one");
    Log::Write(LogLevel::Error, "BudgetTest", "error one");
    Log::Write(LogLevel::Fatal, "BudgetTest", "fatal one");

    BudgetReport report = budget.Evaluate();
    EXPECT_EQ(report.LogWarningCount, 1u);
    EXPECT_EQ(report.LogErrorCount, 2u);
    EXPECT_EQ(report.Violations.size(), 2u);

    budget.UninstallLogSink();
    Log::Write(LogLevel::Warning, "BudgetTest", "not counted after uninstall");
    EXPECT_EQ(budget.Evaluate().LogWarningCount, 1u);
}

TEST(Stage12PerformanceBudget, ResetAndFormatReport)
{
    PerformanceBudget budget;
    RecordFrames(budget, 4, 5.0f, 3.0f, 16.0f, 64ull * kMiB, 12u, 300ull);
    const std::string passText = FormatBudgetReport(budget.Evaluate());
    EXPECT_NE(passText.find("Result: PASS"), std::string::npos);
    EXPECT_NE(passText.find("P95"), std::string::npos);

    budget.Reset();
    const BudgetReport reset = budget.Evaluate();
    EXPECT_EQ(reset.FrameCount, 0u);
    EXPECT_TRUE(reset.Passed());

    PerformanceBudgetLimits strict;
    strict.MaxDrawCalls = 1u;
    budget.SetLimits(strict);
    RecordFrames(budget, 1, 5.0f, 3.0f, 16.0f, 64ull * kMiB, 50u, 300ull);
    const BudgetReport failed = budget.Evaluate();
    EXPECT_FALSE(failed.Passed());
    EXPECT_EQ(std::string(BudgetMetricName(BudgetMetric::DrawCalls)), "MaxDrawCalls");
    EXPECT_NE(FormatBudgetReport(failed).find("Violations (1)"), std::string::npos);
}

} // namespace
