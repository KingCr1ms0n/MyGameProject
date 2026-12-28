#pragma once

#include <atomic>
#include <cstdint>

namespace Aether::RHI
{

// Shared ownership between D3D12Device and every committed buffer/texture so
// live GPU allocations stay countable even if a resource outlives its device.
struct GpuMemoryTracker
{
    std::atomic<uint64_t> Bytes{ 0 };

    void Add(uint64_t bytes) noexcept
    {
        if (bytes != 0)
        {
            Bytes.fetch_add(bytes, std::memory_order_relaxed);
        }
    }
    void Release(uint64_t bytes) noexcept
    {
        if (bytes != 0)
        {
            Bytes.fetch_sub(bytes, std::memory_order_relaxed);
        }
    }
    uint64_t Get() const noexcept
    {
        return Bytes.load(std::memory_order_relaxed);
    }
};

} // namespace Aether::RHI
