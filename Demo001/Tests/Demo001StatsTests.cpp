#include <gtest/gtest.h>

#include <string>

#include "Gameplay/Character/CharacterStatsSystem.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using Aether::Gameplay::CharacterStatsSystem;
using Aether::Gameplay::InventorySystem;
using Aether::Gameplay::StatsUpdateContext;
using Aether::Scene::CharacterComponent;
using Aether::Scene::CharacterStatsComponent;
using Aether::Scene::InventoryComponent;
using Aether::Scene::Serialization::SceneSerializer;
using Aether::Scene::World;

Aether::Scene::EntityId MakeActor(World& world)
{
    auto entity = world.CreateEntity("Player");
    auto& character = world.AddComponent<CharacterComponent>(entity.GetId());
    character.Mode = CharacterComponent::ControlMode::Character;
    character.State = CharacterComponent::MovementState::Idle;
    character.WalkSpeed = 3.5f;
    character.RunSpeed = 7.0f;
    world.AddComponent<CharacterStatsComponent>(entity.GetId());
    world.AddComponent<InventoryComponent>(entity.GetId());
    return entity.GetId();
}

TEST(Demo001StatsTests, SprintingDrainsStaminaAndRestRecovers)
{
    CharacterStatsSystem system;
    World world;
    const auto owner = MakeActor(world);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(owner);

    system.Update(world, owner, StatsUpdateContext{ 0.5f, true, true, 1.0f });
    EXPECT_NEAR(stats->Stamina,
                100.0f - 0.5f * CharacterStatsSystem::kStaminaDrainPerSecond, 1.0e-4f);
    EXPECT_NEAR(stats->Hunger, 100.0f - 0.5f * CharacterStatsSystem::kHungerDrainPerSecond, 1.0e-4f);
    EXPECT_NEAR(stats->Thirst, 100.0f - 0.5f * CharacterStatsSystem::kThirstDrainPerSecond, 1.0e-4f);

    const float afterSprint = stats->Stamina;
    system.Update(world, owner, StatsUpdateContext{ 0.25f, true, false, 1.0f });
    EXPECT_NEAR(stats->Stamina,
                afterSprint + 0.25f * CharacterStatsSystem::kStaminaRegenPerSecond, 1.0e-4f);

    system.Update(world, owner, StatsUpdateContext{ 0.25f, false, true, 1.0f });
    EXPECT_GT(stats->Stamina, afterSprint + 0.25f * CharacterStatsSystem::kStaminaRegenPerSecond);
}

TEST(Demo001StatsTests, HungerAndThirstDecayScaleWithExternalDrainScale)
{
    CharacterStatsSystem system;
    World world;
    const auto owner = MakeActor(world);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(owner);

    system.Update(world, owner, StatsUpdateContext{ 2.0f, false, true, 2.0f });
    EXPECT_NEAR(stats->Hunger,
                100.0f - 2.0f * 2.0f * CharacterStatsSystem::kHungerDrainPerSecond, 1.0e-4f);
    EXPECT_NEAR(stats->Thirst,
                100.0f - 2.0f * 2.0f * CharacterStatsSystem::kThirstDrainPerSecond, 1.0e-4f);

    const float hunger = stats->Hunger;
    const float thirst = stats->Thirst;
    system.Update(world, owner, StatsUpdateContext{ 1.0f, false, false, 0.0f });
    EXPECT_FLOAT_EQ(stats->Hunger, hunger);
    EXPECT_FLOAT_EQ(stats->Thirst, thirst);
}

TEST(Demo001StatsTests, AllStatsClampToZeroAndMax)
{
    CharacterStatsSystem system;
    World world;
    const auto owner = MakeActor(world);
    auto* stats = world.GetComponent<CharacterStatsComponent>(owner);
    stats->Health = 150.0f;
    stats->MaxHealth = 100.0f;
    stats->Stamina = 5.0f;
    stats->Hunger = 0.5f;
    stats->Thirst = 0.5f;

    // M8-04: starvation and dehydration now drain Health; 150 - 5*10 = 100
    // still clamps to MaxHealth on the first long step.
    system.Update(world, owner, StatsUpdateContext{ 10.0f, true, true, 3.0f });
    EXPECT_FLOAT_EQ(stats->Health, stats->MaxHealth);
    EXPECT_FLOAT_EQ(stats->Stamina, 0.0f);
    EXPECT_FLOAT_EQ(stats->Hunger, 0.0f);
    EXPECT_FLOAT_EQ(stats->Thirst, 0.0f);

    // Continued depletion with zero Hunger/Thirst drains Health to zero.
    system.Update(world, owner, StatsUpdateContext{ 100.0f, false, false, 0.0f });
    EXPECT_FLOAT_EQ(stats->Stamina, stats->MaxStamina);
    EXPECT_FLOAT_EQ(stats->Health, 0.0f);

    system.Update(world, owner, StatsUpdateContext{ -2.0f, true, true, 1.0f });
    EXPECT_FLOAT_EQ(stats->Stamina, stats->MaxStamina);
}

