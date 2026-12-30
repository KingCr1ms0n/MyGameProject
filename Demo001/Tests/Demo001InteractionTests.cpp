#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <utility>

#include "Core/Math/MathUtils.h"
#include "Core/Math/Vector3.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Gameplay/Save/SaveGameSystem.h"
#include "Gameplay/Interaction/InteractionSystem.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Scene/Camera.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/InteractionComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::Gameplay;
using Aether::Scene::InteractionComponent;
using Aether::Scene::InteractionKind;
using Aether::Scene::InventoryComponent;
using Aether::Scene::PhysicsComponent;
using Aether::Scene::TransformComponent;
using SceneWorld = Aether::Scene::World;

Renderer::Camera MakeCameraAtOrigin()
{
    Renderer::Camera camera;
    camera.Position = { 0.0f, 0.0f, 0.0f };
    camera.Yaw = 0.0f;   // +Z forward
    camera.Pitch = 0.0f;
    return camera;
}

InteractionComponent MakeInteraction(
    InteractionKind kind, float maxDistance, std::string prompt, std::string payload = {})
{
    InteractionComponent interaction;
    interaction.Kind = kind;
    interaction.MaxDistance = maxDistance;
    interaction.Prompt = std::move(prompt);
    interaction.Payload = std::move(payload);
    return interaction;
}

Aether::Scene::EntityId AddEntity(
    SceneWorld& world, const std::string& name, const Math::Vector3& position,
    bool withPhysicsBox = false)
{
    auto entity = world.CreateEntity(name);
    TransformComponent transform;
    transform.Position = position;
    transform.RefreshLocal();
    world.AddComponent<TransformComponent>(entity.GetId(), transform);
    if (withPhysicsBox)
    {
        PhysicsComponent physicsComponent;
        physicsComponent.Shape = PhysicsComponent::ShapeType::Box;
        physicsComponent.Motion = PhysicsComponent::MotionType::Static;
        physicsComponent.HalfExtents = { 0.4f, 0.4f, 0.4f };
        world.AddComponent<PhysicsComponent>(entity.GetId(), physicsComponent);
    }
    return entity.GetId();
}

Aether::Scene::EntityId AddEntity(
    SceneWorld& world, const std::string& name, const Math::Vector3& position,
    const InteractionComponent& interaction, bool withPhysicsBox = false)
{
    const auto id = AddEntity(world, name, position, withPhysicsBox);
    world.AddComponent<InteractionComponent>(id, interaction);
    return id;
}

InventoryItemDef MakeItemDef(const std::string& id, uint32_t stackLimit = 99)
{
    return InventoryItemDef{ id, id, id + " description", "Food", "", 0.2f, stackLimit };
}

TEST(Demo001InteractionTests, RayHitWinsOverCloserDistanceCandidate)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    const auto camera = MakeCameraAtOrigin();

    // Ray along +Z hits the box at z=1.6 (entity center z=2.0).
    const auto rayTarget = AddEntity(
        world, "RayTarget", { 0.0f, 0.0f, 2.0f },
        MakeInteraction(InteractionKind::PickupItem, 3.0f, "E: ray target", "apple"), true);
    // Off-axis entity is closer (distance ~1.414) but not under the crosshair.
    const auto sideTarget = AddEntity(
        world, "SideTarget", { 1.0f, 0.0f, 1.0f },
        MakeInteraction(InteractionKind::InspectDiningTable, 3.0f, "E: side target"));
    ASSERT_TRUE(physics.SyncWorld(world));

    InteractionSystem system;
    system.Update(world, camera, physics);

    const auto* candidate = system.GetCurrentCandidate();
    ASSERT_NE(candidate, nullptr);
    EXPECT_EQ(candidate->Entity, rayTarget);
    EXPECT_EQ(candidate->Kind, InteractionKind::PickupItem);
    EXPECT_EQ(candidate->Prompt, "E: ray target");
    EXPECT_NEAR(candidate->Distance, 1.6f, 0.05f);
    EXPECT_NE(candidate->Entity, sideTarget);

    physics.Shutdown();
    world.Clear();
}

