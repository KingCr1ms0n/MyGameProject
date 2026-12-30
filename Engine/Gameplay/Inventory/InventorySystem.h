#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Core/Math/Vector3.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/EntityId.h"

namespace Aether::Scene
{
class World;
}

namespace Aether::Gameplay
{

// Data-driven static definition of a pickupable item. StackLimit is enforced by
// InventorySystem when filling existing stacks and allocating new slots.
struct InventoryItemDef
{
    std::string Id;
    std::string Name;
    std::string Description;
    std::string Category;
    std::string IconPath;
    float       Weight = 0.0f;
    uint32_t    StackLimit = 99;
};

// Owns the 20-slot inventory rules and mirrors the resulting carry weight into
// CharacterStatsComponent. Does not depend on Lua or UI.
class InventorySystem
{
public:
    InventorySystem();

    void RegisterDefaultItems();
    void RegisterItemDef(const InventoryItemDef& def);

    bool AddItem(Scene::World& world, Scene::EntityId owner,
                 std::string_view itemId, uint32_t count = 1);
    bool RemoveItem(Scene::World& world, Scene::EntityId owner,
                    std::string_view itemId, uint32_t count = 1);

    // Contract 2.1 declares void; returning bool stays source-compatible with
    // callers that ignore the result while reporting invalid/empty slots.
    bool DropItem(Scene::World& world, Scene::EntityId owner, uint32_t slotIndex,
                  const Math::Vector3& worldPosition);

    // M8-03: consumes one Food item in slotIndex and restores hunger via
    // CharacterStatsComponent (the authoritative stats component).
    bool UseConsumable(Scene::World& world, Scene::EntityId owner, uint32_t slotIndex,
                       std::string* feedback = nullptr);

    float ComputeCarryWeight(const Scene::InventoryComponent& inventory) const;
    float SyncCarryWeight(Scene::World& world, Scene::EntityId owner) const;
    const InventoryItemDef* FindDef(std::string_view itemId) const;

private:
    static float SumWeight(const Scene::InventoryComponent& inventory) noexcept;
    void WriteCarryWeight(Scene::World& world, Scene::EntityId owner,
                          const Scene::InventoryComponent& inventory) const;

    std::unordered_map<std::string, InventoryItemDef> m_defs;

    // Last owner touched by Add/Remove/Drop; lets ComputeCarryWeight mirror its
    // result into CharacterStatsComponent without changing the contract signature.
    mutable Scene::World* m_cachedWorld = nullptr;
    mutable Scene::EntityId m_cachedOwner = Scene::EntityId::Invalid();
};

} // namespace Aether::Gameplay
