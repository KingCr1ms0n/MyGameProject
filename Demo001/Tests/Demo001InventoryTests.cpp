#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "Core/Math/Vector3.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/InteractionComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using Aether::Gameplay::InventoryItemDef;
using Aether::Gameplay::InventorySystem;
using Aether::Scene::CharacterStatsComponent;
using Aether::Scene::InteractionComponent;
using Aether::Scene::InteractionKind;
using Aether::Scene::InventoryComponent;
using Aether::Scene::InventoryItem;
using Aether::Scene::Serialization::SceneSerializer;
using Aether::Scene::TransformComponent;
using Aether::Scene::World;

Aether::Scene::EntityId MakePlayer(World& world, float maxCarryWeight = 60.0f)
{
    auto entity = world.CreateEntity("Player");
    auto& inventory = world.AddComponent<InventoryComponent>(entity.GetId());
    inventory.MaxCarryWeight = maxCarryWeight;
    world.AddComponent<CharacterStatsComponent>(entity.GetId());
    return entity.GetId();
}

uint32_t CountOccupiedSlots(const InventoryComponent& inventory) noexcept
{
    uint32_t count = 0;
    for (const auto& slot : inventory.Slots)
    {
        if (slot.Count > 0)
        {
            ++count;
        }
    }
    return count;
}

uint32_t TotalCount(const InventoryComponent& inventory, std::string_view itemId) noexcept
{
    uint32_t total = 0;
    for (const auto& slot : inventory.Slots)
    {
        if (slot.Id == itemId)
        {
            total += slot.Count;
        }
    }
    return total;
}

InventoryItemDef MakeDef(std::string id, float weight, uint32_t stackLimit)
{
    InventoryItemDef def;
    def.Id = std::move(id);
    def.Name = def.Id;
    def.Description = "Test item";
    def.Category = "Test";
    def.IconPath = "Demo001/Textures/Icon_Default.png";
    def.Weight = weight;
    def.StackLimit = stackLimit;
    return def;
}

TEST(Demo001InventoryTests, DefaultItemsRegisteredWithDemoIcons)
{
    InventorySystem system;
    const char* ids[] = { "apple", "bread", "key_manor", "herb", "berry", "stone", "wood" };
    for (const char* id : ids)
    {
        const InventoryItemDef* def = system.FindDef(id);
        ASSERT_NE(def, nullptr) << id;
        EXPECT_EQ(def->Id, id);
        EXPECT_FALSE(def->Name.empty());
        EXPECT_FALSE(def->Description.empty());
        EXPECT_NE(def->IconPath.find("Demo001/Textures/Icon_"), std::string::npos);
        EXPECT_GT(def->Weight, 0.0f);
        EXPECT_GT(def->StackLimit, 0u);
    }
    EXPECT_EQ(system.FindDef("does_not_exist"), nullptr);

    InventoryItemDef custom = MakeDef("custom_key", 0.4f, 2);
    system.RegisterItemDef(custom);
    ASSERT_NE(system.FindDef("custom_key"), nullptr);
    EXPECT_FLOAT_EQ(system.FindDef("custom_key")->Weight, 0.4f);
    EXPECT_EQ(system.FindDef("custom_key")->StackLimit, 2u);
}

TEST(Demo001InventoryTests, AddItemStacksOnlyUpToStackLimit)
{
    InventorySystem system;
    system.RegisterItemDef(MakeDef("limited", 0.5f, 3));
    World world;
    const auto owner = MakePlayer(world);
    const auto* inventory = world.GetComponent<InventoryComponent>(owner);

    ASSERT_TRUE(system.AddItem(world, owner, "limited", 7));
    EXPECT_EQ(TotalCount(*inventory, "limited"), 7u);
    EXPECT_EQ(CountOccupiedSlots(*inventory), 3u);
    uint32_t maxStack = 0;
    for (const auto& slot : inventory->Slots)
    {
        EXPECT_LE(slot.Count, 3u);
        if (slot.Count > 0)
        {
            EXPECT_EQ(slot.Id, "limited");
            EXPECT_EQ(slot.Name, "limited");
            EXPECT_FLOAT_EQ(slot.Weight, 0.5f);
            maxStack = std::max(maxStack, slot.Count);
        }
    }
    EXPECT_EQ(maxStack, 3u);

    // StackLimit is a per-slot cap: the remaining capacity of the partial slot
    // is filled first, so 7 + 2 == 9 still occupies 3 slots (3/3/3).
    ASSERT_TRUE(system.AddItem(world, owner, "limited", 2));
    EXPECT_EQ(TotalCount(*inventory, "limited"), 9u);
    EXPECT_EQ(CountOccupiedSlots(*inventory), 3u);
    for (const auto& slot : inventory->Slots)
    {
        EXPECT_LE(slot.Count, 3u);
    }

    // Overflow beyond existing stacks opens a new slot (within the 20-slot cap).
    ASSERT_TRUE(system.AddItem(world, owner, "limited", 1));
    EXPECT_EQ(TotalCount(*inventory, "limited"), 10u);
    EXPECT_EQ(CountOccupiedSlots(*inventory), 4u);
    for (const auto& slot : inventory->Slots)
    {
        EXPECT_LE(slot.Count, 3u);
    }
    EXPECT_FLOAT_EQ(world.GetComponent<CharacterStatsComponent>(owner)->CarryWeight, 5.0f);
}

