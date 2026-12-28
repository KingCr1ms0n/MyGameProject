#include "Renderer/Optimization/GpuResourcePool.h"

#include <algorithm>

#include "RHI/RHIBuffer.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

namespace
{

bool g_poolEnabled = true;

uint64_t RoundUpBucket(uint64_t bytes)
{
    uint64_t capacity = 256u;
    while (capacity < bytes)
    {
        capacity <<= 1u;
    }
    return capacity;
}

} // namespace

UploadBufferPool& GlobalUploadBufferPool()
{
    static UploadBufferPool pool;
    return pool;
}

void SetUploadBufferPoolEnabled(bool enabled) noexcept
{
    g_poolEnabled = enabled;
    if (!enabled)
    {
        GlobalUploadBufferPool().Clear();
    }
}

bool IsUploadBufferPoolEnabled() noexcept
{
    return g_poolEnabled;
}

std::shared_ptr<RHI::RHIBuffer> UploadBufferPool::Acquire(
    RHI::RHIDevice& device, uint64_t requiredBytes)
{
    const uint64_t capacity = RoundUpBucket(std::max<uint64_t>(requiredBytes, 1u));
    if (g_poolEnabled)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_buckets.find(capacity);
        if (it != m_buckets.end() && !it->second.Free.empty())
        {
            std::unique_ptr<RHI::RHIBuffer> buffer =
                std::move(it->second.Free.back());
            it->second.Free.pop_back();
            m_pooledBytes -= capacity;
            ++m_reuseCount;
            return std::shared_ptr<RHI::RHIBuffer>(
                buffer.release(),
                [this, capacity](RHI::RHIBuffer* raw)
                {
                    Return(std::unique_ptr<RHI::RHIBuffer>(raw), capacity);
                });
        }
    }

    RHI::RHIBufferDesc desc{};
    desc.SizeInBytes = capacity;
    desc.Usage = RHI::RHIBufferUsage::CopySource;
    desc.CPUAccessible = true;
    desc.DebugName = "AetherUploadBufferPool";
    std::unique_ptr<RHI::RHIBuffer> buffer = device.CreateBuffer(desc);
    if (!buffer)
    {
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_allocationCount;
        m_allocatedBytes += capacity;
    }
    if (!g_poolEnabled)
    {
        return buffer;
    }
    return std::shared_ptr<RHI::RHIBuffer>(
        buffer.release(),
        [this, capacity](RHI::RHIBuffer* raw)
        {
            Return(std::unique_ptr<RHI::RHIBuffer>(raw), capacity);
        });
}

void UploadBufferPool::Return(
    std::unique_ptr<RHI::RHIBuffer> buffer, uint64_t capacityBytes)
{
    if (!buffer || !g_poolEnabled)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    auto& bucket = m_buckets[capacityBytes];
    bucket.CapacityBytes = capacityBytes;
    bucket.Free.push_back(std::move(buffer));
    m_pooledBytes += capacityBytes;
}

void UploadBufferPool::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& [capacity, bucket] : m_buckets)
    {
        bucket.Free.clear();
    }
    m_buckets.clear();
    m_pooledBytes = 0;
}

} // namespace Aether::Renderer
