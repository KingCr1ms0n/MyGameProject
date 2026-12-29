#include "Core/Profiling/PerformanceBudget.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace Aether::Profiling
{

namespace
{

std::mutex& ActiveBudgetMutex()
{
    static std::mutex mutex;
    return mutex;
}

PerformanceBudget*& ActiveBudget()
{
    static PerformanceBudget* budget = nullptr;
    return budget;
}

void AddViolation(
    std::vector<BudgetViolation>& violations,
    BudgetMetric metric,
    float actual,
    float limit,
    const std::string& detail)
{
    BudgetViolation violation;
    violation.Metric = metric;
    violation.Actual = actual;
    violation.Limit = limit;
    violation.Detail = detail;
    violations.push_back(std::move(violation));
}

} // namespace

const char* BudgetMetricName(BudgetMetric metric)
{
    switch (metric)
    {
    case BudgetMetric::CpuFrameP95: return "CpuFrameP95Ms";
    case BudgetMetric::GpuFrameP95: return "GpuFrameP95Ms";
    case BudgetMetric::WallFrameP95: return "WallFrameP95Ms";
    case BudgetMetric::HitchRatio: return "HitchRatio";
    case BudgetMetric::DrawCalls: return "MaxDrawCalls";
    case BudgetMetric::Triangles: return "MaxTriangles";
    case BudgetMetric::GpuMemoryHighWater: return "GpuMemoryHighWaterBytes";
    case BudgetMetric::GpuMemoryGrowth: return "GpuMemoryGrowthBytesPerHour";
    case BudgetMetric::Fragmentation: return "FragmentationRatio";
    case BudgetMetric::ChunkLoadLatency: return "ChunkLoadP95Ms";
    case BudgetMetric::StreamingPrepareLatency: return "StreamingPrepareP95Ms";
    case BudgetMetric::LogErrors: return "LogErrorCount";
    case BudgetMetric::LogWarnings: return "LogWarningCount";
    }
    return "Unknown";
}

float ComputePercentile(std::vector<float> values, float percentile)
{
    if (values.empty())
    {
        return 0.0f;
    }
    const float clamped = std::clamp(percentile, 0.0f, 1.0f);
    std::sort(values.begin(), values.end());
    const auto index = std::min(
        values.size() - 1,
        static_cast<std::size_t>(std::ceil(clamped * static_cast<double>(values.size()))) - 1);
    return values[index];
}

float ComputeLinearSlopePerHour(const std::vector<uint64_t>& samples, float durationSeconds)
{
    const std::size_t count = samples.size();
    if (count < 2 || durationSeconds <= 0.0f)
    {
        return 0.0f;
    }
    // Compare the mean of the first and last 10% of frames. Long windows
    // average out periodic streaming churn (load/evict cycles) while still
    // giving a stable bytes/hour trend for genuine monotonic VRAM growth.
    const std::size_t window = std::max<std::size_t>(1, count / 10);
    double headSum = 0.0;
    double tailSum = 0.0;
    for (std::size_t i = 0; i < window; ++i)
    {
        headSum += static_cast<double>(samples[i]);
        tailSum += static_cast<double>(samples[count - window + i]);
    }
    const double headMean = headSum / static_cast<double>(window);
    const double tailMean = tailSum / static_cast<double>(window);
    const double secondsBetweenWindows =
        static_cast<double>(durationSeconds) * (1.0 - 1.0 / 10.0);
    return static_cast<float>((tailMean - headMean) / secondsBetweenWindows * 3600.0);
}

PerformanceBudget::PerformanceBudget(PerformanceBudgetLimits limits)
    : m_limits(limits)
{
}

void PerformanceBudget::SetLimits(const PerformanceBudgetLimits& limits)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_limits = limits;
}

void PerformanceBudget::Reset()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_cpuFrames.clear();
    m_gpuFrames.clear();
    m_wallFrames.clear();
    m_chunkLoadFrames.clear();
    m_streamingPrepares.clear();
    m_gpuMemory.clear();
    m_durationSeconds = 0.0f;
    m_chunkLoadCount = 0u;
    m_drawCallsMax = 0u;
    m_trianglesMax = 0ull;
    m_logErrorCount = 0u;
    m_logWarningCount = 0u;
}

