#pragma once

#include <cstdint>

namespace Aether::RHI
{

class RHICommandList;

// Backend-neutral GPU timestamp query pair ring. One slot is used per frames-
// in-flight index so CPU readback never races with in-flight GPU commands.
class RHITimestampQuery
{
public:
    virtual ~RHITimestampQuery() = default;
    RHITimestampQuery() = default;
    RHITimestampQuery(const RHITimestampQuery&) = delete;
    RHITimestampQuery& operator=(const RHITimestampQuery&) = delete;

    virtual void Begin(RHICommandList& commandList, uint32_t slot) = 0;
    virtual void End(RHICommandList& commandList, uint32_t slot) = 0;
    virtual void Resolve(RHICommandList& commandList, uint32_t slot) = 0;

    // Returns false when the slot has not been resolved yet or the GPU has
    // not completed it. On success, outMilliseconds is (end - start) / freq.
    virtual bool TryRead(uint32_t slot, double& outMilliseconds) = 0;
};

} // namespace Aether::RHI
