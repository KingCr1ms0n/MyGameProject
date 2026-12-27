#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "Physics/PhysicsWorld.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::Physics;
using namespace Aether::Scene;
using namespace Aether::Scene::Serialization;

Entity AddBody(
    World& world, const char* name, const Vector3& position,
    const PhysicsComponent& physics)
{
    Entity entity = world.CreateEntity(name);
    TransformComponent transform;
    transform.Position = position;
    transform.RefreshLocal();
    world.AddComponent<TransformComponent>(entity.GetId(), transform);
    world.AddComponent<PhysicsComponent>(entity.GetId(), physics);
    return entity;
}

TEST(Stage8PhysicsTests, DynamicSphereFallsOntoStaticGroundAndStops)
{
    PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    EXPECT_TRUE(physics.IsInitialized());

    World world;
    PhysicsComponent ground;
    ground.Shape = PhysicsComponent::ShapeType::Box;
    ground.Motion = PhysicsComponent::MotionType::Static;
    ground.HalfExtents = { 10.0f, 0.1f, 10.0f };
    ground.Layer = 0;
    AddBody(world, "Ground", { 0.0f, -0.1f, 0.0f }, ground);

    PhysicsComponent sphere;
    sphere.Shape = PhysicsComponent::ShapeType::Sphere;
    sphere.Motion = PhysicsComponent::MotionType::Dynamic;
    sphere.Radius = 0.5f;
    sphere.Mass = 2.0f;
    sphere.Layer = 1;
    Entity ball = AddBody(world, "Ball", { 0.0f, 3.0f, 0.0f }, sphere);

    ASSERT_TRUE(physics.SyncWorld(world));
    EXPECT_EQ(physics.GetBodyCount(), 2u);
    for (int i = 0; i < 180; ++i)
    {
        physics.Step(1.0f / 60.0f, world);
    }
    const auto* transform = world.GetComponent<TransformComponent>(ball.GetId());
    ASSERT_NE(transform, nullptr);
    EXPECT_NEAR(transform->Position.Y, 0.4f, 0.08f); // ground top 0 + radius 0.5 - collision slop
    EXPECT_GT(physics.PollEvents().size(), 0u);

    physics.Shutdown();
    EXPECT_FALSE(physics.IsInitialized());
    world.Clear();
}

TEST(Stage8PhysicsTests, RayCastApplyImpulseAndPhysicsEvents)
{
    PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    World world;

    PhysicsComponent ground;
    ground.HalfExtents = { 10.0f, 0.1f, 10.0f };
    ground.Layer = 0;
    Entity floor = AddBody(world, "Floor", { 0.0f, -0.1f, 0.0f }, ground);

    PhysicsComponent sensor;
    sensor.Shape = PhysicsComponent::ShapeType::Box;
    sensor.Motion = PhysicsComponent::MotionType::Static;
    sensor.HalfExtents = { 1.0f, 1.0f, 1.0f };
    sensor.IsSensor = true;
    sensor.Layer = 2;
    Entity trigger = AddBody(world, "Trigger", { 0.0f, 1.0f, 0.0f }, sensor);

    PhysicsComponent ball;
    ball.Shape = PhysicsComponent::ShapeType::Sphere;
    ball.Motion = PhysicsComponent::MotionType::Dynamic;
    ball.Radius = 0.25f;
    ball.Mass = 1.0f;
    ball.Layer = 1;
    Entity dynamic = AddBody(world, "Dynamic", { 0.0f, 3.0f, 0.0f }, ball);

    ASSERT_TRUE(physics.SyncWorld(world));
    RayCastHit hit;
    ASSERT_TRUE(physics.RayCast({ 0.0f, 5.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f, hit));
    // Top of the dynamic sphere at y = 3 + 0.25 is hit first.
    EXPECT_EQ(hit.Entity, dynamic.GetId());
    EXPECT_NEAR(hit.Distance, 1.75f, 0.05f);

    bool sawTriggerContact = false;
    for (int i = 0; i < 120; ++i)
    {
        physics.Step(1.0f / 60.0f, world);
        for (const auto& event : physics.PollEvents())
        {
            if (event.Type == PhysicsEventType::ContactAdded &&
                ((event.EntityA == trigger.GetId() && event.EntityB == dynamic.GetId()) ||
                 (event.EntityB == trigger.GetId() && event.EntityA == dynamic.GetId())))
            {
                sawTriggerContact = true;
            }
        }
    }
    EXPECT_TRUE(sawTriggerContact);

    ASSERT_TRUE(physics.ApplyImpulse(dynamic.GetId(), { 3.0f, 0.0f, 0.0f }));
    const float xBefore = world.GetComponent<TransformComponent>(dynamic.GetId())->Position.X;
    for (int i = 0; i < 30; ++i)
    {
        physics.Step(1.0f / 60.0f, world);
    }
    EXPECT_GT(world.GetComponent<TransformComponent>(dynamic.GetId())->Position.X, xBefore);

    physics.Shutdown();
    world.Clear();
}

TEST(Stage8PhysicsTests, PhysicsComponentRoundTripsThroughSceneSerializer)
{
    World world;
    PhysicsComponent body;
    body.Shape = PhysicsComponent::ShapeType::Capsule;
    body.Motion = PhysicsComponent::MotionType::Dynamic;
    body.Radius = 0.35f;
    body.HalfHeight = 0.6f;
    body.Mass = 7.5f;
    body.Layer = 1;
    AddBody(world, "Player", { 1.0f, 2.0f, 3.0f }, body);

    std::string json, error;
    ASSERT_TRUE(SceneSerializer::SaveToString(world, nullptr, "PhysicsRoundTrip", json, error))
        << error;
    World reloaded;
    ASSERT_TRUE(SceneSerializer::LoadFromString(reloaded, nullptr, json, error)) << error;
    const auto* copy = reloaded.GetComponent<PhysicsComponent>(reloaded.GetEntityIds()[0]);
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->Shape, PhysicsComponent::ShapeType::Capsule);
    EXPECT_EQ(copy->Motion, PhysicsComponent::MotionType::Dynamic);
    EXPECT_FLOAT_EQ(copy->Radius, 0.35f);
    EXPECT_FLOAT_EQ(copy->Mass, 7.5f);
    EXPECT_EQ(copy->Layer, 1u);
}

} // namespace
