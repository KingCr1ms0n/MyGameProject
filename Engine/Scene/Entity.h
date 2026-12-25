#pragma once

#include <string>

#include "Scene/EntityId.h"

namespace Aether::Scene
{

class World;

// Lightweight handle to an entity owned by a World. An Entity stores no
// component data itself; all state lives in its World, indexed by EntityId.
// Methods that need the World definition are implemented in World.cpp.
class Entity
{
public:
    Entity() noexcept = default;
    Entity(World* world, EntityId id) noexcept : m_world(world), m_id(id) {}

    // True only when the handle belongs to a World and still refers to a live entity.
    bool IsValid() const noexcept;
    explicit operator bool() const noexcept { return IsValid(); }

    EntityId GetId() const noexcept { return m_id; }
    World* GetWorld() const noexcept { return m_world; }

    const std::string& GetName() const noexcept;
    // Handle methods are const: they mutate the owning World, not this handle.
    void SetName(std::string name) const;
    void Destroy() const;

    bool operator==(const Entity& other) const noexcept
    {
        return m_world == other.m_world && m_id == other.m_id;
    }

private:
    World* m_world = nullptr;
    EntityId m_id = EntityId::Invalid();
};

} // namespace Aether::Scene
