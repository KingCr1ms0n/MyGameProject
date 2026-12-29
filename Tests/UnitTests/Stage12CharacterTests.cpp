#include <gtest/gtest.h>

#include <windows.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "Game/GameConfig.h"
#include "Gameplay/Character/CharacterController.h"
#include "Gameplay/Character/CharacterInputMapper.h"
#include "Physics/PhysicsWorld.h"
#include "Platform/Windows/Input/WindowsInput.h"
#include "Renderer/Scene/Camera.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"
#include "Scripting/ScriptRuntime.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::Gameplay;
using Aether::Scene::CharacterComponent;
using Aether::Scene::Entity;
using Aether::Scene::PhysicsComponent;
using Aether::Scene::TransformComponent;
using Aether::Scene::Serialization::SceneSerializer;
using SceneWorld = Aether::Scene::World;

class MockTerrain final : public Aether::World::ITerrainQuery
{
public:
    std::function<float(float, float)> HeightFunction;

    float HeightAt(float x, float z) const noexcept override
    {
        return HeightFunction ? HeightFunction(x, z) : 0.0f;
    }

    Vector3 NormalAt(float x, float z) const noexcept override
    {
        constexpr float e = 0.1f;
        const float dx = (HeightAt(x + e, z) - HeightAt(x - e, z)) / (2.0f * e);
        const float dz = (HeightAt(x, z + e) - HeightAt(x, z - e)) / (2.0f * e);
        return Vector3(-dx, 1.0f, -dz).Normalize();
    }

    uint32_t LayerAt(float, float, float* outWeights, uint32_t maxLayers) const noexcept override
    {
        if (outWeights && maxLayers > 0) outWeights[0] = 1.0f;
        return 1u;
    }

    bool HasTerrain() const noexcept override { return true; }
};

Entity AddStaticBox(
    SceneWorld& world, const char* name, const Vector3& center, const Vector3& halfExtents)
{
    Entity entity = world.CreateEntity(name);
    TransformComponent transform;
    transform.Position = center;
    transform.RefreshLocal();
    world.AddComponent<TransformComponent>(entity.GetId(), transform);
    PhysicsComponent physics;
    physics.Shape = PhysicsComponent::ShapeType::Box;
    physics.Motion = PhysicsComponent::MotionType::Static;
    physics.HalfExtents = halfExtents;
    physics.Layer = 0;
    world.AddComponent<PhysicsComponent>(entity.GetId(), physics);
    return entity;
}

void AddGround(Physics::PhysicsWorld& physics, SceneWorld& world)
{
    AddStaticBox(world, "Ground", { 0.0f, -0.1f, 0.0f }, { 30.0f, 0.1f, 30.0f });
    ASSERT_TRUE(physics.SyncWorld(world));
}

CharacterComponent MakeConfig(CharacterComponent::ControlMode mode =
    CharacterComponent::ControlMode::Character)
{
    CharacterComponent config;
    config.Mode = mode;
    config.MaxSlopeDegrees = 45.0f;
    config.MaxStepHeight = 0.45f;
    config.WalkSpeed = 3.5f;
    config.RunSpeed = 7.0f;
    config.JumpSpeed = 6.0f;
    config.Gravity = -18.0f;
    return config;
}

void Step(CharacterController& controller, int frames,
    const CharacterInput& input, Renderer::Camera& camera)
{
    for (int i = 0; i < frames; ++i)
    {
        controller.Update(1.0f / 60.0f, input, camera);
    }
}

TEST(Stage12CharacterTests, CharacterVirtualGroundDetectionAndLifecycle)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }));
    EXPECT_EQ(physics.GetCharacterCount(), 1u);
    EXPECT_TRUE(controller.IsInitialized());

    Step(controller, 30, {}, camera);
    const CharacterSnapshot snapshot = controller.GetSnapshot();
    EXPECT_TRUE(snapshot.Grounded);
    EXPECT_NEAR(snapshot.FeetPosition.Y, 0.0f, 0.05f);
    EXPECT_NEAR(snapshot.SlopeDegrees, 0.0f, 1.0f);
    EXPECT_EQ(snapshot.State, CharacterComponent::MovementState::Idle);

    controller.Shutdown();
    EXPECT_FALSE(controller.IsInitialized());
    EXPECT_EQ(physics.GetCharacterCount(), 0u);
    physics.Shutdown();
    world.Clear();
}

