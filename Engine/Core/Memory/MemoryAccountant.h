#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Aether::Memory
{

struct MemoryStats
{
    uint64_t LiveBytes = 0;
    uint64_t PeakBytes = 0;
    uint64_t TotalAllocatedBytes = 0;
    uint64_t AllocationCount = 0;
    uint64_t DeallocationCount = 0;
    uint64_t LiveAllocations = 0;
};

// Explicit allocation accounting for CPU/GPU asset categories. Deliberately
// does not override global operator new: third-party libraries and STL
// allocations would pollute engine telemetry and risk ODR issues.
class MemoryAccountant
{
public:
    void Allocate(std::string_view category, uint64_t bytes);
    void Deallocate(std::string_view category, uint64_t bytes);

    MemoryStats GetStats() const;
    MemoryStats GetCategoryStats(std::string_view category) const;
    std::vector<std::string> GetCategories() const;
    void Reset() noexcept;

private:
    static void ApplyAllocate(MemoryStats& stats, uint64_t bytes);
    static void ApplyDeallocate(MemoryStats& stats, uint64_t bytes);

    mutable std::mutex m_mutex;
    std::unordered_map<std::string, MemoryStats> m_categories;
    MemoryStats m_total;
};

// RAII helper that records one allocation on construction and releases it
// on destruction (the caller owns the underlying resource lifetime).
class ScopedMemoryRecord
{
public:
    ScopedMemoryRecord(MemoryAccountant& accountant, std::string category, uint64_t bytes)
        : m_accountant(accountant), m_category(std::move(category)), m_bytes(bytes)
    {
        m_accountant.Allocate(m_category, m_bytes);
    }

    ~ScopedMemoryRecord()
    {
        m_accountant.Deallocate(m_category, m_bytes);
    }

    ScopedMemoryRecord(const ScopedMemoryRecord&) = delete;
    ScopedMemoryRecord& operator=(const ScopedMemoryRecord&) = delete;

private:
    MemoryAccountant& m_accountant;
    std::string m_category;
    uint64_t m_bytes;
};

MemoryAccountant& GlobalMemoryAccountant();

} // namespace Aether::Memory
