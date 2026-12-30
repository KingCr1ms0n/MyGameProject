#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Core/FileSystem/FileSystem.h"
#include "Demo001/Source/UI/DemoUI.h"
#include "Demo001/Source/UI/UiDataBinding.h"
#include "Gameplay/Character/CharacterStatsSystem.h"
#include "Gameplay/Crafting/CraftingSystem.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Gameplay/Save/SaveGameSystem.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/GameTimeComponent.h"
#include "Scene/Component/InteractionComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using Aether::Demo001::DemoUI;
using Aether::Demo001::UiDataBinding;
using Aether::Gameplay::CharacterStatsSystem;
using Aether::Gameplay::CraftingSystem;
using Aether::Gameplay::InventoryItemDef;
using Aether::Gameplay::InventorySystem;
using Aether::Gameplay::SaveGameData;
using Aether::Gameplay::SaveGameSystem;
using Aether::Gameplay::StatsUpdateContext;
using Aether::Scene::CharacterComponent;
using Aether::Scene::CharacterStatsComponent;
using Aether::Scene::GameTimeComponent;
using Aether::Scene::InteractionComponent;
using Aether::Scene::InteractionKind;
using Aether::Scene::InventoryComponent;
using Aether::Scene::TransformComponent;
using Aether::Scene::World;

Aether::Scene::EntityId MakePlayer(World& world, float maxCarryWeight = 60.0f)
{
    const auto entity = world.CreateEntity("Player");
    auto& character = world.AddComponent<CharacterComponent>(entity.GetId());
    character.Mode = CharacterComponent::ControlMode::Character;
    character.WalkSpeed = 3.5f;
    character.RunSpeed = 7.0f;
    world.AddComponent<CharacterStatsComponent>(entity.GetId());
    auto& inventory = world.AddComponent<InventoryComponent>(entity.GetId());
    inventory.MaxCarryWeight = maxCarryWeight;
    world.AddComponent<GameTimeComponent>(entity.GetId());
    auto& transform = world.AddComponent<TransformComponent>(entity.GetId());
    transform.Position = { 1.0f, 2.0f, 3.0f };
    transform.RefreshLocal();
    return entity.GetId();
}

uint32_t CountItem(const InventoryComponent& inventory, const std::string& id)
{
    uint32_t total = 0u;
    for (const auto& slot : inventory.Slots)
    {
        if (slot.Id == id) total += slot.Count;
    }
    return total;
}

TEST(Demo001SurvivalTests, SprintExhaustionForcesWalkUntilRecoveryThreshold)
{
    CharacterStatsSystem system;
    World world;
    const auto player = MakePlayer(world);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(player);
    const auto* character = world.GetComponent<CharacterComponent>(player);

    // Sprint until stamina hits zero.
    int steps = 0;
    while (stats->Stamina > 0.0f && steps < 40)
    {
        system.Update(world, player, StatsUpdateContext{ 0.5f, true, true, 1.0f });
        ++steps;
    }
    ASSERT_FLOAT_EQ(stats->Stamina, 0.0f);
    EXPECT_TRUE(stats->SprintExhausted);
    EXPECT_FLOAT_EQ(stats->MovementSpeed, character->WalkSpeed);

    // Still holding Shift: stamina regenerates but sprint stays blocked below
    // the resume threshold, so no run/walk oscillation occurs.
    for (int i = 0; i < 3; ++i)
    {
        system.Update(world, player, StatsUpdateContext{ 0.5f, true, true, 1.0f });
    }
    EXPECT_NEAR(stats->Stamina, 18.0f, 1.0e-4f);
    EXPECT_TRUE(stats->SprintExhausted);
    EXPECT_FLOAT_EQ(stats->MovementSpeed, character->WalkSpeed);

    // Two more recovery steps bring Stamina to 30; latch clears at the start of
    // the following update, which then resumes sprinting (30 - 9 = 21).
    for (int i = 0; i < 2; ++i)
    {
        system.Update(world, player, StatsUpdateContext{ 0.5f, true, true, 1.0f });
        EXPECT_TRUE(stats->SprintExhausted);
        EXPECT_FLOAT_EQ(stats->MovementSpeed, character->WalkSpeed);
    }
    EXPECT_NEAR(stats->Stamina, 30.0f, 1.0e-4f);
    system.Update(world, player, StatsUpdateContext{ 0.5f, true, true, 1.0f });
    EXPECT_FALSE(stats->SprintExhausted);
    EXPECT_FLOAT_EQ(stats->MovementSpeed, character->RunSpeed);
    EXPECT_NEAR(stats->Stamina, 21.0f, 1.0e-4f);
}