void PerformanceBudget::RecordFrame(const BudgetFrameSample& sample)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const float wall = sample.WallFrameMs > 0.0f
        ? sample.WallFrameMs
        : std::max(sample.CpuFrameMs, sample.GpuFrameMs);
    m_cpuFrames.push_back(sample.CpuFrameMs);
    m_gpuFrames.push_back(sample.GpuFrameMs);
    m_wallFrames.push_back(wall);
    m_durationSeconds += wall / 1000.0f;
    m_drawCallsMax = std::max(m_drawCallsMax, sample.DrawCalls);
    m_trianglesMax = std::max(m_trianglesMax, sample.Triangles);
    m_gpuMemory.push_back(sample.GpuMemoryBytes);
    m_chunkLoadCount += sample.ChunkLoads;
    if (sample.ChunkLoadMs > 0.0f)
    {
        m_chunkLoadFrames.push_back(sample.ChunkLoadMs);
    }
}

void PerformanceBudget::RecordResourcePrepare(float milliseconds)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (milliseconds >= 0.0f)
    {
        m_streamingPrepares.push_back(milliseconds);
    }
}

void PerformanceBudget::RecordLogCounts(uint32_t errors, uint32_t warnings)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logErrorCount += errors;
    m_logWarningCount += warnings;
}

void PerformanceBudget::RecordLogLevel(LogLevel level)
{
    if (level == LogLevel::Warning)
    {
        RecordLogCounts(0u, 1u);
    }
    else if (level >= LogLevel::Error)
    {
        RecordLogCounts(1u, 0u);
    }
}

void PerformanceBudget::InstallLogSink()
{
    {
        std::lock_guard<std::mutex> lock(ActiveBudgetMutex());
        ActiveBudget() = this;
    }
    Log::AddSink([](LogLevel level, std::string_view, std::string_view)
    {
        std::lock_guard<std::mutex> lock(ActiveBudgetMutex());
        if (PerformanceBudget* budget = ActiveBudget())
        {
            budget->RecordLogLevel(level);
        }
    });
}

void PerformanceBudget::UninstallLogSink()
{
    {
        std::lock_guard<std::mutex> lock(ActiveBudgetMutex());
        ActiveBudget() = nullptr;
    }
    Log::ClearSinks();
}

