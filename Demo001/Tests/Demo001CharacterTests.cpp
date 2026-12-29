#include <gtest/gtest.h>

#include <cmath>
#include <string>

#include "Demo001/Source/Game/Demo001Config.h"
#include "Game/GameConfig.h"
#include "Gameplay/Character/CharacterController.h"
#include "Gameplay/Character/CharacterInputMapper.h"
#include "Gameplay/Character/CharacterTypes.h"
#include "Physics/PhysicsWorld.h"
#include "Platform/Windows/Input/WindowsInput.h"
#include "Renderer/Scene/Camera.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::Gameplay;
using Aether::Scene::CharacterComponent;
using Aether::Scene::PhysicsComponent;
using SceneWorld = Aether::Scene::World;

CharacterComponent MakeConfig(float cameraDistance = 4.2f)
{
    CharacterComponent config;
    config.Mode = CharacterComponent::ControlMode::Character;
    config.CameraDistance = cameraDistance;
    return config;
}

void AddGround(Physics::PhysicsWorld& physics, SceneWorld& world)
{
    auto entity = world.CreateEntity("Ground");
    Aether::Scene::TransformComponent transform;
    transform.Position = { 0.0f, -0.1f, 0.0f };
    transform.RefreshLocal();
    world.AddComponent<Aether::Scene::TransformComponent>(entity.GetId(), transform);
    PhysicsComponent physicsComponent;
    physicsComponent.Shape = PhysicsComponent::ShapeType::Box;
    physicsComponent.Motion = PhysicsComponent::MotionType::Static;
    physicsComponent.HalfExtents = { 30.0f, 0.1f, 30.0f };
    world.AddComponent<PhysicsComponent>(entity.GetId(), physicsComponent);
    ASSERT_TRUE(physics.SyncWorld(world));
}

TEST(Demo001CharacterTests, SetCameraDistanceClampsAndAffectsNextUpdateCamera)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddGround(physics, world);

    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(MakeConfig(), { 0.0f, 0.0f, 0.0f }));
    controller.SetLook(0.0f, 0.0f);

    EXPECT_FLOAT_EQ(controller.GetCameraDistance(), 4.2f);
    controller.Update(0.0f, {}, camera);
    EXPECT_NEAR(camera.Position.Z, -4.2f, 0.02f);

    controller.SetCameraDistance(2.5f);
    EXPECT_FLOAT_EQ(controller.GetCameraDistance(), 2.5f);
    controller.Update(0.0f, {}, camera);
    EXPECT_NEAR(camera.Position.Z, -2.5f, 0.02f);
    EXPECT_NEAR(controller.GetSnapshot().CameraPosition.Z, -2.5f, 0.02f);

    controller.SetCameraDistance(0.0f);
    EXPECT_FLOAT_EQ(controller.GetCameraDistance(), 1.2f);
    controller.Update(0.0f, {}, camera);
    EXPECT_NEAR(camera.Position.Z, -1.2f, 0.02f);

    controller.SetCameraDistance(100.0f);
    EXPECT_FLOAT_EQ(controller.GetCameraDistance(), 8.0f);
    controller.Update(0.0f, {}, camera);
    EXPECT_NEAR(camera.Position.Z, -8.0f, 0.02f);

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
}

TEST(Demo001CharacterTests, BuildCharacterInputCollectsWheelDeltaAndKeepsLook)
{
    Input::WindowsInput input;
    Game::InputActionMap actions;

    CharacterInput initial = BuildCharacterInput(input, actions, 0.0f);
    EXPECT_FLOAT_EQ(initial.WheelDelta, 0.0f);

    input.OnMouseWheel(120);
    CharacterInput zoomed = BuildCharacterInput(input, actions, 0.0f);
    EXPECT_FLOAT_EQ(zoomed.WheelDelta, 120.0f);

    input.OnMouseWheel(-240);
    CharacterInput reversed = BuildCharacterInput(input, actions, 0.0f);
    EXPECT_FLOAT_EQ(reversed.WheelDelta, -120.0f);

    input.OnMouseButtonDown(1);
    input.OnMouseMove(0, 0);
    input.OnMouseMove(100, 20);
    CharacterInput looked = BuildCharacterInput(input, actions, 0.0f, 0.003f);
    EXPECT_GT(looked.LookDeltaYaw, 0.0f);
    EXPECT_LT(looked.LookDeltaPitch, 0.0f);
    EXPECT_FLOAT_EQ(looked.WheelDelta, -120.0f);
}

TEST(Demo001CharacterTests, Demo001ConfigUsesContractDefaults)
{
    const Demo001::Demo001Config config;
    EXPECT_NEAR(config.SpawnFeetPosition.X, 6.0f, 1.0e-5f);
    EXPECT_NEAR(config.SpawnFeetPosition.Y, 0.0f, 1.0e-5f);
    EXPECT_NEAR(config.SpawnFeetPosition.Z, 18.0f, 1.0e-5f);
    EXPECT_FLOAT_EQ(config.SpawnYaw, 3.14159265f);
    EXPECT_FLOAT_EQ(config.MinCameraDistance, 1.2f);
    EXPECT_FLOAT_EQ(config.MaxCameraDistance, 8.0f);
    EXPECT_FLOAT_EQ(config.WheelStep, 0.45f);
    EXPECT_FLOAT_EQ(config.CameraLookSpeed, 0.003f);
    EXPECT_EQ(config.ScenePath, "Content/Scenes/Demo001Manor.scene.json");
    EXPECT_EQ(config.SaveSlot, "default");
    EXPECT_TRUE(config.StartInCharacterMode);
}

TEST(Demo001CharacterTests, Demo001ConfigParsesCommandLineOptions)
{
    char app[] = "AetherDemo001.exe";
    char spawn[] = "--spawn=1.5,2.5,3.5";
    char character[] = "--character";
    char scene[] = "--scene=Content/Demo001/Scenes/custom.scene.json";
    char slot[] = "--save-slot=manor_test";
    char unknown[] = "--unknown=ignored";
    char* argv[] = { app, spawn, character, scene, slot, unknown };

    const auto config = Demo001::Demo001Config::FromCommandLine(6, argv);
    EXPECT_NEAR(config.SpawnFeetPosition.X, 1.5f, 1.0e-5f);
    EXPECT_NEAR(config.SpawnFeetPosition.Y, 2.5f, 1.0e-5f);
    EXPECT_NEAR(config.SpawnFeetPosition.Z, 3.5f, 1.0e-5f);
    EXPECT_TRUE(config.StartInCharacterMode);
    EXPECT_EQ(config.ScenePath, "Content/Demo001/Scenes/custom.scene.json");
    EXPECT_EQ(config.SaveSlot, "manor_test");
    EXPECT_FLOAT_EQ(config.WheelStep, 0.45f);

    char malformed[] = "--spawn=1,2";
    char* badArgv[] = { app, malformed };
    const auto fallback = Demo001::Demo001Config::FromCommandLine(2, badArgv);
    EXPECT_NEAR(fallback.SpawnFeetPosition.X, 6.0f, 1.0e-5f);
    EXPECT_NEAR(fallback.SpawnFeetPosition.Y, 0.0f, 1.0e-5f);
    EXPECT_NEAR(fallback.SpawnFeetPosition.Z, 18.0f, 1.0e-5f);
}

} // namespace