TEST(Demo001SurvivalTests, CarryWeightScalesMovementSpeedAndFlagsHudWarning)
{
    CharacterStatsSystem system;
    InventorySystem items;
    World world;
    const auto player = MakePlayer(world);
    const auto* stats = world.GetComponent<CharacterStatsComponent>(player);
    const auto* character = world.GetComponent<CharacterComponent>(player);

    DemoUI ui;
    ui.BindData(&world, player, nullptr, &items);
    auto hud = ui.GetDataBinding().ReadHud();
    EXPECT_FALSE(hud.CarryPenalty);
    EXPECT_FLOAT_EQ(CharacterStatsSystem::CarrySpeedFactor(0.0f, 60.0f), 1.0f);
    EXPECT_FLOAT_EQ(CharacterStatsSystem::CarrySpeedFactor(42.0f, 60.0f), 1.0f);
    EXPECT_FLOAT_EQ(CharacterStatsSystem::CarrySpeedFactor(60.0f, 60.0f),
                    CharacterStatsSystem::kMinCarrySpeedFactor);
    EXPECT_FLOAT_EQ(CharacterStatsSystem::CarrySpeedFactor(75.0f, 60.0f),
                    CharacterStatsSystem::kMinCarrySpeedFactor);

    // 42 x stone (1.2 kg) = 50.4 kg -> above the 70% (42 kg) threshold.
    ASSERT_TRUE(items.AddItem(world, player, "stone", 42));
    system.Update(world, player, StatsUpdateContext{ 0.016f, false, true, 1.0f });
    EXPECT_NEAR(stats->CarryWeight, 50.4f, 1.0e-4f);
    const float expectedFactor = 1.0f -
        ((50.4f / 60.0f - 0.70f) / 0.30f) * (1.0f - CharacterStatsSystem::kMinCarrySpeedFactor);
    EXPECT_NEAR(stats->MovementSpeed, character->WalkSpeed * expectedFactor, 1.0e-4f);
    hud = ui.GetDataBinding().ReadHud();
    EXPECT_TRUE(hud.CarryPenalty);
    EXPECT_LT(hud.MovementSpeed, character->WalkSpeed);

    // Dropping back under the threshold restores full speed and clears warning.
    while (stats->CarryWeight > 42.0f)
    {
        ASSERT_TRUE(items.RemoveItem(world, player, "stone", 1));
    }
    system.Update(world, player, StatsUpdateContext{ 0.016f, false, true, 1.0f });
    EXPECT_FLOAT_EQ(stats->MovementSpeed, character->WalkSpeed);
    EXPECT_FALSE(ui.GetDataBinding().ReadHud().CarryPenalty);
}

TEST(Demo001SurvivalTests, LowStatsDrainHealthAndDeathResetRestoresFullVitals)
{
    CharacterStatsSystem system;
    InventorySystem items;
    World world;
    const auto player = MakePlayer(world);
    auto* stats = world.GetComponent<CharacterStatsComponent>(player);
    stats->Hunger = 0.0f;
    stats->Thirst = 50.0f;

    system.Update(world, player, StatsUpdateContext{ 2.0f, false, false, 1.0f });
    EXPECT_NEAR(stats->Health, 95.0f, 1.0e-4f);
    EXPECT_NEAR(stats->Thirst, 48.2f, 1.0e-4f);

    stats->Thirst = 0.0f;
    system.Update(world, player, StatsUpdateContext{ 2.0f, false, false, 1.0f });
    EXPECT_NEAR(stats->Health, 85.0f, 1.0e-4f);

    ASSERT_TRUE(items.AddItem(world, player, "bread", 1));
    uint32_t breadSlot = 99u;
    for (uint32_t i = 0; i < InventoryComponent::kSlotCount; ++i)
    {
        if (world.GetComponent<InventoryComponent>(player)->Slots[i].Id == "bread")
            breadSlot = i;
    }
    ASSERT_TRUE(items.UseConsumable(world, player, breadSlot));
    EXPECT_NEAR(stats->Hunger, 32.0f, 1.0e-4f);
    system.Update(world, player, StatsUpdateContext{ 2.0f, false, false, 1.0f });
    EXPECT_NEAR(stats->Health, 80.0f, 1.0e-4f); // only dehydration remains

    DemoUI ui;
    ui.BindData(&world, player, nullptr, &items);
    EXPECT_FALSE(ui.IsDead());
    stats->Health = 0.0f;
    EXPECT_TRUE(ui.IsDead());
    EXPECT_TRUE(ui.GetDataBinding().ReadHud().Starving == false);
    EXPECT_TRUE(ui.GetDataBinding().ReadHud().Dehydrated);

    int resets = 0;
    ui.GetDataBinding().SetDeathResetCallback([&]()
    {
        ++resets;
        CharacterStatsSystem::ResetForNewGame(world, player);
        items.ClearInventory(world, player);
    });
    ui.GetDataBinding().ResetAfterDeath();
    EXPECT_EQ(resets, 1);
    EXPECT_FALSE(ui.IsDead());
    EXPECT_FLOAT_EQ(stats->Health, stats->MaxHealth);
    EXPECT_FLOAT_EQ(stats->Stamina, stats->MaxStamina);
    EXPECT_FLOAT_EQ(stats->Hunger, stats->MaxHunger);
    EXPECT_FLOAT_EQ(stats->Thirst, stats->MaxThirst);
    EXPECT_FALSE(stats->SprintExhausted);
    EXPECT_FLOAT_EQ(stats->CarryWeight, 0.0f);
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "bread"), 0u);
}

