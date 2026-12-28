#pragma once

#include <cstdint>

#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHICommandList;
class RHIFence;

class RHICommandQueue
{
public:
    virtual ~RHICommandQueue() = default;
    RHICommandQueue() = default;
    RHICommandQueue(const RHICommandQueue&) = delete;
    RHICommandQueue& operator=(const RHICommandQueue&) = delete;

    virtual void Execute(RHICommandList& commandList) = 0;
    virtual void Signal(RHIFence& fence, uint64_t value) = 0;
    virtual void Wait(RHIFence& fence, uint64_t value) = 0;
    virtual RHICommandQueueType GetType() const = 0;
    // GPU timestamp frequency in ticks/second; 0 when timestamp queries are
    // unavailable on this queue (Stage 11.4).
    virtual double GetGpuTimestampFrequency() const { return 0.0; }
};

} // namespace Aether::RHI
