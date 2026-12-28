#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

#include "Core/Profiling/PerformanceStats.h"
#include "Editor/UI/EditorState.h"

namespace
{

TEST(Stage11Performance, EmptySnapshotAndGlobalInstance)
{
    Aether::Profiling::PerformanceStats stats;
    const auto snap = stats.GetSnapshot();
    EXPECT_EQ(snap.FrameNumber, 0u);
    EXPECT_FLOAT_EQ(snap.CpuFrameTimeMs, 0.0f);
    EXPECT_FLOAT_EQ(snap.GpuFrameTimeMs, 0.0f);
    EXPECT_FLOAT_EQ(snap.CpuAvgMs, 0.0f);
    EXPECT_FLOAT_EQ(snap.CpuP95Ms, 0.0f);
    EXPECT_FLOAT_EQ(snap.Fps, 0.0f);
    EXPECT_EQ(snap.DrawCalls, 0u);
    EXPECT_EQ(snap.Triangles, 0u);
    EXPECT_TRUE(stats.CpuHistory().empty());
    EXPECT_TRUE(stats.GpuHistory().empty());
    EXPECT_EQ(&Aether::Profiling::GlobalPerformanceStats(),
              &Aether::Profiling::GlobalPerformanceStats());
}

TEST(Stage11Performance, RollingFrameTimingAndPercentiles)
{
    Aether::Profiling::PerformanceStats stats;
    for (int i = 0; i < 20; ++i)
    {
        stats.RecordFrame(
            static_cast<float>(i + 1), 2.0f, 7u, 1000u + static_cast<uint64_t>(i), 16.0f);
    }
    const auto snap = stats.GetSnapshot();
    EXPECT_EQ(snap.FrameNumber, 20u);
    EXPECT_FLOAT_EQ(snap.CpuFrameTimeMs, 20.0f);
    EXPECT_FLOAT_EQ(snap.GpuFrameTimeMs, 2.0f);
    EXPECT_NEAR(snap.CpuAvgMs, 10.5f, 1e-4f);
    EXPECT_FLOAT_EQ(snap.CpuP95Ms, 19.0f);
    EXPECT_NEAR(snap.GpuAvgMs, 2.0f, 1e-4f);
    EXPECT_FLOAT_EQ(snap.GpuP95Ms, 2.0f);
    EXPECT_NEAR(snap.Fps, 62.5f, 1e-4f);
    EXPECT_EQ(snap.DrawCalls, 7u);
    EXPECT_EQ(snap.Triangles, 1019u);

    const auto cpu = stats.CpuHistory();
    const auto gpu = stats.GpuHistory();
    ASSERT_EQ(cpu.size(), 20u);
    ASSERT_EQ(gpu.size(), 20u);
    EXPECT_FLOAT_EQ(cpu.front(), 1.0f);
    EXPECT_FLOAT_EQ(cpu.back(), 20.0f);
    EXPECT_FLOAT_EQ(gpu.front(), 2.0f);
}

TEST(Stage11Performance, HistoryWindowAndReset)
{
    Aether::Profiling::PerformanceStats stats;
    for (int i = 0; i < static_cast<int>(Aether::Profiling::PerformanceStats::kHistorySize) + 10;
         ++i)
    {
        stats.RecordFrame(static_cast<float>(i), 1.0f, 1u, 3u, 10.0f);
    }
    EXPECT_EQ(stats.CpuHistory().size(), Aether::Profiling::PerformanceStats::kHistorySize);
    EXPECT_FLOAT_EQ(stats.CpuHistory().front(), 10.0f);
    EXPECT_FLOAT_EQ(stats.CpuHistory().back(), 129.0f);

    stats.SetGpuMemoryBytes(1024ULL * 1024ULL, 8ULL * 1024ULL * 1024ULL * 1024ULL);
    stats.RecordResourceLoad(3.5f);
    stats.RecordResourceLoad(6.5f);
    stats.RecordShaderCompilation(12.0f);
    stats.RecordShaderCompilation(8.0f);

    auto snap = stats.GetSnapshot();
    EXPECT_EQ(snap.GpuMemoryBytes, 1024ULL * 1024ULL);
    EXPECT_EQ(snap.ResourceLoadCount, 2u);
    EXPECT_FLOAT_EQ(snap.ResourceLoadTotalMs, 10.0f);
    EXPECT_FLOAT_EQ(snap.ResourceLoadLastMs, 6.5f);
    EXPECT_EQ(snap.ShaderCompileCount, 2u);
    EXPECT_FLOAT_EQ(snap.ShaderCompileTotalMs, 20.0f);
    EXPECT_FLOAT_EQ(snap.ShaderCompileLastMs, 8.0f);

    stats.Reset();
    snap = stats.GetSnapshot();
    EXPECT_EQ(snap.FrameNumber, 0u);
    EXPECT_EQ(snap.DrawCalls, 0u);
    EXPECT_EQ(snap.ResourceLoadCount, 0u);
    EXPECT_EQ(snap.ShaderCompileCount, 0u);
    EXPECT_TRUE(stats.CpuHistory().empty());
}

TEST(Stage11Performance, BeginEndFrameCapturesCpuTime)
{
    Aether::Profiling::PerformanceStats stats;
    stats.BeginFrame();
    volatile double accumulator = 0.0;
    for (int i = 0; i < 100000; ++i)
    {
        accumulator += std::sqrt(static_cast<double>(i));
    }
    EXPECT_GT(accumulator, 0.0);
    stats.EndFrame();
    const auto snap = stats.GetSnapshot();
    EXPECT_EQ(snap.FrameNumber, 1u);
    EXPECT_GT(snap.CpuFrameTimeMs, 0.0f);
    EXPECT_FLOAT_EQ(snap.CpuAvgMs, snap.CpuFrameTimeMs);
}

TEST(Stage11Performance, EditorPerformancePanelIsOptIn)
{
    Aether::Editor::EditorState state;
    EXPECT_FALSE(state.ShowPerformance);
    state.ShowPerformance = true;
    EXPECT_TRUE(state.ShowPerformance);
}

} // namespace