TEST(Stage12CharacterTests, WalkAndRunSpeedsMatchInputMapping)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }));

    CharacterInput walk;
    walk.MoveDirection = { 0.0f, 0.0f, 1.0f };
    Step(controller, 60, walk, camera);
    const float walkDistance = controller.GetSnapshot().FeetPosition.Z;
    EXPECT_GT(walkDistance, 2.5f);
    EXPECT_LT(walkDistance, 4.2f);
    EXPECT_EQ(controller.GetSnapshot().State, CharacterComponent::MovementState::Walk);

    CharacterInput run = walk;
    run.Sprint = true;
    Step(controller, 60, run, camera);
    EXPECT_EQ(controller.GetSnapshot().State, CharacterComponent::MovementState::Run);
    EXPECT_GT(controller.GetSnapshot().FeetPosition.Z - walkDistance, 5.0f);

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

TEST(Stage12CharacterTests, ClimbsStepWithinMaxStepHeight)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);
    // 0.30 m step, below MaxStepHeight = 0.45 m.
    AddStaticBox(world, "Step", { 0.0f, 0.15f, 2.0f }, { 4.0f, 0.15f, 1.0f });
    ASSERT_TRUE(physics.SyncWorld(world));

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }));
    CharacterInput walk;
    walk.MoveDirection = { 0.0f, 0.0f, 1.0f };
    Step(controller, 45, walk, camera); // ~2.6 m: on top of the 0.30 m step

    EXPECT_GT(controller.GetSnapshot().FeetPosition.Z, 2.0f);
    EXPECT_LT(controller.GetSnapshot().FeetPosition.Z, 3.0f);
    EXPECT_NEAR(controller.GetSnapshot().FeetPosition.Y, 0.30f, 0.08f);
    EXPECT_TRUE(controller.GetSnapshot().Grounded);

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

TEST(Stage12CharacterTests, MaxSlopeBlocksUphillAndAllowsSliding)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    MockTerrain terrain;
    terrain.HeightFunction = [](float x, float) { return x * 2.0f; }; // ~63.4 deg

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }, &terrain));

    CharacterInput uphill;
    uphill.MoveDirection = { 1.0f, 0.0f, 0.0f };
    Step(controller, 60, uphill, camera);
    EXPECT_LT(controller.GetSnapshot().FeetPosition.X, 0.3f);
    EXPECT_GT(controller.GetSnapshot().SlopeDegrees, 45.0f);

    controller.Shutdown();
    physics.Shutdown();
}

TEST(Stage12CharacterTests, JumpRisesAndLandsBackOnGround)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }));
    Step(controller, 15, {}, camera);
    ASSERT_TRUE(controller.GetSnapshot().Grounded);

    CharacterInput jump;
    jump.JumpPressed = true;
    controller.Update(1.0f / 60.0f, jump, camera);
    CharacterInput neutral;
    float peakY = 0.0f;
    bool sawJumpState = false;
    for (int i = 0; i < 90; ++i)
    {
        controller.Update(1.0f / 60.0f, neutral, camera);
        peakY = std::max(peakY, controller.GetSnapshot().FeetPosition.Y);
        if (controller.GetSnapshot().State == CharacterComponent::MovementState::Jump)
        {
            sawJumpState = true;
        }
    }
    EXPECT_GT(peakY, 0.6f);
    EXPECT_TRUE(sawJumpState);
    EXPECT_TRUE(controller.GetSnapshot().Grounded);
    EXPECT_NEAR(controller.GetSnapshot().FeetPosition.Y, 0.0f, 0.05f);

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

TEST(Stage12CharacterTests, FollowsTerrainHeightAndNormal)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    MockTerrain terrain;
    terrain.HeightFunction = [](float x, float) { return 0.12f * x; }; // gentle slope

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }, &terrain));
    EXPECT_NEAR(controller.GetSnapshot().FeetPosition.Y, 0.0f, 0.02f);

    CharacterInput uphill;
    uphill.MoveDirection = { 1.0f, 0.0f, 0.0f };
    Step(controller, 60, uphill, camera);
    const CharacterSnapshot snapshot = controller.GetSnapshot();
    const float expectedY = terrain.HeightAt(snapshot.FeetPosition.X, snapshot.FeetPosition.Z);
    EXPECT_GT(snapshot.FeetPosition.X, 2.5f);
    EXPECT_NEAR(snapshot.FeetPosition.Y, expectedY, 0.05f);
    EXPECT_TRUE(snapshot.Grounded);
    EXPECT_LT(snapshot.SlopeDegrees, 10.0f);
    EXPECT_NEAR(snapshot.GroundNormal.Y, terrain.NormalAt(
        snapshot.FeetPosition.X, snapshot.FeetPosition.Z).Y, 0.02f);

    controller.Shutdown();
    physics.Shutdown();
}

