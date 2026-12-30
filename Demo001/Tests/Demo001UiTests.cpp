#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>

#include "Core/Math/Vector3.h"
#include "Demo001/Source/UI/DemoUI.h"
#include "Demo001/Source/UI/UiDataBinding.h"
#include "Gameplay/Interaction/InteractionSystem.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Scene/Camera.h"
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
using Aether::Gameplay::InteractionSystem;
using Aether::Gameplay::InventorySystem;
using Aether::Scene::CharacterStatsComponent;
using Aether::Scene::GameTimeComponent;
using Aether::Scene::InteractionComponent;
using Aether::Scene::InteractionKind;
using Aether::Scene::InventoryComponent;
using Aether::Scene::InventoryItem;
using Aether::Scene::TransformComponent;
using Aether::Scene::World;

Aether::Scene::EntityId MakePlayer(World& world)
{
    const auto entity = world.CreateEntity("Player");
    world.AddComponent<CharacterStatsComponent>(entity.GetId());
    world.AddComponent<GameTimeComponent>(entity.GetId());
    world.AddComponent<InventoryComponent>(entity.GetId());
    auto& transform = world.AddComponent<TransformComponent>(entity.GetId());
    transform.Position = { 6.0f, 0.0f, 18.0f };
    transform.RefreshLocal();
    return entity.GetId();
}

InventoryItem MakeItem(std::string id, std::string name, uint32_t count)
{
    InventoryItem item;
    item.Id = std::move(id);
    item.Name = std::move(name);
    item.Description = "\u6d4b\u8bd5\u63cf\u8ff0";
    item.Category = "Food";
    item.IconPath = "Demo001/Textures/Icon_" + item.Id + ".png";
    item.Count = count;
    item.Weight = 0.25f;
    return item;
}

TEST(Demo001UiTests, ToggleInventoryOnlyChangesUiState)
{
    World world;
    const auto player = MakePlayer(world);
    auto* stats = world.GetComponent<CharacterStatsComponent>(player);
    stats->Health = 72.0f;
    stats->Stamina = 48.0f;
    auto* inventory = world.GetComponent<InventoryComponent>(player);
    inventory->Slots[0] = MakeItem("apple", "\u82f9\u679c", 3);
    auto* time = world.GetComponent<GameTimeComponent>(player);
    time->Hour = 11;

    DemoUI ui; // CPU-only: no Initialize(), no ImGui / GPU context.
    ui.BindData(&world, player, nullptr, nullptr);
    EXPECT_FALSE(ui.IsInventoryOpen());
    EXPECT_FALSE(ui.IsPaused());

    ui.ToggleInventory();
    EXPECT_TRUE(ui.IsInventoryOpen());
    EXPECT_FALSE(ui.IsPaused());
    EXPECT_FLOAT_EQ(stats->Health, 72.0f);
    EXPECT_FLOAT_EQ(stats->Stamina, 48.0f);
    EXPECT_EQ(inventory->Slots[0].Count, 3u);
    EXPECT_EQ(time->Hour, 11);

    ui.ToggleInventory();
    EXPECT_FALSE(ui.IsInventoryOpen());
    EXPECT_EQ(world.GetEntityCount(), 1u); // UI never spawns gameplay entities on toggle
}

TEST(Demo001UiTests, TogglePauseOnlyFlipsGameTimeComponentPaused)
{
    World world;
    const auto player = MakePlayer(world);
    auto* time = world.GetComponent<GameTimeComponent>(player);
    time->Year = 2027;
    time->Hour = 14;
    time->Minute = 30;
    time->Second = 15;
    time->GameSeconds = 12345.5;
    time->TimeScale = 2.0f;
    time->Paused = false;

    DemoUI ui;
    ui.BindData(&world, player, nullptr, nullptr);
    EXPECT_FALSE(ui.IsPaused());

    ui.TogglePause();
    EXPECT_TRUE(ui.IsPaused());
    EXPECT_TRUE(time->Paused);
    EXPECT_EQ(time->Hour, 14);
    EXPECT_DOUBLE_EQ(time->GameSeconds, 12345.5);
    EXPECT_FLOAT_EQ(time->TimeScale, 2.0f);

    ui.TogglePause();
    EXPECT_FALSE(ui.IsPaused());
    EXPECT_FALSE(time->Paused);

    // IsPaused is a live read of the component, never a parallel UI bool.
    time->Paused = true;
    EXPECT_TRUE(ui.IsPaused());
    time->Paused = false;
    EXPECT_FALSE(ui.IsPaused());
}