TEST(Demo001InventoryTests, TwentySlotLimitAndAtomicRejection)
{
    InventorySystem system;
    system.RegisterItemDef(MakeDef("single", 0.1f, 1));
    system.RegisterItemDef(MakeDef("other", 0.1f, 1));
    World world;
    const auto owner = MakePlayer(world);
    const auto* inventory = world.GetComponent<InventoryComponent>(owner);

    for (uint32_t i = 0; i < InventoryComponent::kSlotCount; ++i)
    {
        ASSERT_TRUE(system.AddItem(world, owner, "single", 1)) << i;
    }
    EXPECT_EQ(CountOccupiedSlots(*inventory), 20u);
    EXPECT_EQ(TotalCount(*inventory, "single"), 20u);

    EXPECT_FALSE(system.AddItem(world, owner, "single", 1));
    EXPECT_FALSE(system.AddItem(world, owner, "other", 3));
    EXPECT_EQ(CountOccupiedSlots(*inventory), 20u);
    EXPECT_EQ(TotalCount(*inventory, "other"), 0u);
    EXPECT_FLOAT_EQ(world.GetComponent<CharacterStatsComponent>(owner)->CarryWeight, 2.0f);

    ASSERT_TRUE(system.RemoveItem(world, owner, "single", 1));
    ASSERT_TRUE(system.AddItem(world, owner, "other", 1));
    EXPECT_EQ(TotalCount(*inventory, "other"), 1u);
}

TEST(Demo001InventoryTests, RemoveItemDecrementsAndClearsSlot)
{
    InventorySystem system;
    World world;
    const auto owner = MakePlayer(world);
    const auto* inventory = world.GetComponent<InventoryComponent>(owner);
    const float appleWeight = system.FindDef("apple")->Weight;

    ASSERT_TRUE(system.AddItem(world, owner, "apple", 5));
    EXPECT_FALSE(system.RemoveItem(world, owner, "apple", 6));
    EXPECT_EQ(TotalCount(*inventory, "apple"), 5u);
    EXPECT_FALSE(system.RemoveItem(world, owner, "bread", 1));
    EXPECT_FALSE(system.RemoveItem(world, owner, "apple", 0));

    ASSERT_TRUE(system.RemoveItem(world, owner, "apple", 2));
    EXPECT_EQ(TotalCount(*inventory, "apple"), 3u);
    EXPECT_FLOAT_EQ(world.GetComponent<CharacterStatsComponent>(owner)->CarryWeight,
                    3.0f * appleWeight);

    ASSERT_TRUE(system.RemoveItem(world, owner, "apple", 3));
    EXPECT_EQ(TotalCount(*inventory, "apple"), 0u);
    EXPECT_EQ(CountOccupiedSlots(*inventory), 0u);
    EXPECT_TRUE(inventory->Slots[0].Id.empty());
    EXPECT_FLOAT_EQ(inventory->Slots[0].Weight, 0.0f);
    EXPECT_FLOAT_EQ(world.GetComponent<CharacterStatsComponent>(owner)->CarryWeight, 0.0f);
    EXPECT_FALSE(system.RemoveItem(world, owner, "apple", 1));
}

TEST(Demo001InventoryTests, ComputeCarryWeightSumsAndSyncsStats)
{
    InventorySystem system;
    system.RegisterItemDef(MakeDef("w_a", 0.25f, 4));
    system.RegisterItemDef(MakeDef("w_b", 1.5f, 2));
    World world;
    const auto owner = MakePlayer(world);
    const auto* inventory = world.GetComponent<InventoryComponent>(owner);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(owner);

    ASSERT_TRUE(system.AddItem(world, owner, "w_a", 4));
    ASSERT_TRUE(system.AddItem(world, owner, "w_a", 4));
    ASSERT_TRUE(system.AddItem(world, owner, "w_b", 2));
    ASSERT_TRUE(system.AddItem(world, owner, "w_b", 1));

    EXPECT_FLOAT_EQ(system.ComputeCarryWeight(*inventory), 6.5f);
    EXPECT_FLOAT_EQ(stats->CarryWeight, 6.5f);
    EXPECT_FLOAT_EQ(system.SyncCarryWeight(world, owner), 6.5f);

    ASSERT_TRUE(system.RemoveItem(world, owner, "w_b", 3));
    EXPECT_FLOAT_EQ(system.ComputeCarryWeight(*inventory), 2.0f);
    EXPECT_FLOAT_EQ(stats->CarryWeight, 2.0f);
}