TEST(Demo001SurvivalTests, CraftingRecipesConsumeMaterialsAndEnforceInventoryRules)
{
    CraftingSystem crafting;
    InventorySystem items;
    World world;
    const auto player = MakePlayer(world);
    ASSERT_GE(crafting.GetRecipes().size(), 2u);
    EXPECT_NE(crafting.FindRecipe("trail_ration"), nullptr);
    EXPECT_NE(crafting.FindRecipe("improvised_tool"), nullptr);
    EXPECT_NE(crafting.FindRecipe("herbal_tonic"), nullptr);

    std::string feedback;
    EXPECT_FALSE(crafting.Craft(world, player, items, "trail_ration", &feedback));
    EXPECT_NE(feedback.find("\u6750\u6599"), std::string::npos);

    ASSERT_TRUE(items.AddItem(world, player, "berry", 2));
    ASSERT_TRUE(items.AddItem(world, player, "herb", 1));
    const float weightBefore = world.GetComponent<CharacterStatsComponent>(player)->CarryWeight;
    ASSERT_TRUE(crafting.Craft(world, player, items, "trail_ration", &feedback));
    EXPECT_FALSE(feedback.empty());
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "berry"), 0u);
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "herb"), 0u);
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "trail_ration"), 1u);
    EXPECT_FLOAT_EQ(weightBefore, 2u * 0.05f + 0.08f);
    EXPECT_NEAR(world.GetComponent<CharacterStatsComponent>(player)->CarryWeight,
                0.15f, 1.0e-5f);

    ASSERT_TRUE(items.AddItem(world, player, "wood", 2));
    ASSERT_TRUE(items.AddItem(world, player, "stone", 1));
    ASSERT_TRUE(crafting.Craft(world, player, items, "improvised_tool", nullptr));
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "wood"), 0u);
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "stone"), 0u);
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "improvised_tool"), 1u);

    // Overweight rejection must be atomic: ingredients stay intact.
    World heavyWorld;
    const auto heavyPlayer = MakePlayer(heavyWorld, 5.0f);
    ASSERT_TRUE(items.AddItem(heavyWorld, heavyPlayer, "stone", 1)); // 1.2 kg
    ASSERT_TRUE(items.AddItem(heavyWorld, heavyPlayer, "wood", 2));  // 3.0 kg
    // Custom output pushes the resulting carry weight past MaxCarryWeight.
    InventoryItemDef heavyDef;
    heavyDef.Id = "anvil";
    heavyDef.Name = "\u94c1\u7805";
    heavyDef.Category = "Tool";
    heavyDef.IconPath = "Demo001/Textures/Icon_Stone.png";
    heavyDef.Weight = 3.0f;
    heavyDef.StackLimit = 1;
    items.RegisterItemDef(heavyDef);
    crafting.RegisterRecipe({ "heavy_anvil", "\u91cd\u914d\u65b9", "",
        { { "stone", 1u } }, "anvil", 1u });
    EXPECT_FALSE(crafting.CanCraft(heavyWorld, heavyPlayer, items, "heavy_anvil", &feedback));
    EXPECT_FALSE(crafting.Craft(heavyWorld, heavyPlayer, items, "heavy_anvil", &feedback));
    EXPECT_EQ(CountItem(*heavyWorld.GetComponent<InventoryComponent>(heavyPlayer), "stone"), 1u);
    EXPECT_EQ(CountItem(*heavyWorld.GetComponent<InventoryComponent>(heavyPlayer), "anvil"), 0u);
}