TEST(Demo001UiTests, HudValuesFollowStatsAndGameTimeComponents)
{
    World world;
    const auto player = MakePlayer(world);
    auto* stats = world.GetComponent<CharacterStatsComponent>(player);
    stats->Health = 63.5f;
    stats->MaxHealth = 120.0f;
    stats->Stamina = 44.0f;
    stats->MaxStamina = 80.0f;
    stats->Hunger = 80.0f;
    stats->Thirst = 20.0f;
    stats->MovementSpeed = 5.5f;
    stats->CarryWeight = 2.25f;
    auto* time = world.GetComponent<GameTimeComponent>(player);
    time->Year = 2027;
    time->Month = 3;
    time->Day = 14;
    time->Hour = 23;
    time->Minute = 45;
    time->Second = 9;
    time->GameSeconds = 987654.0;

    DemoUI ui;
    ui.BindData(&world, player, nullptr, nullptr);
    const UiDataBinding& binding = ui.GetDataBinding();
    UiDataBinding::HudSnapshot hud = binding.ReadHud();
    EXPECT_TRUE(hud.HasStats);
    EXPECT_TRUE(hud.HasTime);
    EXPECT_FLOAT_EQ(hud.Health, 63.5f);
    EXPECT_FLOAT_EQ(hud.MaxHealth, 120.0f);
    EXPECT_FLOAT_EQ(hud.Stamina, 44.0f);
    EXPECT_FLOAT_EQ(hud.Hunger, 80.0f);
    EXPECT_FLOAT_EQ(hud.Thirst, 20.0f);
    EXPECT_FLOAT_EQ(hud.MovementSpeed, 5.5f);
    EXPECT_FLOAT_EQ(hud.CarryWeight, 2.25f);
    EXPECT_FLOAT_EQ(hud.MaxCarryWeight, 60.0f);
    EXPECT_EQ(hud.Year, 2027);
    EXPECT_EQ(hud.Hour, 23);
    EXPECT_EQ(hud.Minute, 45);
    EXPECT_EQ(hud.Second, 9);
    EXPECT_EQ(UiDataBinding::FormatGameTime(hud), "2027-03-14  23:45:09");

    // Mutating the components after BindData must be visible on the next read.
    stats->Health = 12.0f;
    stats->Thirst = 5.0f;
    time->Hour = 4;
    time->Minute = 5;
    time->Second = 9;
    hud = binding.ReadHud();
    EXPECT_FLOAT_EQ(hud.Health, 12.0f);
    EXPECT_FLOAT_EQ(hud.Thirst, 5.0f);
    EXPECT_EQ(UiDataBinding::FormatGameTime(hud), "2027-03-14  04:05:09");
}

TEST(Demo001UiTests, TwentySlotEnumerationMatchesInventoryComponent)
{
    World world;
    const auto player = MakePlayer(world);
    auto* inventory = world.GetComponent<InventoryComponent>(player);
    inventory->Slots[0] = MakeItem("apple", "\u82f9\u679c", 4);
    inventory->Slots[3] = MakeItem("bread", "\u9762\u5305", 2);
    inventory->Slots[19] = MakeItem("key_manor", "\u5e84\u56ed\u94a5\u5305", 1);
    inventory->Slots[19].Category = "Key";

    DemoUI ui;
    ui.BindData(&world, player, nullptr, nullptr);
    const auto views = ui.GetDataBinding().ReadSlots();
    ASSERT_EQ(views.size(), InventoryComponent::kSlotCount);
    ASSERT_EQ(views.size(), 20u);

    for (std::size_t i = 0; i < InventoryComponent::kSlotCount; ++i)
    {
        const auto& expected = inventory->Slots[i];
        const auto& actual = views[i];
        EXPECT_EQ(actual.Index, static_cast<uint32_t>(i)) << i;
        EXPECT_EQ(actual.Id, expected.Id) << i;
        EXPECT_EQ(actual.Name, expected.Name) << i;
        EXPECT_EQ(actual.Description, expected.Description) << i;
        EXPECT_EQ(actual.Category, expected.Category) << i;
        EXPECT_EQ(actual.IconPath, expected.IconPath) << i;
        EXPECT_EQ(actual.Count, expected.Count) << i;
        EXPECT_FLOAT_EQ(actual.Weight, expected.Weight) << i;
        EXPECT_EQ(actual.Occupied, expected.Count > 0) << i;
    }
    EXPECT_TRUE(views[1].Id.empty());
    EXPECT_FALSE(views[1].Occupied);
}

TEST(Demo001UiTests, InteractionPromptComesFromCurrentCandidate)
{
    World world;
    const auto player = MakePlayer(world);
    InventorySystem inventorySystem;
    InteractionSystem interactions;

    const auto pickup = world.CreateEntity("Pickup_apple");
    auto& transform = world.AddComponent<TransformComponent>(pickup.GetId());
    transform.Position = { 0.0f, 0.0f, 1.0f };
    transform.RefreshLocal();
    auto& interaction = world.AddComponent<InteractionComponent>(pickup.GetId());
    interaction.Kind = InteractionKind::PickupItem;
    interaction.Prompt = "E: \u62fe\u53d6 \u82f9\u679c";
    interaction.MaxDistance = 3.0f;

    Physics::PhysicsWorld physics;
    Renderer::Camera camera;
    camera.Position = { 0.0f, 0.0f, 0.0f };
    interactions.Update(world, camera, physics, 5.0f);
    ASSERT_NE(interactions.GetCurrentCandidate(), nullptr);

    DemoUI ui;
    ui.BindData(&world, player, &interactions, &inventorySystem);
    const UiDataBinding::InteractionPromptView prompt =
        ui.GetDataBinding().ReadInteractionPrompt();
    EXPECT_TRUE(prompt.HasPrompt);
    EXPECT_EQ(prompt.Prompt, interactions.GetCurrentCandidate()->Prompt);
    EXPECT_EQ(prompt.Kind, InteractionKind::PickupItem);
    EXPECT_FLOAT_EQ(prompt.Distance, interactions.GetCurrentCandidate()->Distance);

    // No candidate -> no prompt; UI never invents a prompt string.
    transform.Position = { 50.0f, 0.0f, 50.0f };
    transform.RefreshLocal();
    interactions.Update(world, camera, physics, 5.0f);
    EXPECT_EQ(interactions.GetCurrentCandidate(), nullptr);
    EXPECT_FALSE(ui.GetDataBinding().ReadInteractionPrompt().HasPrompt);
}