TEST(Demo001InventoryTests, AddItemRejectsOverweightWithoutPartialChanges)
{
    InventorySystem system;
    system.RegisterItemDef(MakeDef("heavy", 2.0f, 10));
    World world;
    const auto owner = MakePlayer(world, 5.0f);
    const auto* inventory = world.GetComponent<InventoryComponent>(owner);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(owner);

    EXPECT_FALSE(system.AddItem(world, owner, "heavy", 3));
    EXPECT_EQ(CountOccupiedSlots(*inventory), 0u);
    EXPECT_FLOAT_EQ(stats->CarryWeight, 0.0f);

    ASSERT_TRUE(system.AddItem(world, owner, "heavy", 2));
    EXPECT_EQ(TotalCount(*inventory, "heavy"), 2u);
    EXPECT_FLOAT_EQ(stats->CarryWeight, 4.0f);

    EXPECT_FALSE(system.AddItem(world, owner, "heavy", 1));
    EXPECT_EQ(TotalCount(*inventory, "heavy"), 2u);
    EXPECT_FLOAT_EQ(stats->CarryWeight, 4.0f);
}

TEST(Demo001InventoryTests, DropItemSpawnsGroundPickupEntity)
{
    InventorySystem system;
    World world;
    const auto owner = MakePlayer(world);
    const auto* inventory = world.GetComponent<InventoryComponent>(owner);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(owner);
    const float appleWeight = system.FindDef("apple")->Weight;
    const Math::Vector3 dropPosition{ 4.0f, 0.25f, -2.0f };

    ASSERT_TRUE(system.AddItem(world, owner, "apple", 3));
    const std::size_t entityCountBefore = world.GetEntityCount();

    EXPECT_FALSE(system.DropItem(world, owner, 19, dropPosition));
    EXPECT_FALSE(system.DropItem(world, owner, 99, dropPosition));
    EXPECT_EQ(world.GetEntityCount(), entityCountBefore);

    ASSERT_TRUE(system.DropItem(world, owner, 0, dropPosition));
    EXPECT_EQ(world.GetEntityCount(), entityCountBefore + 1);
    EXPECT_EQ(TotalCount(*inventory, "apple"), 2u);
    EXPECT_FLOAT_EQ(stats->CarryWeight, 2.0f * appleWeight);

    const auto ids = world.GetEntityIds();
    ASSERT_EQ(ids.size(), entityCountBefore + 1);
    const Aether::Scene::EntityId pickupId = ids.back();
    EXPECT_EQ(world.GetEntityName(pickupId), "Pickup_apple");

    const auto* transform = world.GetComponent<TransformComponent>(pickupId);
    ASSERT_NE(transform, nullptr);
    EXPECT_NEAR(transform->Position.X, dropPosition.X, 1.0e-5f);
    EXPECT_NEAR(transform->Position.Y, dropPosition.Y, 1.0e-5f);
    EXPECT_NEAR(transform->Position.Z, dropPosition.Z, 1.0e-5f);
    EXPECT_FALSE(transform->WorldDirty);

    const auto* interaction = world.GetComponent<InteractionComponent>(pickupId);
    ASSERT_NE(interaction, nullptr);
    EXPECT_EQ(interaction->Kind, InteractionKind::PickupItem);
    EXPECT_EQ(interaction->Payload, "apple");
    EXPECT_EQ(interaction->Prompt, "E: \u62fe\u53d6 " + system.FindDef("apple")->Name);
    EXPECT_TRUE(interaction->Enabled);
    EXPECT_FALSE(interaction->Consumed);
    EXPECT_FLOAT_EQ(interaction->MaxDistance, 3.0f);

    ASSERT_TRUE(system.DropItem(world, owner, 0, dropPosition));
    ASSERT_TRUE(system.DropItem(world, owner, 0, dropPosition));
    EXPECT_FALSE(system.DropItem(world, owner, 0, dropPosition));
    EXPECT_EQ(CountOccupiedSlots(*inventory), 0u);
    EXPECT_EQ(world.GetEntityCount(), entityCountBefore + 3);
    EXPECT_FLOAT_EQ(stats->CarryWeight, 0.0f);
}

