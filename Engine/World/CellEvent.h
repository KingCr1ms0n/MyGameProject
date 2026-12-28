#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

#include "Scene/EntityId.h"
#include "World/WorldSpace.h"

namespace Aether::World
{

enum class CellEventType : uint8_t
{
    Activated = 0,
    Deactivated,
    LayerChanged,
    EntityMoved
};

// Contract header (frozen before Wave B parallel tasks).
struct CellEvent
{
    CellEventType Type = CellEventType::Activated;
    CellId Id = CellId::Invalid();
    CellCoord Coord{};
    uint32_t Layers = 0;
    Scene::EntityId Entity = Scene::EntityId::Invalid();
    CellId FromCell = CellId::Invalid();
};

using CellLifecycleCallback = std::function<void(const CellEvent&)>;
using CellLifecycleSubscription = uint32_t;
constexpr CellLifecycleSubscription kInvalidCellSubscription = 0;

// Thread-safe cell lifecycle event channel. Subscribers (including OW-009's
// ResourceStreamer bridge) receive events when Dispatch() or Drain() is called
// on the game thread.
class CellLifecycle
{
public:
    CellLifecycleSubscription Subscribe(CellLifecycleCallback callback);
    bool Unsubscribe(CellLifecycleSubscription subscription);
    void Publish(const CellEvent& event);
    std::size_t Dispatch();
    std::vector<CellEvent> Drain();
    void Clear() noexcept;

    std::size_t GetPendingCount() const;
    std::size_t GetSubscriptionCount() const;

private:
    struct Subscription
    {
        CellLifecycleSubscription Id = kInvalidCellSubscription;
        CellLifecycleCallback Callback;
    };

    mutable std::mutex m_mutex;
    std::vector<Subscription> m_subscriptions;
    std::vector<CellEvent> m_pending;
    CellLifecycleSubscription m_nextSubscription = 0;
};

} // namespace Aether::World