BudgetReport PerformanceBudget::Evaluate() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    BudgetReport report;
    report.FrameCount = static_cast<uint64_t>(m_wallFrames.size());
    report.DurationSeconds = m_durationSeconds;
    report.LogErrorCount = m_logErrorCount;
    report.LogWarningCount = m_logWarningCount;

    const PerformanceBudgetLimits& limits = m_limits;
    if (report.LogErrorCount > limits.MaxLogErrors)
    {
        AddViolation(report.Violations, BudgetMetric::LogErrors,
            static_cast<float>(report.LogErrorCount),
            static_cast<float>(limits.MaxLogErrors),
            "[ERROR]/[FATAL] entries exceeded budget");
    }
    if (report.LogWarningCount > limits.MaxLogWarnings)
    {
        AddViolation(report.Violations, BudgetMetric::LogWarnings,
            static_cast<float>(report.LogWarningCount),
            static_cast<float>(limits.MaxLogWarnings),
            "[WARN] entries exceeded budget");
    }
    if (report.FrameCount == 0ull)
    {
        return report;
    }

    report.CpuP50Ms = ComputePercentile(m_cpuFrames, 0.50f);
    report.CpuP95Ms = ComputePercentile(m_cpuFrames, 0.95f);
    report.CpuP99Ms = ComputePercentile(m_cpuFrames, 0.99f);
    report.CpuMaxMs = ComputePercentile(m_cpuFrames, 1.00f);
    report.GpuP50Ms = ComputePercentile(m_gpuFrames, 0.50f);
    report.GpuP95Ms = ComputePercentile(m_gpuFrames, 0.95f);
    report.GpuP99Ms = ComputePercentile(m_gpuFrames, 0.99f);
    report.GpuMaxMs = ComputePercentile(m_gpuFrames, 1.00f);
    report.WallP95Ms = ComputePercentile(m_wallFrames, 0.95f);
    report.WallP99Ms = ComputePercentile(m_wallFrames, 0.99f);
    report.WallMaxMs = ComputePercentile(m_wallFrames, 1.00f);

    const float hitchThreshold = m_limits.MaxHitchFrameMs;
    for (const float wall : m_wallFrames)
    {
        if (wall > hitchThreshold)
        {
            ++report.HitchFrameCount;
        }
    }
    report.HitchRatio = static_cast<float>(report.HitchFrameCount) /
                        static_cast<float>(report.FrameCount);
    report.DrawCallsMax = m_drawCallsMax;
    report.TrianglesMax = m_trianglesMax;

    report.GpuMemoryFirst = m_gpuMemory.front();
    report.GpuMemoryLast = m_gpuMemory.back();
    report.GpuMemoryMin = *std::min_element(m_gpuMemory.begin(), m_gpuMemory.end());
    report.GpuMemoryMax = *std::max_element(m_gpuMemory.begin(), m_gpuMemory.end());
    report.GpuMemoryNetGrowthBytes =
        static_cast<int64_t>(report.GpuMemoryLast) - static_cast<int64_t>(report.GpuMemoryFirst);
    report.GpuMemoryGrowthBytesPerHour =
        ComputeLinearSlopePerHour(m_gpuMemory, m_durationSeconds);
    report.FragmentationRatio = report.GpuMemoryMax > 0ull
        ? static_cast<float>(report.GpuMemoryMax - report.GpuMemoryLast) /
          static_cast<float>(report.GpuMemoryMax)
        : 0.0f;

    report.ChunkLoadCount = m_chunkLoadCount;
    for (const float ms : m_chunkLoadFrames)
    {
        if (ms > m_limits.MaxChunkLoadHitchMs)
        {
            ++report.ChunkLoadHitchCount;
        }
    }
    report.ChunkLoadP95Ms = ComputePercentile(m_chunkLoadFrames, 0.95f);
    report.ChunkLoadMaxMs = ComputePercentile(m_chunkLoadFrames, 1.00f);

    report.StreamingPrepareCount = static_cast<uint32_t>(m_streamingPrepares.size());
    report.StreamingPrepareP95Ms = ComputePercentile(m_streamingPrepares, 0.95f);
    report.StreamingPrepareMaxMs = ComputePercentile(m_streamingPrepares, 1.00f);

    if (report.CpuP95Ms > limits.MaxCpuFrameP95Ms)
    {
        AddViolation(report.Violations, BudgetMetric::CpuFrameP95,
            report.CpuP95Ms, limits.MaxCpuFrameP95Ms, "CPU frame P95 exceeded budget");
    }
    if (report.GpuP95Ms > limits.MaxGpuFrameP95Ms)
    {
        AddViolation(report.Violations, BudgetMetric::GpuFrameP95,
            report.GpuP95Ms, limits.MaxGpuFrameP95Ms, "GPU frame P95 exceeded budget");
    }
    if (report.WallP95Ms > limits.MaxWallFrameP95Ms)
    {
        AddViolation(report.Violations, BudgetMetric::WallFrameP95,
            report.WallP95Ms, limits.MaxWallFrameP95Ms, "Wall frame P95 exceeded budget");
    }
    if (report.HitchRatio > limits.MaxHitchRatio)
    {
        AddViolation(report.Violations, BudgetMetric::HitchRatio,
            report.HitchRatio, limits.MaxHitchRatio, "Frame hitch ratio exceeded budget");
    }
    if (report.DrawCallsMax > limits.MaxDrawCalls)
    {
        AddViolation(report.Violations, BudgetMetric::DrawCalls,
            static_cast<float>(report.DrawCallsMax),
            static_cast<float>(limits.MaxDrawCalls),
            "Peak draw calls exceeded budget");
    }
    if (report.TrianglesMax > limits.MaxTriangles)
    {
        AddViolation(report.Violations, BudgetMetric::Triangles,
            static_cast<float>(report.TrianglesMax),
            static_cast<float>(limits.MaxTriangles),
            "Peak triangle count exceeded budget");
    }
    if (report.GpuMemoryMax > limits.MaxGpuMemoryBytes)
    {
        AddViolation(report.Violations, BudgetMetric::GpuMemoryHighWater,
            static_cast<float>(report.GpuMemoryMax),
            static_cast<float>(limits.MaxGpuMemoryBytes),
            "GPU memory high-water exceeded budget");
    }
    // Only flag monotonic growth once the net change is material (> 1 MiB),
    // so steady-state allocator noise cannot be mistaken for a leak.
    if (std::abs(report.GpuMemoryNetGrowthBytes) > 1024LL * 1024LL &&
        report.GpuMemoryGrowthBytesPerHour > limits.MaxGpuMemoryGrowthBytesPerHour)
    {
        AddViolation(report.Violations, BudgetMetric::GpuMemoryGrowth,
            report.GpuMemoryGrowthBytesPerHour,
            limits.MaxGpuMemoryGrowthBytesPerHour,
            "Monotonic GPU memory growth exceeded leak budget");
    }
    if (report.FragmentationRatio > limits.MaxFragmentationRatio)
    {
        AddViolation(report.Violations, BudgetMetric::Fragmentation,
            report.FragmentationRatio, limits.MaxFragmentationRatio,
            "GPU memory high-water gap (fragmentation proxy) exceeded budget");
    }
    if (report.ChunkLoadP95Ms > limits.MaxChunkLoadP95Ms ||
        report.ChunkLoadHitchCount > 0u)
    {
        AddViolation(report.Violations, BudgetMetric::ChunkLoadLatency,
            std::max(report.ChunkLoadP95Ms, static_cast<float>(report.ChunkLoadHitchCount)),
            limits.MaxChunkLoadP95Ms,
            "Chunk loading hit render-thread latency budget");
    }
    if (report.StreamingPrepareP95Ms > limits.MaxStreamingPrepareP95Ms)
    {
        AddViolation(report.Violations, BudgetMetric::StreamingPrepareLatency,
            report.StreamingPrepareP95Ms, limits.MaxStreamingPrepareP95Ms,
            "Streaming prepare P95 exceeded budget");
    }
    return report;
}

