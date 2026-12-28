#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <utility>

namespace Aether::Threading
{

// Fence-gated deferred destruction for GPU resources. Pure scheduling logic
// with no RHI dependency so timing, cross-frame survival and shutdown paths
// can be unit tested deterministically.
//
// Each action is tagged with releaseFence = submissionFence + frameLag and is
// executed only when the observed completed fence reaches that value. The
// queue is FIFO: submission fences are monotonically increasing.
class FencedReleaseQueue
{
public:
    using FenceValue = uint64_t;
    using ReleaseAction = std::function<void()>;
    using CompletedFenceProvider = std::function<FenceValue()>;

    struct Stats
    {
        std::size_t PendingCount = 0;
        uint64_t DeferredCount = 0;
        uint64_t ReleasedCount = 0;
        FenceValue LastObservedFence = 0;
    };

    void Defer(ReleaseAction action, FenceValue submissionFence, uint32_t frameLag = 2);

    // Executes all ready actions in FIFO order. Returns the number released.
    std::size_t Flush(FenceValue completedFence);
    std::size_t Flush(const CompletedFenceProvider& provider);

    // Shutdown-only: executes all remaining actions in FIFO order regardless
    // of fence state (caller must have guaranteed GPU idle first).
    std::size_t FlushAll();

    // Discards pending actions without executing them (device lost path).
    void Clear() noexcept;

    Stats GetStats() const;
    bool IsEmpty() const;

private:
    struct Entry
    {
        ReleaseAction Action;
        FenceValue ReleaseFence = 0;
    };

    mutable std::mutex m_mutex;
    std::deque<Entry> m_queue;
    Stats m_stats;
};

} // namespace Aether::Threading
