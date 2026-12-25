#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace Aether::Scene
{

// Stable 64-bit entity handle: low 32 bits = slot index, high 32 bits = generation.
// Generation is incremented when an entity is destroyed, so stale handles never
// accidentally refer to a later entity reusing the same slot. Generation 0 is
// reserved for invalid IDs; the default-constructed ID is Invalid().
class EntityId
{
public:
    constexpr EntityId() noexcept = default;

    constexpr EntityId(uint32_t index, uint32_t generation) noexcept
        : m_value((static_cast<uint64_t>(generation) << 32) | index)
    {
    }

    static constexpr EntityId Invalid() noexcept { return EntityId{}; }

    constexpr bool IsValid() const noexcept { return m_value != 0; }
    constexpr uint32_t GetIndex() const noexcept
    {
        return static_cast<uint32_t>(m_value & 0xFFFFFFFFull);
    }
    constexpr uint32_t GetGeneration() const noexcept
    {
        return static_cast<uint32_t>(m_value >> 32);
    }
    constexpr uint64_t GetValue() const noexcept { return m_value; }

    friend constexpr bool operator==(EntityId, EntityId) noexcept = default;

private:
    uint64_t m_value = 0;
};

static_assert(sizeof(EntityId) == 8, "EntityId must be 64 bits");
static_assert(!EntityId::Invalid().IsValid());
static_assert(EntityId(0, 1).IsValid());
static_assert(EntityId(7, 3).GetIndex() == 7 && EntityId(7, 3).GetGeneration() == 3);

} // namespace Aether::Scene

namespace std
{

template <>
struct hash<Aether::Scene::EntityId>
{
    size_t operator()(Aether::Scene::EntityId id) const noexcept
    {
        return static_cast<size_t>(id.GetValue());
    }
};

} // namespace std