TEST(Demo001SurvivalTests, CraftedConsumablesRestoreHungerAndThirst)
{
    CraftingSystem crafting;
    InventorySystem items;
    World world;
    const auto player = MakePlayer(world);
    auto* stats = world.GetComponent<CharacterStatsComponent>(player);

    ASSERT_TRUE(items.AddItem(world, player, "herb", 2));
    ASSERT_TRUE(items.AddItem(world, player, "berry", 1));
    ASSERT_TRUE(crafting.Craft(world, player, items, "herbal_tonic", nullptr));

    stats->Hunger = 40.0f;
    stats->Thirst = 30.0f;
    uint32_t tonicSlot = 99u;
    for (uint32_t i = 0; i < InventoryComponent::kSlotCount; ++i)
    {
        if (world.GetComponent<InventoryComponent>(player)->Slots[i].Id == "herbal_tonic")
            tonicSlot = i;
    }
    ASSERT_LT(tonicSlot, InventoryComponent::kSlotCount);
    std::string feedback;
    ASSERT_TRUE(items.UseConsumable(world, player, tonicSlot, &feedback));
    EXPECT_NEAR(stats->Hunger, 50.0f, 1.0e-5f);
    EXPECT_NEAR(stats->Thirst, 65.0f, 1.0e-5f);
    EXPECT_FALSE(feedback.empty());
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "herbal_tonic"), 0u);
}

TEST(Demo001SurvivalTests, SaveGameRoundTripPreservesSurvivalAndInteractionState)
{
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "AetherM804SaveTests";
    std::filesystem::create_directories(dir);
    SaveGameSystem saves(dir);

    World world;
    const auto player = MakePlayer(world);
    auto* stats = world.GetComponent<CharacterStatsComponent>(player);
    stats->Health = 62.0f;
    stats->Stamina = 18.0f;
    stats->SprintExhausted = true;
    stats->Hunger = 24.0f;
    stats->Thirst = 31.0f;
    InventorySystem items;
    ASSERT_TRUE(items.AddItem(world, player, "trail_ration", 2));
    ASSERT_TRUE(items.AddItem(world, player, "improvised_tool", 1));
    stats->CarryWeight = items.SyncCarryWeight(world, player);

    const auto door = world.CreateEntity("ManorFrontDoor").GetId();
    auto& doorInteraction = world.AddComponent<InteractionComponent>(door);
    doorInteraction.Kind = InteractionKind::ToggleDoor;
    doorInteraction.DoorOpen = true;
    auto& doorTransform = world.AddComponent<TransformComponent>(door);
    doorTransform.Rotation.Y = 1.5707963f;
    doorTransform.RefreshLocal();
    const auto herb = world.CreateEntity("Flower_0").GetId();
    auto& herbInteraction = world.AddComponent<InteractionComponent>(herb);
    herbInteraction.Kind = InteractionKind::Harvest;
    herbInteraction.CooldownSeconds = 7.5f;

    ASSERT_TRUE(saves.Save("survival_slot",
        SaveGameSystem::CaptureFromWorld(world, player)));
    SaveGameData loaded;
    ASSERT_TRUE(saves.Load("survival_slot", loaded));
    EXPECT_GE(loaded.Version, 1.2f);
    EXPECT_TRUE(loaded.Stats.SprintExhausted);
    EXPECT_FLOAT_EQ(loaded.Stats.Health, 62.0f);
    EXPECT_FLOAT_EQ(loaded.Stats.CarryWeight, 1.5f);
    EXPECT_EQ(loaded.Interactions.size(), 2u);

    World restored;
    const auto restoredPlayer = MakePlayer(restored);
    // The restored scene already contains the door / harvest entities.
    const auto restoredDoor = restored.CreateEntity("ManorFrontDoor").GetId();
    restored.AddComponent<InteractionComponent>(restoredDoor);
    restored.AddComponent<TransformComponent>(restoredDoor);
    const auto restoredHerb = restored.CreateEntity("Flower_0").GetId();
    restored.AddComponent<InteractionComponent>(restoredHerb);
    SaveGameSystem::ApplyToWorld(restored, restoredPlayer, loaded);
    const auto* rs = restored.GetComponent<CharacterStatsComponent>(restoredPlayer);
    EXPECT_TRUE(rs->SprintExhausted);
    EXPECT_FLOAT_EQ(rs->Health, 62.0f);
    EXPECT_FLOAT_EQ(rs->Stamina, 18.0f);
    EXPECT_FLOAT_EQ(rs->Hunger, 24.0f);
    EXPECT_FLOAT_EQ(rs->Thirst, 31.0f);
    EXPECT_FLOAT_EQ(rs->CarryWeight, 1.5f);
    const auto* ri = restored.GetComponent<InventoryComponent>(restoredPlayer);
    EXPECT_EQ(CountItem(*ri, "trail_ration"), 2u);
    EXPECT_EQ(CountItem(*ri, "improvised_tool"), 1u);
    const auto* rd = restored.GetComponent<InteractionComponent>(
        restored.FindEntityByName("ManorFrontDoor").GetId());
    ASSERT_NE(rd, nullptr);
    EXPECT_TRUE(rd->DoorOpen);
    const auto* rh = restored.GetComponent<InteractionComponent>(
        restored.FindEntityByName("Flower_0").GetId());
    ASSERT_NE(rh, nullptr);
    EXPECT_FLOAT_EQ(rh->CooldownSeconds, 7.5f);

    // Schema 1.1 save remains readable (sprintExhausted defaults to false).
    const std::string legacy =
        "{\n  \"version\": 1.1,\n  \"time\": { \"year\": 2026, \"month\": 12, "
        "\"day\": 30, \"hour\": 9, \"minute\": 0, \"second\": 0 },\n"
        "  \"stats\": { \"health\": 88.0 },\n  \"hasPlayer\": false\n}\n";
    const std::vector<uint8_t> bytes(legacy.begin(), legacy.end());
    ASSERT_TRUE(FileSystem::WriteAllBytes(dir / "legacy_1_1.json", bytes));
    SaveGameData legacyData;
    ASSERT_TRUE(saves.Load("legacy_1_1", legacyData));
    EXPECT_FLOAT_EQ(legacyData.Stats.Health, 88.0f);
    EXPECT_FALSE(legacyData.Stats.SprintExhausted);

    EXPECT_TRUE(saves.Delete("survival_slot"));
    EXPECT_FALSE(saves.Exists("survival_slot"));
}