TEST(Stage12CharacterTests, ThirdPersonCameraCollisionPullsCloser)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);
    // Wall behind the character (camera yaw = 0 looks along +Z, camera sits at -Z).
    AddStaticBox(world, "Wall", { 0.0f, 1.0f, -2.0f }, { 3.0f, 2.0f, 0.15f });
    ASSERT_TRUE(physics.SyncWorld(world));

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }));
    Step(controller, 10, {}, camera);
    const float cameraDistance = (camera.Position - controller.GetSnapshot().FeetPosition).Length();
    EXPECT_LT(cameraDistance, 3.0f);
    EXPECT_GT(cameraDistance, 1.0f);
    EXPECT_GT(camera.Position.Z, -2.0f);

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

TEST(Stage12CharacterTests, ThirdPersonCameraOrbitsWithLook)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }));
    Step(controller, 10, {}, camera);
    const Vector3 behind = camera.Position;
    EXPECT_LT(behind.Z, -2.0f); // yaw 0 => camera behind character at -Z

    CharacterInput look;
    look.LookDeltaYaw = Math::kHalfPi;
    controller.Update(1.0f / 60.0f, look, camera);
    EXPECT_NEAR(camera.Yaw, Math::kHalfPi, 1.0e-4f);
    EXPECT_NEAR(camera.Position.X, -4.2f, 0.2f); // camera behind character at -X
    EXPECT_NEAR(camera.Position.Z, 0.0f, 0.2f);

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

TEST(Stage12CharacterTests, SwimStateFloatsTowardWaterSurface)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }));
    controller.SetWaterLevel(1.5f);

    CharacterInput forward;
    forward.MoveDirection = { 0.0f, 0.0f, 1.0f };
    Step(controller, 60, forward, camera);
    const CharacterSnapshot snapshot = controller.GetSnapshot();
    EXPECT_EQ(snapshot.State, CharacterComponent::MovementState::Swim);
    EXPECT_TRUE(snapshot.Swimming);
    EXPECT_GT(snapshot.FeetPosition.Y, 0.8f);
    EXPECT_LT(snapshot.FeetPosition.Y, 1.6f);

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

TEST(Stage12CharacterTests, ToggleFreeFlyAndCharacterModeSyncsCamera)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);

    Renderer::Camera camera;
    camera.Position = { 1.0f, 2.0f, -3.0f };
    camera.Yaw = 0.4f;
    camera.Pitch = -0.1f;
    CharacterComponent config = MakeConfig(CharacterComponent::ControlMode::FreeFly);
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(config, { 1.0f, 0.0f, -3.0f }));
    EXPECT_EQ(controller.GetControlMode(), CharacterComponent::ControlMode::FreeFly);

    controller.SetLook(camera.Yaw, camera.Pitch);
    controller.SetControlMode(CharacterComponent::ControlMode::Character, &camera);
    controller.Update(0.0f, {}, camera);
    EXPECT_EQ(controller.GetControlMode(), CharacterComponent::ControlMode::Character);
    EXPECT_NEAR(camera.Yaw, 0.4f, 1.0e-4f);
    EXPECT_LT(camera.Position.Z, -3.0f); // third-person camera sits behind

    controller.SetControlMode(CharacterComponent::ControlMode::FreeFly, &camera);
    EXPECT_NEAR(camera.Position.Y, 1.55f, 0.02f); // restored to eye height

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

TEST(Stage12CharacterTests, InputActionMapMapsWasdSprintAndJumpRelativeToYaw)
{
    Input::WindowsInput input;
    Game::InputActionMap actions;
    EXPECT_EQ(actions.KeyCode("Jump"), static_cast<uint32_t>(VK_SPACE));
    EXPECT_EQ(actions.KeyCode("Sprint"), static_cast<uint32_t>(VK_LSHIFT));
    EXPECT_EQ(actions.KeyCode("ToggleCharacterMode"), static_cast<uint32_t>('V'));

    input.OnKeyDown('W', false);
    input.OnKeyDown(VK_LSHIFT, false);
    input.OnKeyDown(VK_SPACE, false);
    input.OnKeyDown('V', false);
    input.OnMouseButtonDown(1);
    input.OnMouseMove(0, 0);
    input.OnMouseMove(120, 40);

    const CharacterInput charInput = BuildCharacterInput(input, actions, Math::kHalfPi);
    EXPECT_NEAR(charInput.MoveDirection.X, 1.0f, 0.02f); // yaw = +90 deg => +X forward
    EXPECT_NEAR(charInput.MoveDirection.Z, 0.0f, 0.02f);
    EXPECT_TRUE(charInput.Sprint);
    EXPECT_TRUE(charInput.JumpPressed);
    EXPECT_GT(charInput.LookDeltaYaw, 0.0f);
    EXPECT_LT(charInput.LookDeltaPitch, 0.0f);
    EXPECT_TRUE(WasToggleCharacterModePressed(input, actions));
}

