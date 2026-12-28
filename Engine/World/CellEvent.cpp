#include "World/CellEvent.h"

#include <algorithm>
#include <utility>

namespace Aether::World
{

CellLifecycleSubscription CellLifecycle::Subscribe(CellLifecycleCallback callback)
{
    if (!callback)
    {
        return kInvalidCellSubscription;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const CellLifecycleSubscription id = ++m_nextSubscription;
    m_subscriptions.push_back({ id, std::move(callback) });
    return id;
}

bool CellLifecycle::Unsubscribe(CellLifecycleSubscription subscription)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = std::find_if(m_subscriptions.begin(), m_subscriptions.end(),
        [subscription](const Subscription& s) { return s.Id == subscription; });
    if (it == m_subscriptions.end())
    {
        return false;
    }
    m_subscriptions.erase(it);
    return true;
}

void CellLifecycle::Publish(const CellEvent& event)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_pending.push_back(event);
}

std::vector<CellEvent> CellLifecycle::Drain()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::exchange(m_pending, {});
}

std::size_t CellLifecycle::Dispatch()
{
    std::vector<CellEvent> events;
    std::vector<CellLifecycleCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        events = std::exchange(m_pending, {});
        callbacks.reserve(m_subscriptions.size());
        for (const auto& s : m_subscriptions)
        {
            callbacks.push_back(s.Callback);
        }
    }
    for (const auto& event : events)
    {
        for (const auto& callback : callbacks)
        {
            callback(event);
        }
    }
    return events.size();
}

void CellLifecycle::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_pending.clear();
}

std::size_t CellLifecycle::GetPendingCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_pending.size();
}

std::size_t CellLifecycle::GetSubscriptionCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_subscriptions.size();
}

} // namespace Aether::World
