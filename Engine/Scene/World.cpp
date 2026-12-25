#include "Scene/World.h"

#include <cassert>

namespace Aether::Scene
{

namespace
{

const std::string& EmptyName() noexcept
{
    static const std::string empty;
    return empty;
}

} // namespace

bool Entity::IsValid() const noexcept
{
    return m_world != nullptr && m_id.IsValid() && m_world->IsAlive(m_id);
}

const std::string& Entity::GetName() const noexcept
{
    return m_world ? m_world->GetEntityName(m_id) : EmptyName();
}

void Entity::SetName(std::string name) const
{
    if (m_world)
    {
        m_world->SetEntityName(m_id, std::move(name));
    }
}

void Entity::Destroy() const
{
    if (m_world)
    {
        m_world->DestroyEntity(m_id);
    }
}

Entity World::CreateEntity(std::string name)
{
    assert(m_slots.size() < static_cast<std::size_t>(UINT32_MAX) &&
           "World entity slot capacity exhausted");

    uint32_t index = 0;
    if (!m_freeList.empty())
    {
        index = m_freeList.back();
        m_freeList.pop_back();
        Slot& slot = m_slots[index];
        slot.Alive = true;
        slot.Name = std::move(name);
    }
    else
    {
        index = static_cast<uint32_t>(m_slots.size());
        m_slots.push_back(Slot{ 1, true, std::move(name) });
    }

    ++m_aliveCount;
    return Entity(this, EntityId(index, m_slots[index].Generation));
}

bool World::DestroyEntity(EntityId id)
{
    if (!IsAlive(id))
    {
        return false;
    }

    Slot& slot = m_slots[id.GetIndex()];
    slot.Alive = false;
    slot.Name.clear();
    ++slot.Generation;
    --m_aliveCount;

    // Generation 0 is reserved for Invalid(), so exhausted slots are retired.
    if (slot.Generation != 0)
    {
        m_freeList.push_back(id.GetIndex());
    }
    return true;
}

bool World::DestroyEntity(const Entity& entity)
{
    return entity.GetWorld() == this && DestroyEntity(entity.GetId());
}

bool World::IsAlive(EntityId id) const noexcept
{
    if (!id.IsValid())
    {
        return false;
    }
    const uint32_t index = id.GetIndex();
    return index < m_slots.size() &&
           m_slots[index].Alive &&
           m_slots[index].Generation == id.GetGeneration();
}

Entity World::GetEntity(EntityId id) noexcept
{
    return IsAlive(id) ? Entity(this, id) : Entity{};
}

const std::string& World::GetEntityName(EntityId id) const noexcept
{
    if (!IsAlive(id))
    {
        return EmptyName();
    }
    return m_slots[id.GetIndex()].Name;
}

void World::SetEntityName(EntityId id, std::string name)
{
    if (IsAlive(id))
    {
        m_slots[id.GetIndex()].Name = std::move(name);
    }
}

Entity World::FindEntityByName(std::string_view name) noexcept
{
    for (uint32_t index = 0; index < m_slots.size(); ++index)
    {
        const Slot& slot = m_slots[index];
        if (slot.Alive && slot.Name == name)
        {
            return Entity(this, EntityId(index, slot.Generation));
        }
    }
    return Entity{};
}

void World::Reserve(std::size_t capacity)
{
    m_slots.reserve(capacity);
    m_freeList.reserve(capacity);
}

void World::Clear() noexcept
{
    m_freeList.clear();
    // Reverse order makes the next CreateEntity start from slot 0 again.
    for (std::size_t i = m_slots.size(); i-- > 0;)
    {
        Slot& slot = m_slots[i];
        if (slot.Alive)
        {
            slot.Alive = false;
            slot.Name.clear();
            ++slot.Generation;
        }
        if (slot.Generation != 0)
        {
            m_freeList.push_back(static_cast<uint32_t>(i));
        }
    }
    m_aliveCount = 0;
}

std::vector<Entity> World::GetEntities()
{
    std::vector<Entity> entities;
    entities.reserve(m_aliveCount);
    ForEachEntity([&entities](Entity entity) { entities.push_back(entity); });
    return entities;
}

std::vector<EntityId> World::GetEntityIds() const
{
    std::vector<EntityId> ids;
    ids.reserve(m_aliveCount);
    ForEachEntityId([&ids](EntityId id) { ids.push_back(id); });
    return ids;
}

} // namespace Aether::Scene
