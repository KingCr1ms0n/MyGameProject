#include "Renderer/Optimization/MemoryBudgetManager.h"

#include <algorithm>

#include "Renderer/Optimization/GpuResourcePool.h"

namespace Aether::Renderer
{

bool MemoryBudgetManager::Register(const std::string& id, uint64_t bytes)
{
    if (id.empty())
    {
        return false;
    }
    m_allocations[id] = bytes;
    return true;
}

bool MemoryBudgetManager::Unregister(const std::string& id)
{
    return m_allocations.erase(id) > 0u;
}

void MemoryBudgetManager::Clear() noexcept
{
    m_allocations.clear();
    m_stats = MemoryOptimizationStats{};
}

void MemoryBudgetManager::Evaluate(const MemoryOptimizationConfig& config)
{
    SetUploadBufferPoolEnabled(config.EnableUploadBufferPool);

    m_stats = MemoryOptimizationStats{};
    for (const auto& [id, bytes] : m_allocations)
    {
        m_stats.TrackedBytes += bytes;
        ++m_stats.AllocationCount;
    }
    m_stats.BudgetBytes = config.BudgetBytes;
    m_stats.ExternalPressureBytes = config.ExternalPressureBytes;

    auto& pool = GlobalUploadBufferPool();
    m_stats.PooledBytes = pool.GetPooledBytes();
    m_stats.PoolReuseCount = pool.GetReuseCount();
    m_stats.PoolAllocationCount = pool.GetAllocationCount();

    if (!config.Enabled || !config.EnableDegrade || config.BudgetBytes == 0u)
    {
        m_stats.DegradeLevel = 0;
        return;
    }
    const double budget = static_cast<double>(config.BudgetBytes);
    const double usage = static_cast<double>(
        m_stats.TrackedBytes + config.ExternalPressureBytes) / budget;
    if (usage > 1.0)
    {
        m_stats.DegradeLevel = 2;
    }
    else if (usage >= static_cast<double>(std::clamp(config.DegradeThreshold, 0.1f, 1.0f)))
    {
        m_stats.DegradeLevel = 1;
    }
    else
    {
        m_stats.DegradeLevel = 0;
    }
}

} // namespace Aether::Renderer