TEST(Demo001SurvivalTests, UiBindingSurvivalFlagsCraftAndCallbacks)
{
    CraftingSystem crafting;
    InventorySystem items;
    World world;
    const auto player = MakePlayer(world);
    auto* stats = world.GetComponent<CharacterStatsComponent>(player);
    DemoUI ui;
    ui.BindData(&world, player, nullptr, &items, &crafting);
    UiDataBinding& binding = ui.GetDataBinding();

    stats->SprintExhausted = true;
    stats->Hunger = 0.0f;
    stats->Thirst = 0.0f;
    stats->Health = 0.0f;
    auto hud = binding.ReadHud();
    EXPECT_TRUE(hud.SprintExhausted);
    EXPECT_TRUE(hud.Starving);
    EXPECT_TRUE(hud.Dehydrated);
    EXPECT_TRUE(hud.Dead);
    EXPECT_TRUE(ui.IsDead());
    EXPECT_TRUE(binding.CraftRecipe("trail_ration") == false); // no materials

    ASSERT_TRUE(items.AddItem(world, player, "berry", 2));
    ASSERT_TRUE(items.AddItem(world, player, "herb", 1));
    EXPECT_TRUE(binding.CraftRecipe("trail_ration"));
    EXPECT_NE(binding.GetLastNotification().find("\u5236\u4f5c"), std::string::npos);
    EXPECT_EQ(CountItem(*world.GetComponent<InventoryComponent>(player), "trail_ration"), 1u);

    int saves = 0, newGames = 0, resets = 0;
    binding.SetSaveCallback([&]() { ++saves; });
    binding.SetNewGameCallback([&]() { ++newGames; });
    binding.SetDeathResetCallback([&]() { ++resets; });
    EXPECT_TRUE(binding.SaveProgress());
    binding.StartNewGame();
    binding.ResetAfterDeath();
    EXPECT_EQ(saves, 1);
    EXPECT_EQ(newGames, 1);
    EXPECT_EQ(resets, 1);
}

} // namespace