TEST(Demo001InventoryTests, SerializerRoundTripInventoryStatsAndPickupNode)
{
    World source;
    const auto owner = MakePlayer(source, 45.0f);
    auto& inventory = *source.GetComponent<InventoryComponent>(owner);
    auto& stats = *source.GetComponent<CharacterStatsComponent>(owner);
    stats.Health = 82.5f;
    stats.MaxHealth = 120.0f;
    stats.Stamina = 61.25f;
    stats.Hunger = 70.0f;
    stats.Thirst = 55.5f;
    stats.MovementSpeed = 6.25f;
    stats.CarryWeight = 3.75f;
    stats.Enabled = false;
    inventory.Enabled = false;
    inventory.Slots[0] = InventoryItem{ "apple", "\u82f9\u679c", "\u63cf\u8ff0", "Food",
        "Demo001/Textures/Icon_Apple.png", 4, 0.2f };
    inventory.Slots[7] = InventoryItem{ "key_manor", "\u5e84\u56ed\u94a5\u5305", "", "Key",
        "Demo001/Textures/Icon_Key.png", 1, 0.05f };

    auto pickup = source.CreateEntity("Pickup_apple");
    auto& transform = source.AddComponent<TransformComponent>(pickup.GetId());
    transform.Position = { 1.0f, 2.0f, 3.0f };
    transform.RefreshLocal();
    auto& interaction = source.AddComponent<InteractionComponent>(pickup.GetId());
    interaction.Kind = InteractionKind::PickupItem;
    interaction.Payload = "apple";
    interaction.Prompt = "E: \u62fe\u53d6 \u82f9\u679c";
    interaction.MaxDistance = 2.5f;

    std::string json;
    std::string error;
    ASSERT_TRUE(SceneSerializer::SaveToString(source, nullptr, "Demo001", json, error)) << error;
    World restored;
    ASSERT_TRUE(SceneSerializer::LoadFromString(restored, nullptr, json, error)) << error;
    ASSERT_EQ(restored.GetEntityCount(), source.GetEntityCount());

    const auto restoredOwner = restored.FindEntityByName("Player").GetId();
    const auto* restoredInventory = restored.GetComponent<InventoryComponent>(restoredOwner);
    const auto* restoredStats = restored.GetComponent<CharacterStatsComponent>(restoredOwner);
    ASSERT_NE(restoredInventory, nullptr);
    ASSERT_NE(restoredStats, nullptr);

    EXPECT_FLOAT_EQ(restoredInventory->MaxCarryWeight, 45.0f);
    EXPECT_FALSE(restoredInventory->Enabled);
    for (std::size_t i = 0; i < InventoryComponent::kSlotCount; ++i)
    {
        const auto& a = inventory.Slots[i];
        const auto& b = restoredInventory->Slots[i];
        EXPECT_EQ(a.Id, b.Id) << i;
        EXPECT_EQ(a.Name, b.Name) << i;
        EXPECT_EQ(a.Description, b.Description) << i;
        EXPECT_EQ(a.Category, b.Category) << i;
        EXPECT_EQ(a.IconPath, b.IconPath) << i;
        EXPECT_EQ(a.Count, b.Count) << i;
        EXPECT_FLOAT_EQ(a.Weight, b.Weight) << i;
    }
    EXPECT_FLOAT_EQ(restoredStats->Health, 82.5f);
    EXPECT_FLOAT_EQ(restoredStats->MaxHealth, 120.0f);
    EXPECT_FLOAT_EQ(restoredStats->Stamina, 61.25f);
    EXPECT_FLOAT_EQ(restoredStats->Hunger, 70.0f);
    EXPECT_FLOAT_EQ(restoredStats->Thirst, 55.5f);
    EXPECT_FLOAT_EQ(restoredStats->MovementSpeed, 6.25f);
    EXPECT_FLOAT_EQ(restoredStats->CarryWeight, 3.75f);
    EXPECT_FALSE(restoredStats->Enabled);

    const auto restoredPickup = restored.FindEntityByName("Pickup_apple").GetId();
    const auto* restoredInteraction = restored.GetComponent<InteractionComponent>(restoredPickup);
    ASSERT_NE(restoredInteraction, nullptr);
    EXPECT_EQ(restoredInteraction->Kind, InteractionKind::PickupItem);
    EXPECT_EQ(restoredInteraction->Payload, "apple");
    EXPECT_EQ(restoredInteraction->Prompt, "E: \u62fe\u53d6 \u82f9\u679c");
    EXPECT_FLOAT_EQ(restoredInteraction->MaxDistance, 2.5f);

    InventorySystem system;
    EXPECT_FLOAT_EQ(system.ComputeCarryWeight(*restoredInventory), 0.85f);
}

