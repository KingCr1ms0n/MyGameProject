#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <typeindex>
#include <unordered_map>
#include <vector>

namespace Aether::Events
{

using SubscriptionId = uint32_t;
constexpr SubscriptionId kInvalidSubscription = 0;

// Typed in-process event bus with synchronous publication and an optional
// thread-safe deferred queue. Handlers may subscribe/unsubscribe from inside
// a callback without invalidating the current dispatch.
class EventBus
{
public:
    template <typename T>
    SubscriptionId Subscribe(std::function<void(const T&)> handler)
    {
        return SubscribeRaw(std::type_index(typeid(T)),
            [handler = std::move(handler)](const void* data)
            {
                if (handler)
                {
                    handler(*static_cast<const T*>(data));
                }
            });
    }

    bool Unsubscribe(SubscriptionId id);

    template <typename T>
    void Publish(const T& event)
    {
        PublishRaw(std::type_index(typeid(T)), &event);
    }

    // Copies the event for deferred dispatch on the calling thread.
    template <typename T>
    void Enqueue(const T& event)
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_queue.push_back({std::type_index(typeid(T)), std::make_shared<T>(event)});
    }

    // Drains the queue. Returns the number of dispatched events.
    std::size_t Dispatch();
    std::size_t GetQueuedCount() const;
    std::size_t GetSubscriptionCount() const;
    void Clear();

private:
    struct HandlerEntry
    {
        SubscriptionId Id = kInvalidSubscription;
        std::function<void(const void*)> Invoke;
    };

    struct QueuedEvent
    {
        std::type_index Type = std::type_index(typeid(void));
        std::shared_ptr<void> Payload;
    };

    SubscriptionId SubscribeRaw(std::type_index type, std::function<void(const void*)> invoke);
    void PublishRaw(std::type_index type, const void* data);

    mutable std::mutex m_mutex;
    std::unordered_map<std::type_index, std::vector<HandlerEntry>> m_handlers;
    SubscriptionId m_nextSubscription = 0;

    mutable std::mutex m_queueMutex;
    std::vector<QueuedEvent> m_queue;
};

} // namespace Aether::Events