TEST(Demo001InteractionTests, DistanceFallbackSelectsNearestInteractable)
{
    Physics::PhysicsWorld physics; // not initialized: RayCast returns false
    SceneWorld world;
    const auto camera = MakeCameraAtOrigin();

    const auto nearEntity = AddEntity(
        world, "Near", { 0.0f, 0.0f, 1.2f },
        MakeInteraction(InteractionKind::InspectDiningTable, 3.0f, "E: near"));
    AddEntity(
        world, "Far", { 0.0f, 0.0f, 2.4f },
        MakeInteraction(InteractionKind::InspectDiningTable, 3.0f, "E: far"));

    InteractionSystem system;
    system.Update(world, camera, physics);

    const auto* candidate = system.GetCurrentCandidate();
    ASSERT_NE(candidate, nullptr);
    EXPECT_EQ(candidate->Entity, nearEntity);
    EXPECT_EQ(candidate->Prompt, "E: near");
    EXPECT_NEAR(candidate->Distance, 1.2f, 1.0e-4f);
}

TEST(Demo001InteractionTests, RayHitOnNonInteractiveEntityFallsBackToDistance)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    const auto camera = MakeCameraAtOrigin();

    AddEntity(world, "Wall", { 0.0f, 0.0f, 1.0f }, true); // no InteractionComponent
    const auto hidden = AddEntity(
        world, "BehindWall", { 0.0f, 0.0f, 2.4f },
        MakeInteraction(InteractionKind::ToggleDoor, 3.0f, "E: open door", "BehindWall"));
    ASSERT_TRUE(physics.SyncWorld(world));

    InteractionSystem system;
    system.Update(world, camera, physics);

    const auto* candidate = system.GetCurrentCandidate();
    ASSERT_NE(candidate, nullptr);
    EXPECT_EQ(candidate->Entity, hidden);
    EXPECT_NEAR(candidate->Distance, 2.4f, 1.0e-4f);

    physics.Shutdown();
    world.Clear();
}

TEST(Demo001InteractionTests, RejectsCandidatesBeyondMaxDistance)
{
    {
        Physics::PhysicsWorld physics;
        SceneWorld world;
        AddEntity(
            world, "TooFar", { 0.0f, 0.0f, 4.0f },
            MakeInteraction(InteractionKind::InspectDiningTable, 3.0f, "E: too far"));

        InteractionSystem system;
        system.Update(world, MakeCameraAtOrigin(), physics);
        EXPECT_EQ(system.GetCurrentCandidate(), nullptr);
    }
    {
        Physics::PhysicsWorld physics;
        ASSERT_TRUE(physics.Initialize());
        SceneWorld world;
        // Ray hits at z=4.2 (within maxRayDistance=5.0) but beyond MaxDistance=3.0.
        AddEntity(
            world, "FarBox", { 0.0f, 0.0f, 4.6f },
            MakeInteraction(InteractionKind::PickupItem, 3.0f, "E: far box", "apple"), true);
        ASSERT_TRUE(physics.SyncWorld(world));

        InteractionSystem system;
        system.Update(world, MakeCameraAtOrigin(), physics);
        EXPECT_EQ(system.GetCurrentCandidate(), nullptr);
        system.Update(world, MakeCameraAtOrigin(), physics, 20.0f);
        EXPECT_EQ(system.GetCurrentCandidate(), nullptr);

        physics.Shutdown();
        world.Clear();
    }
}

