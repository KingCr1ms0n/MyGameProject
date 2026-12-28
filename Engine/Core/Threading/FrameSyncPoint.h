#pragma once

#include <cstdint>

namespace Aether::Threading
{

// OW-001 frozen contract. Every async subsystem (GPU deferred release, async
// upload, streaming, asset import) reaches a frame boundary through this
// interface, allowing the integrator to synchronize without WaitForGPU().
class FrameSyncPoint
{
public:
    virtual ~FrameSyncPoint() = default;

    // Marks the beginning of a new engine frame.
    virtual void BeginFrame(uint64_t frameNumber) = 0;

    // Blocks until all tasks submitted for the current frame have completed
    // (or been cancelled) and reclaims retired task records.
    virtual void WaitForFrameTasks() = 0;

    virtual uint64_t GetFrameNumber() const noexcept = 0;
};

} // namespace Aether::Threading
