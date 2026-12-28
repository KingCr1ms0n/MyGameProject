#include "Core/Profiling/PerformanceStats.h"

#include <cmath>

namespace Aether::Profiling
{

namespace
{
float ElapsedMilliseconds(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - start).count();
}
} // namespace

void PerformanceStats::BeginFrame()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_frameStart = std::chrono::steady_clock::now();
    m_frameInProgress = true;
}

void PerformanceStats::EndFrame()
{
    const float ms = ElapsedMilliseconds(m_frameStart);
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_frameInProgress)
    {
        return;
    }
    m_frameInProgress = false;
    m_lastCpuMs = ms;
    m_cpuHistory[m_historyHead] = ms;
    m_historyHead = (m_historyHead + 1) % kHistorySize;
    if (m_historyCount < kHistorySize)
    {
        ++m_historyCount;
    }
    ++m_frameNumber;
}

void PerformanceStats::RecordFrame(
    float cpuFrameTimeMs,
    float gpuFrameTimeMs,
    uint32_t drawCalls,
    uint64_t triangles,
    float frameDeltaMs)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_frameInProgress = false;
    m_lastCpuMs = cpuFrameTimeMs;
    m_lastGpuMs = gpuFrameTimeMs;
    m_lastFrameDeltaMs = frameDeltaMs;
    m_drawCalls = drawCalls;
    m_triangles = triangles;
    ++m_frameNumber;

    m_cpuHistory[m_historyHead] = cpuFrameTimeMs;
    if (gpuFrameTimeMs > 0.0f)
    {
        m_gpuHistory[m_historyHead] = gpuFrameTimeMs;
    }
    else
    {
        m_gpuHistory[m_historyHead] = 0.0f;
    }
    m_historyHead = (m_historyHead + 1) % kHistorySize;
    if (m_historyCount < kHistorySize)
    {
        ++m_historyCount;
    }
}

void PerformanceStats::SetGpuMemoryBytes(uint64_t allocatedBytes, uint64_t adapterBytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_gpuMemoryBytes = allocatedBytes;
    m_adapterVideoMemoryBytes = adapterBytes;
}

void PerformanceStats::RecordResourceLoad(float milliseconds)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_resourceLoadCount;
    m_resourceLoadTotalMs += milliseconds;
    m_resourceLoadLastMs = milliseconds;
}

void PerformanceStats::RecordShaderCompilation(float milliseconds)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_shaderCompileCount;
    m_shaderCompileTotalMs += milliseconds;
    m_shaderCompileLastMs = milliseconds;
}

void PerformanceStats::Reset()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_cpuHistory.fill(0.0f);
    m_gpuHistory.fill(0.0f);
    m_historyHead = 0;
    m_historyCount = 0;
    m_frameNumber = 0;
    m_lastCpuMs = 0.0f;
    m_lastGpuMs = 0.0f;
    m_lastFrameDeltaMs = 0.0f;
    m_drawCalls = 0;
    m_triangles = 0;
    m_resourceLoadCount = 0;
    m_resourceLoadTotalMs = 0.0f;
    m_resourceLoadLastMs = 0.0f;
    m_shaderCompileCount = 0;
    m_shaderCompileTotalMs = 0.0f;
    m_shaderCompileLastMs = 0.0f;
    m_frameInProgress = false;
}

float PerformanceStats::Average(const std::array<float, kHistorySize>& values, std::size_t count)
{
    if (count == 0)
    {
        return 0.0f;
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < count; ++i)
    {
        sum += values[i];
    }
    return static_cast<float>(sum / count);
}

float PerformanceStats::Percentile95(
    const std::array<float, kHistorySize>& values, std::size_t count)
{
    if (count == 0)
    {
        return 0.0f;
    }
    std::array<float, kHistorySize> sorted{};
    for (std::size_t i = 0; i < count; ++i)
    {
        sorted[i] = values[i];
    }
    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count));
    const auto index = std::min(
        count - 1,
        static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(count))) - 1);
    return sorted[index];
}

std::vector<float> PerformanceStats::OrderedHistory(
    const std::array<float, kHistorySize>& values,
    std::size_t head,
    std::size_t count)
{
    std::vector<float> result;
    result.reserve(count);
    const std::size_t start = (head + kHistorySize - count) % kHistorySize;
    for (std::size_t i = 0; i < count; ++i)
    {
        result.push_back(values[(start + i) % kHistorySize]);
    }
    return result;
}

PerformanceStats::Snapshot PerformanceStats::GetSnapshot() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Snapshot snapshot;
    snapshot.FrameNumber = m_frameNumber;
    snapshot.CpuFrameTimeMs = m_lastCpuMs;
    snapshot.GpuFrameTimeMs = m_lastGpuMs;
    snapshot.CpuAvgMs = Average(m_cpuHistory, m_historyCount);
    snapshot.CpuP95Ms = Percentile95(m_cpuHistory, m_historyCount);
    snapshot.GpuAvgMs = Average(m_gpuHistory, m_historyCount);
    snapshot.GpuP95Ms = Percentile95(m_gpuHistory, m_historyCount);
    const float intervalMs = m_lastFrameDeltaMs > 0.0f
        ? m_lastFrameDeltaMs : m_lastCpuMs;
    snapshot.Fps = intervalMs > 1e-4f ? 1000.0f / intervalMs : 0.0f;
    snapshot.DrawCalls = m_drawCalls;
    snapshot.Triangles = m_triangles;
    snapshot.GpuMemoryBytes = m_gpuMemoryBytes;
    snapshot.AdapterVideoMemoryBytes = m_adapterVideoMemoryBytes;
    snapshot.ResourceLoadCount = m_resourceLoadCount;
    snapshot.ResourceLoadTotalMs = m_resourceLoadTotalMs;
    snapshot.ResourceLoadLastMs = m_resourceLoadLastMs;
    snapshot.ShaderCompileCount = m_shaderCompileCount;
    snapshot.ShaderCompileTotalMs = m_shaderCompileTotalMs;
    snapshot.ShaderCompileLastMs = m_shaderCompileLastMs;
    return snapshot;
}

std::vector<float> PerformanceStats::CpuHistory() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return OrderedHistory(m_cpuHistory, m_historyHead, m_historyCount);
}

std::vector<float> PerformanceStats::GpuHistory() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return OrderedHistory(m_gpuHistory, m_historyHead, m_historyCount);
}

PerformanceStats& GlobalPerformanceStats()
{
    static PerformanceStats instance;
    return instance;
}

} // namespace Aether::Profiling
