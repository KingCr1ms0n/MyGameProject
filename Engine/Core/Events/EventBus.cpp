#include "Core/Events/EventBus.h"

#include <algorithm>
#include <utility>

namespace Aether::Events
{

SubscriptionId EventBus::SubscribeRaw(
    std::type_index type, std::function<void(const void*)> invoke)
{
    if (!invoke)
    {
        return kInvalidSubscription;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const SubscriptionId id = ++m_nextSubscription;
    m_handlers[type].push_back({id, std::move(invoke)});
    return id;
}

bool EventBus::Unsubscribe(SubscriptionId id)
{
    if (id == kInvalidSubscription)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto it = m_handlers.begin(); it != m_handlers.end();)
    {
        auto& handlers = it->second;
        handlers.erase(
            std::remove_if(handlers.begin(), handlers.end(),
                [id](const HandlerEntry& entry) { return entry.Id == id; }),
            handlers.end());
        if (handlers.empty())
        {
            it = m_handlers.erase(it);
        }
        else
        {
            ++it;
        }
    }
    return true;
}

void EventBus::PublishRaw(std::type_index type, const void* data)
{
    std::vector<HandlerEntry> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_handlers.find(type);
        if (it == m_handlers.end())
        {
            return;
        }
        snapshot = it->second;
    }
    for (const auto& entry : snapshot)
    {
        if (entry.Invoke)
        {
            entry.Invoke(data);
        }
    }
}

std::size_t EventBus::Dispatch()
{
    std::vector<QueuedEvent> batch;
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        batch.swap(m_queue);
    }
    for (const auto& event : batch)
    {
        PublishRaw(event.Type, event.Payload.get());
    }
    return batch.size();
}

std::size_t EventBus::GetQueuedCount() const
{
    std::lock_guard<std::mutex> lock(m_queueMutex);
    return m_queue.size();
}

std::size_t EventBus::GetSubscriptionCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::size_t count = 0;
    for (const auto& [type, handlers] : m_handlers)
    {
        count += handlers.size();
    }
    return count;
}

void EventBus::Clear()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_handlers.clear();
    }
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_queue.clear();
}

} // namespace Aether::Events
