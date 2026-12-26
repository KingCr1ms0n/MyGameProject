#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Scene/ComponentPool.h"
#include "Scene/Entity.h"
#include "Scene/EntityId.h"

namespace Aether::Scene
{

// Owns a collection of entities using a generational slot map.
// Slot indices are stable for the lifetime of the storage and are recycled
// through a free list; each destroy increments the slot's generation, so
// EntityId handles are validated against both index and generation.
// World is non-copyable and non-movable because Entity handles point back to it.
// Components use the same stable slot index via dense ComponentPool<T> storage.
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
    std::vector<Entity> GetEntities() const;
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

    // -------------------------------------------------------------------------
    // Component storage (dense per-type pools, slot-index sparse lookup)
    // -------------------------------------------------------------------------
    template <typename T, typename... Args>
    T& AddComponent(EntityId id, Args&&... args)
    {
        assert(IsAlive(id) && "Cannot attach a component to a non-alive entity");
        return GetPool<T>().Add(id, std::forward<Args>(args)...);
    }

    template <typename T>
    T* GetComponent(EntityId id) noexcept
    {
        const auto it = m_componentPools.find(std::type_index(typeid(T)));
        return it == m_componentPools.end()
            ? nullptr : static_cast<ComponentPool<T>*>(it->second.get())->Get(id);
    }

    template <typename T>
    const T* GetComponent(EntityId id) const noexcept
    {
        return const_cast<World*>(this)->GetComponent<T>(id);
    }

    template <typename T>
    bool HasComponent(EntityId id) const noexcept { return GetComponent<T>(id) != nullptr; }

    template <typename T>
    bool RemoveComponent(EntityId id) noexcept
    {
        const auto it = m_componentPools.find(std::type_index(typeid(T)));
        return it != m_componentPools.end() &&
               static_cast<ComponentPool<T>*>(it->second.get())->Remove(id);
    }

    template <typename T>
    std::size_t GetComponentCount() const noexcept
    {
        const auto it = m_componentPools.find(std::type_index(typeid(T)));
        return it == m_componentPools.end() ? 0 : it->second->Count();
    }

    template <typename T>
    ComponentPool<T>& GetComponentPool()
    {
        return static_cast<ComponentPool<T>&>(*GetOrCreatePool<T>());
    }

    template <typename T>
    const ComponentPool<T>* GetComponentPool() const noexcept
    {
        const auto it = m_componentPools.find(std::type_index(typeid(T)));
        return it == m_componentPools.end()
            ? nullptr : static_cast<const ComponentPool<T>*>(it->second.get());
    }

    template <typename T, typename Func>
    void ForEachComponent(Func&& func)
    {
        const auto it = m_componentPools.find(std::type_index(typeid(T)));
        if (it == m_componentPools.end())
        {
            return;
        }
        static_cast<ComponentPool<T>*>(it->second.get())->ForEach(std::forward<Func>(func));
    }

    template <typename T, typename Func>
    void ForEachComponent(Func&& func) const
    {
        const auto it = m_componentPools.find(std::type_index(typeid(T)));
        if (it == m_componentPools.end())
        {
            return;
        }
        static_cast<const ComponentPool<T>*>(it->second.get())->ForEach(std::forward<Func>(func));
    }

    std::size_t GetComponentTypeCount() const noexcept { return m_componentPools.size(); }

    // -------------------------------------------------------------------------
    // Transform hierarchy (requires TransformComponent.h at call sites)
    // -------------------------------------------------------------------------
    bool SetParent(EntityId child, EntityId parent) noexcept;
    EntityId GetParent(EntityId child) const noexcept;
    void UpdateTransforms() noexcept;

private:
    template <typename T>
    IComponentPool* GetOrCreatePool()
    {
        const std::type_index type(typeid(T));
        auto it = m_componentPools.find(type);
        if (it == m_componentPools.end())
        {
            it = m_componentPools.emplace(type, std::make_unique<ComponentPool<T>>()).first;
        }
        return it->second.get();
    }

    template <typename T>
    ComponentPool<T>& GetPool() { return static_cast<ComponentPool<T>&>(*GetOrCreatePool<T>()); }

    void UpdateTransformRecursive(EntityId id, std::unordered_set<uint32_t>& visiting) noexcept;
    bool WouldCreateCycle(EntityId child, EntityId parent) const noexcept;

    std::unordered_map<std::type_index, std::unique_ptr<IComponentPool>> m_componentPools;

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
