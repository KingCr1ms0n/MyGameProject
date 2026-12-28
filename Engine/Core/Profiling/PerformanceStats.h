#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace Aether::Profiling
{

// CPU-side rolling statistics for Stage 11.4 Performance Test:
// CPU/GPU frame time, draw calls, triangles, GPU memory, resource loading
// time and shader compilation time. Platform-independent so it can be unit
// tested without a D3D12 device.
class PerformanceStats
{
public:
    static constexpr std::size_t kHistorySize = 120;

    struct Snapshot
    {
        uint64_t FrameNumber = 0;
        float CpuFrameTimeMs = 0.0f;
        float GpuFrameTimeMs = 0.0f;
        float CpuAvgMs = 0.0f;
        float CpuP95Ms = 0.0f;
        float GpuAvgMs = 0.0f;
        float GpuP95Ms = 0.0f;
        float Fps = 0.0f;
        uint32_t DrawCalls = 0;
        uint64_t Triangles = 0;
        uint64_t GpuMemoryBytes = 0;
        uint64_t AdapterVideoMemoryBytes = 0;
        uint32_t ResourceLoadCount = 0;
        float ResourceLoadTotalMs = 0.0f;
        float ResourceLoadLastMs = 0.0f;
        uint32_t ShaderCompileCount = 0;
        float ShaderCompileTotalMs = 0.0f;
        float ShaderCompileLastMs = 0.0f;
    };

    void BeginFrame();
    void EndFrame();

    // Records one completed frame. frameDeltaMs is the wall-clock interval
    // between frames (used for FPS); when 0, cpuFrameTimeMs is used instead.
    void RecordFrame(
        float cpuFrameTimeMs,
        float gpuFrameTimeMs,
        uint32_t drawCalls,
        uint64_t triangles,
        float frameDeltaMs = 0.0f);

    void SetGpuMemoryBytes(uint64_t allocatedBytes, uint64_t adapterBytes);
    void RecordResourceLoad(float milliseconds);
    void RecordShaderCompilation(float milliseconds);
    void Reset();

    Snapshot GetSnapshot() const;
    std::vector<float> CpuHistory() const;
    std::vector<float> GpuHistory() const;

private:
    static float Average(const std::array<float, kHistorySize>& values, std::size_t count);
    static float Percentile95(const std::array<float, kHistorySize>& values, std::size_t count);
    static std::vector<float> OrderedHistory(
        const std::array<float, kHistorySize>& values,
        std::size_t head,
        std::size_t count);

    mutable std::mutex m_mutex;
    std::array<float, kHistorySize> m_cpuHistory{};
    std::array<float, kHistorySize> m_gpuHistory{};
    std::size_t m_historyHead = 0;
    std::size_t m_historyCount = 0;

    uint64_t m_frameNumber = 0;
    float m_lastCpuMs = 0.0f;
    float m_lastGpuMs = 0.0f;
    float m_lastFrameDeltaMs = 0.0f;
    uint32_t m_drawCalls = 0;
    uint64_t m_triangles = 0;
    uint64_t m_gpuMemoryBytes = 0;
    uint64_t m_adapterVideoMemoryBytes = 0;

    uint32_t m_resourceLoadCount = 0;
    float m_resourceLoadTotalMs = 0.0f;
    float m_resourceLoadLastMs = 0.0f;
    uint32_t m_shaderCompileCount = 0;
    float m_shaderCompileTotalMs = 0.0f;
    float m_shaderCompileLastMs = 0.0f;

    bool m_frameInProgress = false;
    std::chrono::steady_clock::time_point m_frameStart{};
};

// Process-wide instance shared by Application, RHI-facing code, importers and
// the shader compiler. Tests can still construct isolated PerformanceStats.
PerformanceStats& GlobalPerformanceStats();

} // namespace Aether::Profiling
