#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

#include "Scene/EntityId.h"

namespace Aether::Scene
{

// Type-erased view of a component pool so World can destroy/clear components
// without knowing their concrete types.
class IComponentPool
{
public:
    virtual ~IComponentPool() = default;
    virtual void OnEntityDestroyed(EntityId id) noexcept = 0;
    virtual void Clear() noexcept = 0;
    virtual std::size_t Count() const noexcept = 0;
    virtual std::type_index GetType() const noexcept = 0;
    virtual const char* GetTypeName() const noexcept = 0;
};

// Dense component storage indexed through a sparse slot map keyed by
// EntityId::GetIndex(). Generation is checked on every lookup so stale
// handles never read a recycled slot's component.
template <typename T>
class ComponentPool final : public IComponentPool
{
public:
    struct Entry
    {
        EntityId Id;
        T Value;
    };

    template <typename... Args>
    T& Add(EntityId id, Args&&... args)
    {
        assert(id.IsValid() && "Cannot attach a component to an invalid entity");
        if (T* existing = Get(id))
        {
            *existing = T(std::forward<Args>(args)...);
            return *existing;
        }
        EnsureSparse(id.GetIndex());
        const uint32_t denseIndex = static_cast<uint32_t>(m_dense.size());
        m_dense.push_back(Entry{ id, T(std::forward<Args>(args)...) });
        m_sparse[id.GetIndex()] = denseIndex + 1;
        return m_dense.back().Value;
    }

    T* Get(EntityId id) noexcept
    {
        if (!id.IsValid() || id.GetIndex() >= m_sparse.size())
        {
            return nullptr;
        }
        const uint32_t slot = m_sparse[id.GetIndex()];
        if (slot == 0)
        {
            return nullptr;
        }
        Entry& entry = m_dense[slot - 1];
        return entry.Id == id ? &entry.Value : nullptr;
    }

    const T* Get(EntityId id) const noexcept
    {
        return const_cast<ComponentPool*>(this)->Get(id);
    }

    bool Has(EntityId id) const noexcept { return Get(id) != nullptr; }

    bool Remove(EntityId id) noexcept
    {
        if (!Get(id))
        {
            return false;
        }
        const uint32_t denseIndex = m_sparse[id.GetIndex()] - 1;
        const EntityId movedId = m_dense.back().Id;
        if (denseIndex + 1 != m_dense.size())
        {
            m_dense[denseIndex] = std::move(m_dense.back());
            m_sparse[movedId.GetIndex()] = denseIndex + 1;
        }
        m_dense.pop_back();
        m_sparse[id.GetIndex()] = 0;
        return true;
    }

    void OnEntityDestroyed(EntityId id) noexcept override { Remove(id); }
    void Clear() noexcept override
    {
        m_dense.clear();
        std::fill(m_sparse.begin(), m_sparse.end(), 0u);
    }
    std::size_t Count() const noexcept override { return m_dense.size(); }
    std::type_index GetType() const noexcept override { return std::type_index(typeid(T)); }
    const char* GetTypeName() const noexcept override { return typeid(T).name(); }

    const std::vector<Entry>& GetEntries() const noexcept { return m_dense; }
    std::vector<Entry>& GetEntries() noexcept { return m_dense; }

    template <typename Func>
    void ForEach(Func&& func)
    {
        for (Entry& entry : m_dense)
        {
            func(entry.Id, entry.Value);
        }
    }

    template <typename Func>
    void ForEach(Func&& func) const
    {
        for (const Entry& entry : m_dense)
        {
            func(entry.Id, entry.Value);
        }
    }

private:
    void EnsureSparse(uint32_t slotIndex)
    {
        if (slotIndex >= m_sparse.size())
        {
            m_sparse.resize(static_cast<std::size_t>(slotIndex) + 1, 0u);
        }
    }

    std::vector<Entry> m_dense;
    std::vector<uint32_t> m_sparse; // dense index + 1, 0 = absent
};

} // namespace Aether::Scene