TEST(Demo001InteractionTests, ExecutePickupItemAddsItemConsumesAndDestroysEntity)
{
    InventorySystem inventory;
    inventory.RegisterItemDef(MakeItemDef("apple"));
    Physics::PhysicsWorld physics;
    SceneWorld world;
    const auto player = AddEntity(world, "Player", { 0.0f, 0.0f, 0.0f });
    world.AddComponent<InventoryComponent>(player);

    const auto pickup = AddEntity(
        world, "ApplePickup", { 0.0f, 0.0f, 1.5f },
        MakeInteraction(InteractionKind::PickupItem, 3.0f, "E: Pick up apple", "apple"));

    InteractionSystem system;
    system.Update(world, MakeCameraAtOrigin(), physics);
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_TRUE(system.Execute(world, player, inventory, physics));

    const auto* inv = world.GetComponent<InventoryComponent>(player);
    ASSERT_NE(inv, nullptr);
    EXPECT_EQ(inv->Slots[0].Id, "apple");
    EXPECT_EQ(inv->Slots[0].Count, 1u);
    EXPECT_FALSE(world.IsAlive(pickup));
    EXPECT_EQ(system.GetCurrentCandidate(), nullptr);
    EXPECT_FALSE(system.Execute(world, player, inventory, physics));

    system.Update(world, MakeCameraAtOrigin(), physics);
    EXPECT_EQ(system.GetCurrentCandidate(), nullptr);
}

TEST(Demo001InteractionTests, ExecutePickupItemFailsWhenInventoryIsFull)
{
    InventorySystem inventory;
    inventory.RegisterItemDef(MakeItemDef("apple"));
    Physics::PhysicsWorld physics;
    SceneWorld world;
    const auto player = AddEntity(world, "Player", { 0.0f, 0.0f, 0.0f });
    auto& inv = world.AddComponent<InventoryComponent>(player);

    for (uint32_t i = 0; i < InventoryComponent::kSlotCount; ++i)
    {
        const std::string id = "filler_" + std::to_string(i);
        inventory.RegisterItemDef(MakeItemDef(id, 1));
        inv.Slots[i].Id = id;
        inv.Slots[i].Name = id;
        inv.Slots[i].Category = "Tool";
        inv.Slots[i].Count = 1;
        inv.Slots[i].Weight = 0.1f;
    }

    const auto pickup = AddEntity(
        world, "ApplePickup", { 0.0f, 0.0f, 1.5f },
        MakeInteraction(InteractionKind::PickupItem, 3.0f, "E: Pick up apple", "apple"));

    InteractionSystem system;
    system.Update(world, MakeCameraAtOrigin(), physics);
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_FALSE(system.Execute(world, player, inventory, physics));

    EXPECT_TRUE(world.IsAlive(pickup));
    EXPECT_FALSE(world.GetComponent<InteractionComponent>(pickup)->Consumed);
    EXPECT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_EQ(system.GetCurrentCandidate()->Entity, pickup);
}

TEST(Demo001InteractionTests, ExecuteToggleDoorFlipsStateAndRotation)
{
    InventorySystem inventory;
    Physics::PhysicsWorld physics;
    SceneWorld world;

    InteractionComponent doorInteraction =
        MakeInteraction(InteractionKind::ToggleDoor, 3.0f, "E: Open door", "ManorDoor");
    const auto door = AddEntity(world, "ManorDoor", { 0.0f, 0.0f, 1.8f }, doorInteraction);

    InteractionComponent handleInteraction =
        MakeInteraction(InteractionKind::ToggleDoor, 3.0f, "E: Open door", "ManorDoor");
    const auto handle = AddEntity(world, "DoorHandle", { 0.0f, 0.0f, 1.2f }, handleInteraction);

    InteractionSystem system;
    system.Update(world, MakeCameraAtOrigin(), physics);
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_EQ(system.GetCurrentCandidate()->Entity, handle);

    EXPECT_TRUE(system.Execute(world, handle, inventory, physics));

    auto* doorState = world.GetComponent<InteractionComponent>(door);
    auto* transform = world.GetComponent<TransformComponent>(door);
    ASSERT_NE(doorState, nullptr);
    ASSERT_NE(transform, nullptr);
    EXPECT_TRUE(doorState->DoorOpen);
    EXPECT_TRUE(world.GetComponent<InteractionComponent>(handle)->DoorOpen);
    EXPECT_NEAR(transform->Rotation.Y, Math::kHalfPi, 1.0e-5f);

    EXPECT_TRUE(system.Execute(world, handle, inventory, physics));
    EXPECT_FALSE(doorState->DoorOpen);
    EXPECT_NEAR(transform->Rotation.Y, 0.0f, 1.0e-5f);
}

