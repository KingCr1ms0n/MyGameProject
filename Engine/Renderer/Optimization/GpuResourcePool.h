#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace Aether::RHI { class RHIBuffer; class RHIDevice; }

namespace Aether::Renderer
{

// Reuses CPU-visible CopySource upload buffers across texture / mesh uploads
// so repeated streaming and resource creation do not churn GPU heap memory.
// Returned buffers must only be used after the caller's upload fence has
// completed, which is guaranteed by Texture2D / Mesh initialization.
class UploadBufferPool
{
public:
    std::shared_ptr<RHI::RHIBuffer> Acquire(
        RHI::RHIDevice& device, uint64_t requiredBytes);

    void Clear() noexcept;
    uint32_t GetReuseCount() const noexcept { return m_reuseCount; }
    uint32_t GetAllocationCount() const noexcept { return m_allocationCount; }
    uint64_t GetPooledBytes() const noexcept { return m_pooledBytes; }
    uint64_t GetAllocatedBytes() const noexcept { return m_allocatedBytes; }

    void Return(std::unique_ptr<RHI::RHIBuffer> buffer, uint64_t capacityBytes);

private:
    struct Bucket
    {
        uint64_t CapacityBytes = 0;
        std::vector<std::unique_ptr<RHI::RHIBuffer>> Free;
    };

    mutable std::mutex m_mutex;
    std::unordered_map<uint64_t, Bucket> m_buckets;
    uint32_t m_reuseCount = 0;
    uint32_t m_allocationCount = 0;
    uint64_t m_pooledBytes = 0;
    uint64_t m_allocatedBytes = 0;
};

UploadBufferPool& GlobalUploadBufferPool();
void SetUploadBufferPoolEnabled(bool enabled) noexcept;
bool IsUploadBufferPoolEnabled() noexcept;

} // namespace Aether::Renderer