TEST(Demo001InventoryTests, UseConsumableRestoresHungerAndDecrementsSlot)
{
    InventorySystem system;
    World world;
    const auto owner = MakePlayer(world);
    auto* inventory = world.GetComponent<InventoryComponent>(owner);
    auto* stats = world.GetComponent<CharacterStatsComponent>(owner);
    stats->Hunger = 40.0f;

    ASSERT_TRUE(system.AddItem(world, owner, "apple", 2));
    ASSERT_TRUE(system.AddItem(world, owner, "bread", 1));
    ASSERT_TRUE(system.AddItem(world, owner, "herb", 1));
    const float initialWeight = stats->CarryWeight;

    std::string feedback;
    EXPECT_FALSE(system.UseConsumable(world, owner, 99, &feedback));
    EXPECT_FALSE(system.UseConsumable(world, owner, 2, &feedback)); // herb is Material
    EXPECT_FALSE(feedback.empty());

    const uint32_t appleSlot = inventory->Slots[0].Id == "apple" ? 0u : 1u;
    EXPECT_TRUE(system.UseConsumable(world, owner, appleSlot, &feedback));
    EXPECT_FALSE(feedback.empty());
    EXPECT_EQ(inventory->Slots[appleSlot].Count, 1u);
    EXPECT_NEAR(stats->Hunger, 58.0f, 1.0e-5f);
    EXPECT_NEAR(stats->CarryWeight, initialWeight - 0.15f, 1.0e-5f);

    const uint32_t breadSlot = inventory->Slots[0].Id == "bread" ? 0u : 1u;
    EXPECT_TRUE(system.UseConsumable(world, owner, breadSlot, nullptr));
    EXPECT_EQ(inventory->Slots[breadSlot].Count, 0u);
    EXPECT_TRUE(inventory->Slots[breadSlot].Id.empty());
    EXPECT_NEAR(stats->Hunger, 90.0f, 1.0e-5f);

    EXPECT_TRUE(system.UseConsumable(world, owner, appleSlot, nullptr));
    EXPECT_EQ(inventory->Slots[appleSlot].Count, 0u);
    EXPECT_NEAR(stats->Hunger, 100.0f, 1.0e-5f);
    EXPECT_FALSE(system.UseConsumable(world, owner, appleSlot, nullptr));
}

TEST(Demo001InventoryTests, SerializerRoundTripHarvestAndDrinkWaterNodes)
{
    World source;
    const auto player = source.CreateEntity("Player");
    const auto harvest = source.CreateEntity("HerbNode");
    auto& h = source.AddComponent<InteractionComponent>(harvest.GetId());
    h.Kind = InteractionKind::Harvest;
    h.Payload = "herb";
    h.Prompt = "E: \u91c7\u6458\u836f\u8349";
    h.CooldownSeconds = 4.25f;
    h.CooldownDuration = 12.0f;
    h.MaxDistance = 2.8f;
    const auto water = source.CreateEntity("CreekWater");
    auto& w = source.AddComponent<InteractionComponent>(water.GetId());
    w.Kind = InteractionKind::DrinkWater;
    w.Prompt = "E: \u6eaa\u8fb9\u996e\u6c34";
    w.MaxDistance = 4.0f;

    std::string json, error;
    ASSERT_TRUE(SceneSerializer::SaveToString(source, nullptr, "Demo001", json, error)) << error;
    World restored;
    ASSERT_TRUE(SceneSerializer::LoadFromString(restored, nullptr, json, error)) << error;

    const auto* rh = restored.GetComponent<InteractionComponent>(
        restored.FindEntityByName("HerbNode").GetId());
    ASSERT_NE(rh, nullptr);
    EXPECT_EQ(rh->Kind, InteractionKind::Harvest);
    EXPECT_EQ(rh->Payload, "herb");
    EXPECT_FLOAT_EQ(rh->CooldownSeconds, 4.25f);
    EXPECT_FLOAT_EQ(rh->CooldownDuration, 12.0f);
    EXPECT_FLOAT_EQ(rh->MaxDistance, 2.8f);

    const auto* rw = restored.GetComponent<InteractionComponent>(
        restored.FindEntityByName("CreekWater").GetId());
    ASSERT_NE(rw, nullptr);
    EXPECT_EQ(rw->Kind, InteractionKind::DrinkWater);
    EXPECT_FLOAT_EQ(rw->MaxDistance, 4.0f);
}

} // namespace