TEST(Stage12CharacterTests, CharacterComponentRoundTripsThroughSceneSerializer)
{
    SceneWorld world;
    Entity entity = world.CreateEntity("Player");
    TransformComponent transform;
    transform.Position = { 2.0f, 3.0f, 4.0f };
    transform.RefreshLocal();
    world.AddComponent<TransformComponent>(entity.GetId(), transform);
    CharacterComponent character;
    character.Radius = 0.42f;
    character.MaxSlopeDegrees = 52.0f;
    character.RunSpeed = 9.5f;
    character.CameraDistance = 5.5f;
    character.WaterLevel = 1.25f;
    character.Mode = CharacterComponent::ControlMode::Character;
    character.State = CharacterComponent::MovementState::Run;
    world.AddComponent<CharacterComponent>(entity.GetId(), character);

    std::string json, error;
    ASSERT_TRUE(SceneSerializer::SaveToString(world, nullptr, "CharacterRoundTrip", json, error))
        << error;
    SceneWorld reloaded;
    ASSERT_TRUE(SceneSerializer::LoadFromString(reloaded, nullptr, json, error)) << error;
    const auto* copy = reloaded.GetComponent<CharacterComponent>(reloaded.GetEntityIds()[0]);
    ASSERT_NE(copy, nullptr);
    EXPECT_FLOAT_EQ(copy->Radius, 0.42f);
    EXPECT_FLOAT_EQ(copy->MaxSlopeDegrees, 52.0f);
    EXPECT_FLOAT_EQ(copy->RunSpeed, 9.5f);
    EXPECT_FLOAT_EQ(copy->CameraDistance, 5.5f);
    EXPECT_FLOAT_EQ(copy->WaterLevel, 1.25f);
    EXPECT_EQ(copy->Mode, CharacterComponent::ControlMode::Character);
    EXPECT_EQ(copy->State, CharacterComponent::MovementState::Run);
}

TEST(Stage12CharacterTests, ScriptBindingsExposeCharacterModeAndPosition)
{
    const std::filesystem::path dir =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage12Character";
    std::filesystem::create_directories(dir);
    const std::filesystem::path script = dir / "character_bindings.lua";
    {
        std::ofstream file(script, std::ios::binary | std::ios::trunc);
        file << R"(
local initial = engine.get_character_mode()
local ok = engine.set_character_mode("Character")
local final_mode = engine.get_character_mode()
local x, y, z = engine.get_character_position()
engine.log(initial .. "->" .. tostring(ok) .. "->" .. final_mode ..
    ":" .. tostring(x) .. "," .. tostring(y) .. "," .. tostring(z))
)";
    }

    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(CharacterComponent::ControlMode::FreeFly),
        { 1.0f, 0.0f, 2.0f }));

    std::vector<std::string> logs;
    Scripting::ScriptBindings bindings;
    bindings.Log = [&logs](std::string_view text) { logs.emplace_back(text); };
    bindings.GetCharacterMode = [&controller]() -> std::string
    {
        return controller.GetControlMode() == CharacterComponent::ControlMode::Character
            ? "Character" : "FreeFly";
    };
    bindings.SetCharacterMode = [&controller](std::string_view mode) -> bool
    {
        if (mode != "Character" && mode != "FreeFly") return false;
        controller.SetControlMode(mode == "Character"
            ? CharacterComponent::ControlMode::Character
            : CharacterComponent::ControlMode::FreeFly);
        return true;
    };
    bindings.GetCharacterPosition = [&controller](float& x, float& y, float& z) -> bool
    {
        const Vector3 feet = controller.GetSnapshot().FeetPosition;
        x = feet.X; y = feet.Y; z = feet.Z;
        return true;
    };

    Scripting::ScriptRuntime runtime;
    ASSERT_TRUE(runtime.Initialize(std::move(bindings)));
    std::string error;
    ASSERT_TRUE(runtime.LoadScript(script, error)) << error;
    runtime.CallOnStart();
    ASSERT_EQ(logs.size(), 1u);
    EXPECT_EQ(logs[0], "FreeFly->true->Character:1.0,0.0,2.0");
    runtime.Shutdown();

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

} // namespace