TEST(Demo001InteractionTests, ExecuteInspectDiningTableShowsPromptWithoutConsuming)
{
    InventorySystem inventory;
    Physics::PhysicsWorld physics;
    SceneWorld world;
    const auto table = AddEntity(
        world, "DiningTable", { 0.0f, 0.0f, 1.5f },
        MakeInteraction(InteractionKind::InspectDiningTable, 3.0f, "E: Inspect dining table"));

    InteractionSystem system;
    system.Update(world, MakeCameraAtOrigin(), physics);
    const auto* candidate = system.GetCurrentCandidate();
    ASSERT_NE(candidate, nullptr);
    EXPECT_EQ(candidate->Entity, table);
    EXPECT_EQ(candidate->Kind, InteractionKind::InspectDiningTable);
    EXPECT_EQ(candidate->Prompt, "E: Inspect dining table");

    EXPECT_TRUE(system.Execute(world, table, inventory, physics));
    EXPECT_TRUE(system.Execute(world, table, inventory, physics));
    EXPECT_FALSE(world.GetComponent<InteractionComponent>(table)->Consumed);
    EXPECT_TRUE(world.IsAlive(table));
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_EQ(system.GetCurrentCandidate()->Entity, table);
}

TEST(Demo001InteractionTests, ConsumedInteractionIsNeverSelected)
{
    Physics::PhysicsWorld physics;
    SceneWorld world;
    const auto camera = MakeCameraAtOrigin();

    InteractionComponent consumed = MakeInteraction(InteractionKind::PickupItem, 3.0f, "E: empty");
    consumed.Consumed = true;
    const auto emptySpawn = AddEntity(world, "EmptySpawn", { 0.0f, 0.0f, 1.0f }, consumed);
    const auto table = AddEntity(
        world, "DiningTable", { 1.0f, 0.0f, 1.0f },
        MakeInteraction(InteractionKind::InspectDiningTable, 3.0f, "E: Inspect dining table"));

    InteractionSystem system;
    system.Update(world, camera, physics);
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_EQ(system.GetCurrentCandidate()->Entity, table);

    // Ray now hits the consumed entity; it must still be skipped in favor of the table.
    ASSERT_TRUE(physics.Initialize());
    PhysicsComponent box;
    box.Shape = PhysicsComponent::ShapeType::Box;
    box.Motion = PhysicsComponent::MotionType::Static;
    box.HalfExtents = { 0.4f, 0.4f, 0.4f };
    world.AddComponent<PhysicsComponent>(emptySpawn, box);
    ASSERT_TRUE(physics.SyncWorld(world));

    system.Update(world, camera, physics);
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_EQ(system.GetCurrentCandidate()->Entity, table);

    physics.Shutdown();
    world.Clear();
}

