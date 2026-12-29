#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "Core/Logging/Log.h"

namespace Aether::Profiling
{

// OW-023: explicit, testable performance budgets for frame time, memory,
// geometry throughput, chunk streaming hitches and log hygiene.
//
// All limits are in CPU/GPU milliseconds or bytes; the defaults target a
// 30 FPS floor on a mid-range D3D12 adapter. Tools and tests may tighten or
// relax individual limits while keeping every violation explicit.
struct PerformanceBudgetLimits
{
    float MaxCpuFrameP95Ms = 33.33f;
    float MaxGpuFrameP95Ms = 33.33f;
    float MaxWallFrameP95Ms = 33.33f;
    float MaxHitchFrameMs = 100.0f;
    float MaxHitchRatio = 0.01f;
    uint32_t MaxDrawCalls = 4000u;
    uint64_t MaxTriangles = 5000000ull;
    uint64_t MaxGpuMemoryBytes = 1536ull * 1024ull * 1024ull;
    // Least-squares VRAM growth slope over the run, normalized to one hour.
    float MaxGpuMemoryGrowthBytesPerHour = 64.0f * 1024.0f * 1024.0f;
    // Allocator fragmentation proxy: (high-water - current) / high-water.
    // 1.0 disables the check (e.g. tests that intentionally release all
    // allocations); long-running soaks typically tighten this to 0.50.
    float MaxFragmentationRatio = 1.0f;
    float MaxChunkLoadP95Ms = 25.0f;
    float MaxChunkLoadHitchMs = 100.0f;
    float MaxStreamingPrepareP95Ms = 50.0f;
    uint32_t MaxLogErrors = 0u;
    uint32_t MaxLogWarnings = 0u;
};

struct BudgetFrameSample
{
    float CpuFrameMs = 0.0f;
    float GpuFrameMs = 0.0f;
    // Wall-clock interval between frames; when <= 0, max(Cpu, Gpu) is used.
    float WallFrameMs = 0.0f;
    uint32_t DrawCalls = 0u;
    uint64_t Triangles = 0ull;
    uint64_t GpuMemoryBytes = 0ull;
    uint32_t ChunkLoads = 0u;
    // Render-thread CPU time spent on chunk/cell load + commit this frame.
    float ChunkLoadMs = 0.0f;
};

enum class BudgetMetric : uint8_t
{
    CpuFrameP95,
    GpuFrameP95,
    WallFrameP95,
    HitchRatio,
    DrawCalls,
    Triangles,
    GpuMemoryHighWater,
    GpuMemoryGrowth,
    Fragmentation,
    ChunkLoadLatency,
    StreamingPrepareLatency,
    LogErrors,
    LogWarnings
};

const char* BudgetMetricName(BudgetMetric metric);

struct BudgetViolation
{
    BudgetMetric Metric = BudgetMetric::CpuFrameP95;
    float Actual = 0.0f;
    float Limit = 0.0f;
    std::string Detail;
};

struct BudgetReport
{
    uint64_t FrameCount = 0ull;
    float DurationSeconds = 0.0f;

    float CpuP50Ms = 0.0f;
    float CpuP95Ms = 0.0f;
    float CpuP99Ms = 0.0f;
    float CpuMaxMs = 0.0f;
    float GpuP50Ms = 0.0f;
    float GpuP95Ms = 0.0f;
    float GpuP99Ms = 0.0f;
    float GpuMaxMs = 0.0f;
    float WallP95Ms = 0.0f;
    float WallP99Ms = 0.0f;
    float WallMaxMs = 0.0f;

    uint32_t HitchFrameCount = 0u;
    float HitchRatio = 0.0f;

    uint32_t DrawCallsMax = 0u;
    uint64_t TrianglesMax = 0ull;

    uint64_t GpuMemoryFirst = 0ull;
    uint64_t GpuMemoryLast = 0ull;
    uint64_t GpuMemoryMin = 0ull;
    uint64_t GpuMemoryMax = 0ull;
    int64_t GpuMemoryNetGrowthBytes = 0;
    float GpuMemoryGrowthBytesPerHour = 0.0f;
    float FragmentationRatio = 0.0f;

    uint32_t ChunkLoadCount = 0u;
    uint32_t ChunkLoadHitchCount = 0u;
    float ChunkLoadP95Ms = 0.0f;
    float ChunkLoadMaxMs = 0.0f;

    uint32_t StreamingPrepareCount = 0u;
    float StreamingPrepareP95Ms = 0.0f;
    float StreamingPrepareMaxMs = 0.0f;

    uint32_t LogErrorCount = 0u;
    uint32_t LogWarningCount = 0u;

    std::vector<BudgetViolation> Violations;

    bool Passed() const noexcept { return Violations.empty(); }
};

float ComputePercentile(std::vector<float> values, float percentile);
float ComputeLinearSlopePerHour(const std::vector<uint64_t>& samples, float durationSeconds);
std::string FormatBudgetReport(const BudgetReport& report);

class PerformanceBudget
{
public:
    explicit PerformanceBudget(PerformanceBudgetLimits limits = {});

    void SetLimits(const PerformanceBudgetLimits& limits);
    const PerformanceBudgetLimits& GetLimits() const noexcept { return m_limits; }
    void Reset();

    void RecordFrame(const BudgetFrameSample& sample);
    void RecordResourcePrepare(float milliseconds);
    void RecordLogCounts(uint32_t errors, uint32_t warnings);
    void RecordLogLevel(LogLevel level);

    // Process-wide sink forwarding [WARN]/[ERROR]/[FATAL] to the active budget.
    // Must be installed before the monitored run and uninstalled afterwards.
    void InstallLogSink();
    void UninstallLogSink();

    BudgetReport Evaluate() const;

private:
    mutable std::mutex m_mutex;
    PerformanceBudgetLimits m_limits;
    std::vector<float> m_cpuFrames;
    std::vector<float> m_gpuFrames;
    std::vector<float> m_wallFrames;
    std::vector<float> m_chunkLoadFrames;
    std::vector<float> m_streamingPrepares;
    std::vector<uint64_t> m_gpuMemory;
    float m_durationSeconds = 0.0f;
    uint32_t m_chunkLoadCount = 0u;
    uint32_t m_drawCallsMax = 0u;
    uint64_t m_trianglesMax = 0ull;
    uint32_t m_logErrorCount = 0u;
    uint32_t m_logWarningCount = 0u;
};

} // namespace Aether::Profiling
