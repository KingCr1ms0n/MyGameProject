#pragma once

#include <cstdint>

namespace Aether::RHI
{

// GPU/CPU synchronization primitive. Created by RHIDevice::CreateFence().
class RHIFence
{
public:
    virtual ~RHIFence() = default;
    RHIFence() = default;
    RHIFence(const RHIFence&) = delete;
    RHIFence& operator=(const RHIFence&) = delete;

    virtual uint64_t GetCompletedValue() const = 0;

    // Blocks the calling thread until the fence reaches value.
    virtual bool Wait(uint64_t value) = 0;
};

} // namespace Aether::RHI