std::string FormatBudgetReport(const BudgetReport& report)
{
    std::ostringstream out;
    out << "=== AetherEngine Performance Budget Report ===\n"
        << "Result: " << (report.Passed() ? "PASS" : "FAIL") << '\n'
        << "Frames: " << report.FrameCount
        << "  Duration: " << report.DurationSeconds << " s\n"
        << "CPU ms (P50/P95/P99/Max): " << report.CpuP50Ms << " / "
        << report.CpuP95Ms << " / " << report.CpuP99Ms << " / " << report.CpuMaxMs << '\n'
        << "GPU ms (P50/P95/P99/Max): " << report.GpuP50Ms << " / "
        << report.GpuP95Ms << " / " << report.GpuP99Ms << " / " << report.GpuMaxMs << '\n'
        << "Wall ms (P95/P99/Max): " << report.WallP95Ms << " / "
        << report.WallP99Ms << " / " << report.WallMaxMs << '\n'
        << "Hitches (> threshold): " << report.HitchFrameCount
        << " (" << report.HitchRatio * 100.0f << "%)\n"
        << "DrawCalls max: " << report.DrawCallsMax
        << "  Triangles max: " << report.TrianglesMax << '\n'
        << "GPU memory (first/last/min/max bytes): "
        << report.GpuMemoryFirst << " / " << report.GpuMemoryLast << " / "
        << report.GpuMemoryMin << " / " << report.GpuMemoryMax << '\n'
        << "GPU memory net growth: " << report.GpuMemoryNetGrowthBytes
        << " bytes  slope: " << report.GpuMemoryGrowthBytesPerHour
        << " bytes/hour  fragmentation: " << report.FragmentationRatio * 100.0f << "%\n"
        << "Chunk loads: " << report.ChunkLoadCount
        << "  CPU P95: " << report.ChunkLoadP95Ms << " ms"
        << "  Max: " << report.ChunkLoadMaxMs << " ms"
        << "  Hitch frames: " << report.ChunkLoadHitchCount << '\n'
        << "Streaming prepares: " << report.StreamingPrepareCount
        << "  P95: " << report.StreamingPrepareP95Ms << " ms"
        << "  Max: " << report.StreamingPrepareMaxMs << " ms\n"
        << "Log [ERROR]/[FATAL]: " << report.LogErrorCount
        << "  [WARN]: " << report.LogWarningCount << '\n';
    if (!report.Violations.empty())
    {
        out << "Violations (" << report.Violations.size() << "):\n";
        for (const BudgetViolation& violation : report.Violations)
        {
            out << "  - " << BudgetMetricName(violation.Metric)
                << ": actual=" << violation.Actual
                << " limit=" << violation.Limit
                << " (" << violation.Detail << ")\n";
        }
    }
    return out.str();
}

} // namespace Aether::Profiling
