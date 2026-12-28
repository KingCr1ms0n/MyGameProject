#include "Core/Memory/MemoryAccountant.h"

#include <algorithm>

namespace Aether::Memory
{

void MemoryAccountant::ApplyAllocate(MemoryStats& stats, uint64_t bytes)
{
    stats.LiveBytes += bytes;
    stats.TotalAllocatedBytes += bytes;
    ++stats.AllocationCount;
    ++stats.LiveAllocations;
    stats.PeakBytes = std::max(stats.PeakBytes, stats.LiveBytes);
}

void MemoryAccountant::ApplyDeallocate(MemoryStats& stats, uint64_t bytes)
{
    ++stats.DeallocationCount;
    if (stats.LiveAllocations > 0)
    {
        --stats.LiveAllocations;
    }
    stats.LiveBytes = stats.LiveBytes >= bytes ? stats.LiveBytes - bytes : 0;
}

void MemoryAccountant::Allocate(std::string_view category, uint64_t bytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    ApplyAllocate(m_total, bytes);
    ApplyAllocate(m_categories[std::string(category)], bytes);
}

void MemoryAccountant::Deallocate(std::string_view category, uint64_t bytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    ApplyDeallocate(m_total, bytes);
    auto it = m_categories.find(std::string(category));
    if (it != m_categories.end())
    {
        ApplyDeallocate(it->second, bytes);
    }
}

MemoryStats MemoryAccountant::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_total;
}

MemoryStats MemoryAccountant::GetCategoryStats(std::string_view category) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_categories.find(std::string(category));
    return it == m_categories.end() ? MemoryStats{} : it->second;
}

std::vector<std::string> MemoryAccountant::GetCategories() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> categories;
    categories.reserve(m_categories.size());
    for (const auto& [name, stats] : m_categories)
    {
        categories.push_back(name);
    }
    return categories;
}

void MemoryAccountant::Reset() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_categories.clear();
    m_total = MemoryStats{};
}

MemoryAccountant& GlobalMemoryAccountant()
{
    static MemoryAccountant accountant;
    return accountant;
}

} // namespace Aether::Memory
