#include "Core/Threading/FencedReleaseQueue.h"

#include <exception>
#include <vector>

namespace Aether::Threading
{

void FencedReleaseQueue::Defer(
    ReleaseAction action, FenceValue submissionFence, uint32_t frameLag)
{
    if (!action)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_queue.push_back({std::move(action), submissionFence + frameLag});
    ++m_stats.DeferredCount;
    m_stats.PendingCount = m_queue.size();
}

std::size_t FencedReleaseQueue::Flush(FenceValue completedFence)
{
    std::vector<ReleaseAction> ready;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (completedFence > m_stats.LastObservedFence)
        {
            m_stats.LastObservedFence = completedFence;
        }
        while (!m_queue.empty() && m_queue.front().ReleaseFence <= completedFence)
        {
            ready.push_back(std::move(m_queue.front().Action));
            m_queue.pop_front();
        }
        m_stats.PendingCount = m_queue.size();
    }
    std::exception_ptr firstError;
    for (const auto& action : ready)
    {
        if (action)
        {
            try
            {
                action();
            }
            catch (...)
            {
                if (!firstError)
                {
                    firstError = std::current_exception();
                }
            }
        }
    }
    m_stats.ReleasedCount += ready.size();
    if (firstError)
    {
        std::rethrow_exception(firstError);
    }
    return ready.size();
}

std::size_t FencedReleaseQueue::Flush(const CompletedFenceProvider& provider)
{
    if (!provider)
    {
        return 0;
    }
    return Flush(provider());
}

std::size_t FencedReleaseQueue::FlushAll()
{
    std::vector<ReleaseAction> remaining;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        remaining.reserve(m_queue.size());
        while (!m_queue.empty())
        {
            remaining.push_back(std::move(m_queue.front().Action));
            m_queue.pop_front();
        }
        m_stats.PendingCount = 0;
    }
    for (const auto& action : remaining)
    {
        if (action)
        {
            try
            {
                action();
            }
            catch (...)
            {
                // Shutdown must never throw while other resources are pending.
            }
        }
    }
    m_stats.ReleasedCount += remaining.size();
    return remaining.size();
}

void FencedReleaseQueue::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_queue.clear();
    m_stats.PendingCount = 0;
}

FencedReleaseQueue::Stats FencedReleaseQueue::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

bool FencedReleaseQueue::IsEmpty() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_queue.empty();
}

} // namespace Aether::Threading
