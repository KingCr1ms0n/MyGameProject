#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Scene/Entity.h"
#include "Scene/EntityId.h"

namespace Aether::Scene
{

// Owns a collection of entities using a generational slot map.
// Slot indices are stable for the lifetime of the storage and are recycled
// through a free list; each destroy increments the slot's generation, so
// EntityId handles are validated against both index and generation.
// World is non-copyable and non-movable because Entity handles point back to it.
// Component storage (Stage 6 task 3) can use the same stable slot index.
class World
{
public:
    World() = default;
    ~World() = default;
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) = delete;
    World& operator=(World&&) = delete;

    Entity CreateEntity(std::string name = {});
    bool DestroyEntity(EntityId id);
    bool DestroyEntity(const Entity& entity);

    bool IsAlive(EntityId id) const noexcept;
    Entity GetEntity(EntityId id) noexcept;

    const std::string& GetEntityName(EntityId id) const noexcept;
    void SetEntityName(EntityId id, std::string name);
    Entity FindEntityByName(std::string_view name) noexcept;

    std::size_t GetEntityCount() const noexcept { return m_aliveCount; }
    std::size_t GetSlotCount() const noexcept { return m_slots.size(); }
    std::size_t GetCapacity() const noexcept { return m_slots.capacity(); }

    void Reserve(std::size_t capacity);

    // Invalidates all outstanding handles by incrementing their generations.
    // Slot storage is retained so subsequent entities reuse the pool.
    void Clear() noexcept;

    // Entities are returned in ascending slot-index order for stable iteration.
    std::vector<Entity> GetEntities();
    std::vector<EntityId> GetEntityIds() const;

    // Safe to destroy the current entity inside the callback; indices are
    // visited monotonically and no Slot reference is held across the call.
    template <typename Func>
    void ForEachEntity(Func&& func)
    {
        for (uint32_t index = 0; index < m_slots.size(); ++index)
        {
            const uint32_t generation = m_slots[index].Generation;
            if (m_slots[index].Alive)
            {
                func(Entity(this, EntityId(index, generation)));
            }
        }
    }

    template <typename Func>
    void ForEachEntityId(Func&& func) const
    {
        for (uint32_t index = 0; index < m_slots.size(); ++index)
        {
            const uint32_t generation = m_slots[index].Generation;
            if (m_slots[index].Alive)
            {
                func(EntityId(index, generation));
            }
        }
    }

private:
    struct Slot
    {
        uint32_t Generation = 1;
        bool Alive = false;
        std::string Name;
    };

    std::vector<Slot> m_slots;
    std::vector<uint32_t> m_freeList;
    std::size_t m_aliveCount = 0;
};

} // namespace Aether::Scene