TEST(Demo001StatsTests, MovementSpeedSyncsFromCharacterComponent)
{
    CharacterStatsSystem system;
    World world;
    const auto owner = MakeActor(world);
    auto* character = world.GetComponent<CharacterComponent>(owner);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(owner);
    character->WalkSpeed = 2.75f;
    character->RunSpeed = 6.5f;

    system.Update(world, owner, StatsUpdateContext{ 0.016f, false, true, 1.0f });
    EXPECT_FLOAT_EQ(stats->MovementSpeed, 2.75f);

    system.Update(world, owner, StatsUpdateContext{ 0.016f, true, true, 1.0f });
    EXPECT_FLOAT_EQ(stats->MovementSpeed, 6.5f);

    system.Update(world, owner, StatsUpdateContext{ 0.016f, true, false, 1.0f });
    EXPECT_FLOAT_EQ(stats->MovementSpeed, 2.75f);

    character->State = CharacterComponent::MovementState::Run;
    system.Update(world, owner, StatsUpdateContext{ 0.016f, false, true, 1.0f });
    EXPECT_FLOAT_EQ(stats->MovementSpeed, 6.5f);

    character->State = CharacterComponent::MovementState::Walk;
    character->WalkSpeed = 4.0f;
    system.Update(world, owner, StatsUpdateContext{ 0.016f, false, true, 1.0f });
    EXPECT_FLOAT_EQ(stats->MovementSpeed, 4.0f);
}

TEST(Demo001StatsTests, CarryWeightMirrorTracksInventoryChanges)
{
    CharacterStatsSystem statsSystem;
    InventorySystem inventorySystem;
    World world;
    const auto owner = MakeActor(world);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(owner);
    const float appleWeight = inventorySystem.FindDef("apple")->Weight;
    ASSERT_GT(appleWeight, 0.0f);

    ASSERT_TRUE(inventorySystem.AddItem(world, owner, "apple", 2));
    EXPECT_FLOAT_EQ(stats->CarryWeight, 2.0f * appleWeight);
    statsSystem.Update(world, owner, StatsUpdateContext{ 0.1f, false, false, 1.0f });
    EXPECT_FLOAT_EQ(stats->CarryWeight, 2.0f * appleWeight);

    ASSERT_TRUE(inventorySystem.RemoveItem(world, owner, "apple", 1));
    EXPECT_FLOAT_EQ(stats->CarryWeight, appleWeight);
    statsSystem.Update(world, owner, StatsUpdateContext{ 0.1f, false, false, 1.0f });
    EXPECT_FLOAT_EQ(stats->CarryWeight, appleWeight);
}

TEST(Demo001StatsTests, SerializerRoundTripStatsNodeAndContinuedUpdate)
{
    World source;
    const auto owner = MakeActor(source);
    auto* stats = source.GetComponent<CharacterStatsComponent>(owner);
    stats->Health = 75.0f;
    stats->MaxHealth = 125.0f;
    stats->Stamina = 48.5f;
    stats->MaxStamina = 90.0f;
    stats->Hunger = 63.25f;
    stats->MaxHunger = 110.0f;
    stats->Thirst = 42.75f;
    stats->MaxThirst = 95.0f;
    stats->MovementSpeed = 6.5f;
    stats->CarryWeight = 12.25f;
    stats->Enabled = true;

    std::string json;
    std::string error;
    ASSERT_TRUE(SceneSerializer::SaveToString(source, nullptr, "Demo001", json, error)) << error;
    World restored;
    ASSERT_TRUE(SceneSerializer::LoadFromString(restored, nullptr, json, error)) << error;

    const auto restoredOwner = restored.FindEntityByName("Player").GetId();
    const auto* restoredStats = restored.GetComponent<CharacterStatsComponent>(restoredOwner);
    ASSERT_NE(restoredStats, nullptr);
    EXPECT_FLOAT_EQ(restoredStats->Health, 75.0f);
    EXPECT_FLOAT_EQ(restoredStats->MaxHealth, 125.0f);
    EXPECT_FLOAT_EQ(restoredStats->Stamina, 48.5f);
    EXPECT_FLOAT_EQ(restoredStats->MaxStamina, 90.0f);
    EXPECT_FLOAT_EQ(restoredStats->Hunger, 63.25f);
    EXPECT_FLOAT_EQ(restoredStats->MaxHunger, 110.0f);
    EXPECT_FLOAT_EQ(restoredStats->Thirst, 42.75f);
    EXPECT_FLOAT_EQ(restoredStats->MaxThirst, 95.0f);
    EXPECT_FLOAT_EQ(restoredStats->MovementSpeed, 6.5f);
    EXPECT_FLOAT_EQ(restoredStats->CarryWeight, 12.25f);
    EXPECT_TRUE(restoredStats->Enabled);
    EXPECT_NE(restored.GetComponent<CharacterComponent>(restoredOwner), nullptr);
    EXPECT_NE(restored.GetComponent<InventoryComponent>(restoredOwner), nullptr);

    CharacterStatsSystem system;
    system.Update(restored, restoredOwner, StatsUpdateContext{ 0.5f, true, true, 2.0f });
    EXPECT_NEAR(restoredStats->Stamina,
                48.5f - 0.5f * CharacterStatsSystem::kStaminaDrainPerSecond, 1.0e-4f);
    EXPECT_NEAR(restoredStats->Hunger,
                63.25f - 0.5f * 2.0f * CharacterStatsSystem::kHungerDrainPerSecond, 1.0e-4f);
    EXPECT_FLOAT_EQ(restoredStats->MovementSpeed, 7.0f);
}

} // namespace