TEST(Demo001InteractionTests, HarvestAddsItemSetsCooldownAndRecoversAfterTick)
{
    InventorySystem inventory;
    Physics::PhysicsWorld physics;
    SceneWorld world;
    const auto player = AddEntity(world, "Player", { 0.0f, 0.0f, 0.0f });
    world.AddComponent<InventoryComponent>(player);

    InteractionComponent herb = MakeInteraction(
        InteractionKind::Harvest, 3.0f, "E: \u91c7\u6458\u836f\u8349", "herb");
    herb.CooldownDuration = 12.0f;
    const auto node = AddEntity(world, "HerbNode", { 0.0f, 0.0f, 1.5f }, herb);

    InteractionSystem system;
    system.Update(world, MakeCameraAtOrigin(), physics);
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_EQ(system.GetCurrentCandidate()->Kind, InteractionKind::Harvest);

    std::string feedback;
    EXPECT_TRUE(system.Execute(world, player, inventory, physics, &feedback));
    EXPECT_FALSE(feedback.empty());
    EXPECT_TRUE(world.IsAlive(node));
    EXPECT_EQ(world.GetComponent<InventoryComponent>(player)->Slots[0].Id, "herb");
    EXPECT_EQ(world.GetComponent<InventoryComponent>(player)->Slots[0].Count, 1u);
    EXPECT_NEAR(world.GetComponent<InteractionComponent>(node)->CooldownSeconds,
        12.0f, 1.0e-5f);
    EXPECT_EQ(system.GetCurrentCandidate(), nullptr);

    system.Update(world, MakeCameraAtOrigin(), physics);
    EXPECT_EQ(system.GetCurrentCandidate(), nullptr);

    system.Tick(world, 5.0f);
    EXPECT_NEAR(world.GetComponent<InteractionComponent>(node)->CooldownSeconds,
        7.0f, 1.0e-5f);
    system.Update(world, MakeCameraAtOrigin(), physics);
    EXPECT_EQ(system.GetCurrentCandidate(), nullptr);

    system.Tick(world, 7.0f);
    EXPECT_NEAR(world.GetComponent<InteractionComponent>(node)->CooldownSeconds,
        0.0f, 1.0e-5f);
    system.Update(world, MakeCameraAtOrigin(), physics);
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_EQ(system.GetCurrentCandidate()->Entity, node);
    EXPECT_TRUE(system.Execute(world, player, inventory, physics));
    EXPECT_EQ(world.GetComponent<InventoryComponent>(player)->Slots[0].Count, 2u);
}

TEST(Demo001InteractionTests, HarvestFailsWhenInventoryIsFullWithoutStartingCooldown)
{
    InventorySystem inventory;
    Physics::PhysicsWorld physics;
    SceneWorld world;
    const auto player = AddEntity(world, "Player", { 0.0f, 0.0f, 0.0f });
    auto& inv = world.AddComponent<InventoryComponent>(player);
    for (uint32_t i = 0; i < InventoryComponent::kSlotCount; ++i)
    {
        const std::string id = "filler_" + std::to_string(i);
        inventory.RegisterItemDef(MakeItemDef(id, 1));
        inv.Slots[i].Id = id;
        inv.Slots[i].Category = "Tool";
        inv.Slots[i].Count = 1;
        inv.Slots[i].Weight = 0.1f;
    }
    InteractionComponent herb = MakeInteraction(
        InteractionKind::Harvest, 3.0f, "E: \u91c7\u6458\u836f\u8349", "herb");
    herb.CooldownDuration = 12.0f;
    const auto node = AddEntity(world, "HerbNode", { 0.0f, 0.0f, 1.5f }, herb);

    InteractionSystem system;
    system.Update(world, MakeCameraAtOrigin(), physics);
    std::string feedback;
    EXPECT_FALSE(system.Execute(world, player, inventory, physics, &feedback));
    EXPECT_FALSE(feedback.empty());
    EXPECT_NEAR(world.GetComponent<InteractionComponent>(node)->CooldownSeconds,
        0.0f, 1.0e-5f);
}

TEST(Demo001InteractionTests, DrinkWaterRestoresThirstAndRejectsWhenFull)
{
    InventorySystem inventory;
    Physics::PhysicsWorld physics;
    SceneWorld world;
    const auto player = AddEntity(world, "Player", { 0.0f, 0.0f, 0.0f });
    auto* stats = &world.AddComponent<Scene::CharacterStatsComponent>(player);
    stats->Thirst = 40.0f;
    AddEntity(world, "CreekWater", { 0.0f, 0.0f, 1.5f },
        MakeInteraction(InteractionKind::DrinkWater, 4.0f, "E: \u6eaa\u8fb9\u996e\u6c34"));

    InteractionSystem system;
    system.Update(world, MakeCameraAtOrigin(), physics);
    ASSERT_NE(system.GetCurrentCandidate(), nullptr);
    EXPECT_EQ(system.GetCurrentCandidate()->Kind, InteractionKind::DrinkWater);

    std::string feedback;
    EXPECT_TRUE(system.Execute(world, player, inventory, physics, &feedback));
    EXPECT_FALSE(feedback.empty());
    EXPECT_NEAR(stats->Thirst, 75.0f, 1.0e-5f);

    stats->Thirst = 95.0f;
    system.Update(world, MakeCameraAtOrigin(), physics);
    EXPECT_TRUE(system.Execute(world, player, inventory, physics));
    EXPECT_NEAR(stats->Thirst, 100.0f, 1.0e-5f);

    system.Update(world, MakeCameraAtOrigin(), physics);
    EXPECT_FALSE(system.Execute(world, player, inventory, physics));
}

