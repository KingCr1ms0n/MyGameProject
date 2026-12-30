#include "Gameplay/Inventory/InventorySystem.h"

#include <algorithm>
#include <string>

#include "Core/Math/MathUtils.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/InteractionComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"

namespace Aether::Gameplay
{

namespace
{

constexpr float kWeightEpsilon = 1.0e-4f;

void ClearSlot(Scene::InventoryItem& slot)
{
    slot = Scene::InventoryItem{};
}

void AssignFromDef(Scene::InventoryItem& slot, const InventoryItemDef& def)
{
    slot.Id = def.Id;
    slot.Name = def.Name;
    slot.Description = def.Description;
    slot.Category = def.Category;
    slot.IconPath = def.IconPath;
    slot.Weight = def.Weight;
}

uint32_t CountEmptySlots(const Scene::InventoryComponent& inventory) noexcept
{
    uint32_t empty = 0;
    for (const auto& slot : inventory.Slots)
    {
        if (slot.Count == 0)
        {
            ++empty;
        }
    }
    return empty;
}

} // namespace

InventorySystem::InventorySystem()
{
    RegisterDefaultItems();
}

void InventorySystem::RegisterDefaultItems()
{
    // IconPath is relative to Content/, matching Content/Demo001/Textures/Icon_*.png.
    RegisterItemDef({ "apple", "苹果", "庄园果园里采摘的新鲜苹果，可缓解饥饿。",
        "Food", "Demo001/Textures/Icon_Apple.png", 0.15f, 20 });
    RegisterItemDef({ "bread", "面包", "厨房刚烤好的黑麦面包。",
        "Food", "Demo001/Textures/Icon_Bread.png", 0.25f, 10 });
    RegisterItemDef({ "key_manor", "庄园钥匙", "开启庄园正门的黄铜钥匙。",
        "Key", "Demo001/Textures/Icon_Key.png", 0.05f, 1 });
    RegisterItemDef({ "herb", "药草", "庭院中采摘的芳香药草。",
        "Material", "Demo001/Textures/Icon_Herb.png", 0.08f, 30 });
    RegisterItemDef({ "berry", "浆果", "灌木丛中的野生浆果。",
        "Food", "Demo001/Textures/Icon_Berry.png", 0.05f, 30 });
    RegisterItemDef({ "stone", "石块", "路旁常见的石灰岩块。",
        "Material", "Demo001/Textures/Icon_Stone.png", 1.20f, 10 });
    RegisterItemDef({ "wood", "木材", "柴堆里干燥的木料。",
        "Material", "Demo001/Textures/Icon_Wood.png", 1.50f, 10 });
}

void InventorySystem::RegisterItemDef(const InventoryItemDef& def)
{
    if (!def.Id.empty())
    {
        m_defs[def.Id] = def;
    }
}

const InventoryItemDef* InventorySystem::FindDef(std::string_view itemId) const
{
    const auto it = m_defs.find(std::string(itemId));
    return it == m_defs.end() ? nullptr : &it->second;
}

float InventorySystem::SumWeight(const Scene::InventoryComponent& inventory) noexcept
{
    float total = 0.0f;
    for (const auto& slot : inventory.Slots)
    {
        if (slot.Count > 0)
        {
            total += static_cast<float>(slot.Count) * slot.Weight;
        }
    }
    return total;
}

void InventorySystem::WriteCarryWeight(Scene::World& world, Scene::EntityId owner,
                                       const Scene::InventoryComponent& inventory) const
{
    m_cachedWorld = &world;
    m_cachedOwner = owner;
    if (auto* stats = world.GetComponent<Scene::CharacterStatsComponent>(owner))
    {
        stats->CarryWeight = SumWeight(inventory);
    }
}

float InventorySystem::ComputeCarryWeight(const Scene::InventoryComponent& inventory) const
{
    const float total = SumWeight(inventory);
    if (m_cachedWorld != nullptr && m_cachedOwner.IsValid() &&
        m_cachedWorld->IsAlive(m_cachedOwner))
    {
        if (auto* stats = m_cachedWorld->GetComponent<Scene::CharacterStatsComponent>(m_cachedOwner))
        {
            stats->CarryWeight = total;
        }
    }
    return total;
}

float InventorySystem::SyncCarryWeight(Scene::World& world, Scene::EntityId owner) const
{
    const auto* inventory = world.GetComponent<Scene::InventoryComponent>(owner);
    if (inventory == nullptr)
    {
        return 0.0f;
    }
    m_cachedWorld = &world;
    m_cachedOwner = owner;
    return ComputeCarryWeight(*inventory);
}

bool InventorySystem::AddItem(Scene::World& world, Scene::EntityId owner,
                              std::string_view itemId, uint32_t count)
{
    if (count == 0 || !world.IsAlive(owner))
    {
        return false;
    }
    const InventoryItemDef* def = FindDef(itemId);
    if (def == nullptr || def->StackLimit == 0)
    {
        return false;
    }
    auto* inventory = world.GetComponent<Scene::InventoryComponent>(owner);
    if (inventory == nullptr || !inventory->Enabled)
    {
        return false;
    }

    // Validate the whole transaction before mutating any slot.
    const float addedWeight = static_cast<float>(count) * def->Weight;
    if (SumWeight(*inventory) + addedWeight > inventory->MaxCarryWeight + kWeightEpsilon)
    {
        return false;
    }

    uint32_t stackable = 0;
    for (const auto& slot : inventory->Slots)
    {
        if (slot.Id == def->Id && slot.Count > 0 && slot.Count < def->StackLimit)
        {
            stackable += def->StackLimit - slot.Count;
        }
    }
    const uint32_t overflow = count > stackable ? count - stackable : 0;
    const uint32_t neededSlots = (overflow + def->StackLimit - 1) / def->StackLimit;
    if (neededSlots > CountEmptySlots(*inventory))
    {
        return false;
    }

    uint32_t remaining = count;
    for (auto& slot : inventory->Slots)
    {
        if (remaining == 0)
        {
            break;
        }
        if (slot.Count == 0 || slot.Id != def->Id || slot.Count >= def->StackLimit)
        {
            continue;
        }
        const uint32_t space = def->StackLimit - slot.Count;
        const uint32_t add = std::min(remaining, space);
        AssignFromDef(slot, *def);
        slot.Count += add;
        remaining -= add;
    }
    for (auto& slot : inventory->Slots)
    {
        if (remaining == 0)
        {
            break;
        }
        if (slot.Count != 0)
        {
            continue;
        }
        const uint32_t add = std::min(remaining, def->StackLimit);
        AssignFromDef(slot, *def);
        slot.Count = add;
        remaining -= add;
    }

    WriteCarryWeight(world, owner, *inventory);
    return remaining == 0;
}

bool InventorySystem::RemoveItem(Scene::World& world, Scene::EntityId owner,
                                 std::string_view itemId, uint32_t count)
{
    if (count == 0 || !world.IsAlive(owner))
    {
        return false;
    }
    auto* inventory = world.GetComponent<Scene::InventoryComponent>(owner);
    if (inventory == nullptr || !inventory->Enabled)
    {
        return false;
    }

    uint32_t available = 0;
    for (const auto& slot : inventory->Slots)
    {
        if (slot.Id == itemId)
        {
            available += slot.Count;
        }
    }
    if (available < count)
    {
        return false;
    }

    uint32_t remaining = count;
    for (auto& slot : inventory->Slots)
    {
        if (remaining == 0)
        {
            break;
        }
        if (slot.Id != itemId || slot.Count == 0)
        {
            continue;
        }
        if (slot.Count <= remaining)
        {
            remaining -= slot.Count;
            ClearSlot(slot);
        }
        else
        {
            slot.Count -= remaining;
            remaining = 0;
        }
    }

    WriteCarryWeight(world, owner, *inventory);
    return true;
}

bool InventorySystem::DropItem(Scene::World& world, Scene::EntityId owner,
                               uint32_t slotIndex, const Math::Vector3& worldPosition)
{
    if (!world.IsAlive(owner))
    {
        return false;
    }
    auto* inventory = world.GetComponent<Scene::InventoryComponent>(owner);
    if (inventory == nullptr || !inventory->Enabled ||
        slotIndex >= Scene::InventoryComponent::kSlotCount)
    {
        return false;
    }
    auto& slot = inventory->Slots[slotIndex];
    if (slot.Count == 0)
    {
        return false;
    }

    const std::string itemId = slot.Id;
    std::string displayName = slot.Name;
    if (displayName.empty())
    {
        if (const InventoryItemDef* def = FindDef(itemId))
        {
            displayName = def->Name;
        }
    }

    --slot.Count;
    if (slot.Count == 0)
    {
        ClearSlot(slot);
    }
    WriteCarryWeight(world, owner, *inventory);

    auto pickup = world.CreateEntity("Pickup_" + itemId);
    const Scene::EntityId pickupId = pickup.GetId();

    auto& transform = world.AddComponent<Scene::TransformComponent>(pickupId);
    transform.Position = worldPosition;
    transform.RefreshLocal();
    transform.WorldMatrix = transform.LocalMatrix;
    transform.WorldDirty = false;

    auto& interaction = world.AddComponent<Scene::InteractionComponent>(pickupId);
    interaction.Kind = Scene::InteractionKind::PickupItem;
    interaction.MaxDistance = 3.0f;
    interaction.Prompt = "E: \u62fe\u53d6 " + displayName;
    interaction.Payload = itemId;
    interaction.Enabled = true;
    interaction.Consumed = false;
    interaction.DoorOpen = false;

    return true;
}

namespace
{

float ConsumableHungerRestore(std::string_view itemId) noexcept
{
    if (itemId == "apple") return 18.0f;
    if (itemId == "bread") return 32.0f;
    if (itemId == "berry") return 12.0f;
    return 0.0f;
}

} // namespace

bool InventorySystem::UseConsumable(Scene::World& world, Scene::EntityId owner,
                                    uint32_t slotIndex, std::string* feedback)
{
    auto* inventory = world.GetComponent<Scene::InventoryComponent>(owner);
    auto* stats = world.GetComponent<Scene::CharacterStatsComponent>(owner);
    if (!world.IsAlive(owner) || inventory == nullptr || !inventory->Enabled ||
        stats == nullptr || slotIndex >= Scene::InventoryComponent::kSlotCount)
    {
        return false;
    }
    auto& slot = inventory->Slots[slotIndex];
    if (slot.Count == 0)
    {
        return false;
    }
    const InventoryItemDef* def = FindDef(slot.Id);
    if (def == nullptr || def->Category != "Food")
    {
        if (feedback) *feedback = "\u8be5\u7269\u54c1\u4e0d\u53ef\u4f7f\u7528";
        return false;
    }
    const float restore = ConsumableHungerRestore(def->Id);
    if (restore <= 0.0f || stats->Hunger >= stats->MaxHunger)
    {
        if (feedback) *feedback = "\u9965\u997f\u5ea6\u5df2\u6ee1";
        return false;
    }

    --slot.Count;
    if (slot.Count == 0)
    {
        ClearSlot(slot);
    }
    WriteCarryWeight(world, owner, *inventory);
    const float applied = Math::Clamp(restore, 0.0f, stats->MaxHunger - stats->Hunger);
    stats->Hunger = Math::Clamp(stats->Hunger + applied, 0.0f, stats->MaxHunger);
    if (feedback)
    {
        *feedback = "\u98df\u7528 " + def->Name + "\uff0c\u9965\u997f\u5ea6 +" +
            std::to_string(static_cast<int>(applied));
    }
    return true;
}

} // namespace Aether::Gameplay
