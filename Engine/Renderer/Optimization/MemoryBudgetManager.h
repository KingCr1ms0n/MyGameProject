#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

namespace Aether::Renderer
{

// Stage 11 memory optimization: explicit GPU memory accounting, an optional
// upload-buffer pool and budget-driven quality degradation so large scenes
// stay within a device-specific VRAM budget.
struct MemoryOptimizationConfig
{
    bool Enabled = false;
    uint64_t BudgetBytes = 512ull * 1024ull * 1024ull;
    // Memory pressure from external allocations (streaming, assets, editor).
    uint64_t ExternalPressureBytes = 0;
    float DegradeThreshold = 0.9f;
    bool EnableDegrade = true;
    bool EnableUploadBufferPool = true;
};

struct MemoryOptimizationStats
{
    uint64_t TrackedBytes = 0;
    uint64_t BudgetBytes = 0;
    uint64_t ExternalPressureBytes = 0;
    uint32_t DegradeLevel = 0; // 0 = full quality, 1 = reduced, 2 = minimal
    uint32_t AllocationCount = 0;
    uint64_t PooledBytes = 0;
    uint32_t PoolReuseCount = 0;
    uint32_t PoolAllocationCount = 0;
};

class MemoryBudgetManager
{
public:
    bool Register(const std::string& id, uint64_t bytes);
    bool Unregister(const std::string& id);
    void Clear() noexcept;

    void Evaluate(const MemoryOptimizationConfig& config);
    const MemoryOptimizationStats& GetStats() const noexcept { return m_stats; }
    uint32_t GetDegradeLevel() const noexcept { return m_stats.DegradeLevel; }

private:
    std::unordered_map<std::string, uint64_t> m_allocations;
    MemoryOptimizationStats m_stats;
};

} // namespace Aether::Renderer