TEST(Demo001InteractionTests, SaveGameRestoresDoorHarvestAndConsumedStates)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aether_demo001_m803_interaction_save";
    fs::create_directories(dir);
    const std::string slot = "m803_interaction_state";

    InventorySystem inventory;
    Physics::PhysicsWorld physics;
    SceneWorld world;
    const auto player = AddEntity(world, "Player", { 0.0f, 0.0f, 0.0f });
    world.AddComponent<InventoryComponent>(player);

    InteractionComponent door = MakeInteraction(
        InteractionKind::ToggleDoor, 3.8f, "E: \u5f00\u5173\u6b63\u95e8", "ManorFrontDoor");
    door.DoorOpen = true;
    const auto doorId = AddEntity(world, "ManorFrontDoor", { 0.0f, 0.0f, 3.0f }, door);
    world.GetComponent<TransformComponent>(doorId)->Rotation.Y = Math::kHalfPi;

    InteractionComponent harvest = MakeInteraction(
        InteractionKind::Harvest, 3.0f, "E: \u91c7\u6458\u836f\u8349", "herb");
    harvest.CooldownDuration = 12.0f;
    harvest.CooldownSeconds = 7.5f;
    AddEntity(world, "HerbNode", { 1.0f, 0.0f, 3.0f }, harvest);

    InteractionComponent consumed = MakeInteraction(
        InteractionKind::PickupItem, 3.0f, "E: \u62fe\u53d6", "apple");
    consumed.Consumed = true;
    AddEntity(world, "EmptyNode", { 2.0f, 0.0f, 3.0f }, consumed);

    const auto data = SaveGameSystem::CaptureFromWorld(world, player);
    EXPECT_EQ(data.Interactions.size(), 3u);

    SaveGameSystem saves(dir);
    ASSERT_TRUE(saves.Save(slot, data));
    SaveGameData loaded;
    ASSERT_TRUE(saves.Load(slot, loaded));
    ASSERT_EQ(loaded.Interactions.size(), 3u);

    // Reset live world to defaults and restore from the loaded save.
    world.GetComponent<InteractionComponent>(doorId)->DoorOpen = false;
    world.GetComponent<TransformComponent>(doorId)->Rotation.Y = 0.0f;
    world.GetComponent<TransformComponent>(doorId)->RefreshLocal();
    SaveGameSystem::ApplyToWorld(world, player, loaded);

    EXPECT_TRUE(world.GetComponent<InteractionComponent>(doorId)->DoorOpen);
    EXPECT_NEAR(world.GetComponent<TransformComponent>(doorId)->Rotation.Y,
        Math::kHalfPi, 1.0e-5f);
    const auto herbNode = world.FindEntityByName("HerbNode").GetId();
    EXPECT_NEAR(world.GetComponent<InteractionComponent>(herbNode)->CooldownSeconds,
        7.5f, 1.0e-5f);
    const auto emptyNode = world.FindEntityByName("EmptyNode").GetId();
    EXPECT_TRUE(world.GetComponent<InteractionComponent>(emptyNode)->Consumed);

    std::error_code ec;
    fs::remove(dir / (slot + ".json"), ec);
    fs::remove(dir, ec);
}

} // namespace