TEST(Demo001UiTests, DropSlotDelegatesToInventorySystem)
{
    World world;
    const auto player = MakePlayer(world);
    InventorySystem inventorySystem;
    ASSERT_TRUE(inventorySystem.AddItem(world, player, "apple", 3));
    const auto* inventory = world.GetComponent<InventoryComponent>(player);
    ASSERT_EQ(inventory->Slots[0].Count, 3u);

    DemoUI ui;
    ui.BindData(&world, player, nullptr, &inventorySystem);
    UiDataBinding& binding = ui.GetDataBinding();
    const Math::Vector3 dropPosition = binding.GetDropPosition();
    EXPECT_NEAR(dropPosition.X, 6.0f, 1.0e-5f);
    EXPECT_NEAR(dropPosition.Y, 0.25f, 1.0e-5f);
    EXPECT_NEAR(dropPosition.Z, 18.0f, 1.0e-5f);

    EXPECT_FALSE(binding.DropSlot(19, dropPosition));
    EXPECT_FALSE(binding.DropSlot(99, dropPosition));
    EXPECT_EQ(inventory->Slots[0].Count, 3u);

    const std::size_t entitiesBefore = world.GetEntityCount();
    EXPECT_TRUE(binding.DropSlot(0, dropPosition));
    EXPECT_EQ(world.GetEntityCount(), entitiesBefore + 1u);
    EXPECT_EQ(inventory->Slots[0].Count, 2u);
    EXPECT_EQ(binding.ReadSlots()[0].Count, inventory->Slots[0].Count);
    EXPECT_FALSE(binding.GetLastNotification().empty());
}

TEST(Demo001UiTests, UseSlotDelegatesToInventorySystem)
{
    World world;
    const auto player = MakePlayer(world);
    auto* stats = world.GetComponent<CharacterStatsComponent>(player);
    stats->Hunger = 50.0f;
    InventorySystem inventorySystem;
    ASSERT_TRUE(inventorySystem.AddItem(world, player, "bread", 2));
    ASSERT_TRUE(inventorySystem.AddItem(world, player, "wood", 1));

    DemoUI ui;
    ui.BindData(&world, player, nullptr, &inventorySystem);
    UiDataBinding& binding = ui.GetDataBinding();

    EXPECT_FALSE(binding.UseSlot(99));
    EXPECT_FALSE(binding.UseSlot(1)); // wood is not consumable
    EXPECT_FALSE(binding.GetLastNotification().empty());
    EXPECT_EQ(world.GetComponent<InventoryComponent>(player)->Slots[1].Count, 1u);

    EXPECT_TRUE(binding.UseSlot(0));
    EXPECT_EQ(world.GetComponent<InventoryComponent>(player)->Slots[0].Count, 1u);
    EXPECT_NEAR(stats->Hunger, 82.0f, 1.0e-5f);
    EXPECT_FALSE(binding.GetLastNotification().empty());
}

TEST(Demo001UiTests, PausedTimeDoesNotAdvanceUnderGameTimeSystemContract)
{
    World world;
    const auto player = MakePlayer(world);
    auto* time = world.GetComponent<GameTimeComponent>(player);
    DemoUI ui;
    ui.BindData(&world, player, nullptr, nullptr);

    // GameTimeSystem::Update (contract 2.4) is the sole owner of time
    // advancement and skips it while Paused; UI only toggles that flag.
    auto simulateGameTimeSystem = [&](float deltaSeconds)
    {
        if (time->Paused)
        {
            return;
        }
        time->GameSeconds += deltaSeconds;
    };

    ui.TogglePause();
    ASSERT_TRUE(ui.IsPaused());
    const double before = time->GameSeconds;
    simulateGameTimeSystem(1.0f);
    EXPECT_DOUBLE_EQ(time->GameSeconds, before);

    ui.TogglePause();
    ASSERT_FALSE(ui.IsPaused());
    simulateGameTimeSystem(1.0f);
    EXPECT_NEAR(time->GameSeconds, before + 1.0, 1.0e-9);
}

} // namespace
