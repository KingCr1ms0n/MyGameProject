#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Core/Math/Vector3.h"
#include "Gameplay/Character/CharacterController.h"
#include "Gameplay/Character/CharacterTypes.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Scene/Camera.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using namespace Aether;
using namespace Aether::Gameplay;
using Aether::Scene::CharacterComponent;
using Aether::Scene::PhysicsComponent;
using Aether::Scene::TerrainComponent;
using Aether::Scene::TransformComponent;
using SceneWorld = Aether::Scene::World;

// Mirrors Demo001/Source/Main/main.cpp::SceneTerrainBridge so the validation
// exercises the exact terrain query contract used by the runtime.
class ManorTerrainQuery final : public World::ITerrainQuery
{
public:
    explicit ManorTerrainQuery(const TerrainComponent* terrain) noexcept
        : m_terrain(terrain) {}

    float HeightAt(float x, float z) const noexcept override
    {
        return m_terrain ? m_terrain->HeightAt(x, z) : 0.0f;
    }
    Math::Vector3 NormalAt(float x, float z) const noexcept override
    {
        return m_terrain ? m_terrain->NormalAt(x, z)
                         : Math::Vector3{ 0.0f, 1.0f, 0.0f };
    }
    uint32_t LayerAt(float x, float z, float* weights, uint32_t maxLayers) const noexcept override
    {
        return m_terrain ? m_terrain->LayerAt(x, z, weights, maxLayers) : 0u;
    }
    bool HasTerrain() const noexcept override
    {
        return m_terrain && m_terrain->IsValid();
    }

private:
    const TerrainComponent* m_terrain = nullptr;
};

// Synthetic slope used to exercise the steep-slope rejection branch with the
// exact Demo001 character configuration (48-degree limit).
class SyntheticSlopeQuery final : public World::ITerrainQuery
{
public:
    explicit SyntheticSlopeQuery(float grade) noexcept : m_grade(grade) {}

    float HeightAt(float x, float) const noexcept override { return m_grade * x; }
    Math::Vector3 NormalAt(float, float) const noexcept override
    {
        const float inv = 1.0f / std::sqrt(m_grade * m_grade + 1.0f);
        return { -m_grade * inv, inv, 0.0f };
    }
    uint32_t LayerAt(float, float, float*, uint32_t) const noexcept override { return 0u; }
    bool HasTerrain() const noexcept override { return true; }

private:
    float m_grade = 0.0f;
};

struct ManorContext
{
    SceneWorld world;
    Physics::PhysicsWorld physics;
    const TerrainComponent* terrain = nullptr;
    CharacterComponent config;
    ManorTerrainQuery terrainQuery{ nullptr };

    bool Load()
    {
        std::string error;
        if (!Scene::Serialization::SceneSerializer::LoadFromFile(
                world, nullptr, AETHER_DEMO001_SCENE_PATH, error))
        {
            ADD_FAILURE() << "Failed to load Demo001 scene: " << error;
            return false;
        }
        world.ForEachComponent<TerrainComponent>(
            [this](Scene::EntityId, const TerrainComponent& component)
        {
            terrain = &component;
        });
        world.ForEachComponent<CharacterComponent>(
            [this](Scene::EntityId, const CharacterComponent& component)
        {
            config = component;
        });
        terrainQuery = ManorTerrainQuery{ terrain };
        if (!physics.Initialize())
        {
            ADD_FAILURE() << "PhysicsWorld::Initialize failed";
            return false;
        }
        if (!physics.SyncWorld(world))
        {
            ADD_FAILURE() << "PhysicsWorld::SyncWorld failed";
            return false;
        }
        return terrain != nullptr && terrain->IsValid();
    }

    ~ManorContext()
    {
        physics.Shutdown();
        world.Clear();
    }
};

Scene::EntityId AddStaticWall(
    ManorContext& ctx, const Math::Vector3& center, const Math::Vector3& halfExtents)
{
    const Scene::Entity entity = ctx.world.CreateEntity("CameraCollisionWall");
    TransformComponent transform;
    transform.Position = center;
    transform.RefreshLocal();
    ctx.world.AddComponent<TransformComponent>(entity.GetId(), transform);
    PhysicsComponent physicsComponent;
    physicsComponent.Shape = PhysicsComponent::ShapeType::Box;
    physicsComponent.Motion = PhysicsComponent::MotionType::Static;
    physicsComponent.HalfExtents = halfExtents;
    ctx.world.AddComponent<PhysicsComponent>(entity.GetId(), physicsComponent);
    EXPECT_TRUE(ctx.physics.SyncWorld(ctx.world));
    return entity.GetId();
}

float DistanceTo(const Math::Vector3& a, const Math::Vector3& b) noexcept
{
    return (a - b).Length();
}

struct WalkStats
{
    int Frames = 0;
    int SwimmingFrames = 0;
    int GroundPenetrations = 0;
    int FloatingFrames = 0;
    int SteepGroundFrames = 0;
    int CameraTerrainPenetrations = 0;
    float MaxGroundError = 0.0f;
    float MaxSlope = 0.0f;
    float MinCameraClearance = 1.0e9f;
    float Traveled = 0.0f;
};

// Walks toward a target using the same dt-clamped stepping as the runtime.
void WalkToward(CharacterController& controller, Renderer::Camera& camera,
    const World::ITerrainQuery& terrain, const Math::Vector3& target,
    float dt, int maxFrames, WalkStats& stats)
{
    for (int frame = 0; frame < maxFrames; ++frame)
    {
        const auto before = controller.GetSnapshot().FeetPosition;
        Math::Vector3 toTarget = target - before;
        toTarget.Y = 0.0f;
        if (toTarget.Length() < 0.35f) break;
        toTarget = toTarget.Normalize();

        CharacterInput input;
        input.MoveDirection = toTarget;
        controller.Update(dt, input, camera);

        const auto snapshot = controller.GetSnapshot();
        const float terrainY = terrain.HeightAt(
            snapshot.FeetPosition.X, snapshot.FeetPosition.Z);
        const float groundError = snapshot.FeetPosition.Y - terrainY;
        ++stats.Frames;
        stats.Traveled += DistanceTo(before, snapshot.FeetPosition);
        stats.MaxSlope = std::max(stats.MaxSlope, snapshot.SlopeDegrees);
        if (snapshot.Swimming)
        {
            ++stats.SwimmingFrames;
            continue;
        }
        stats.MaxGroundError = std::max(stats.MaxGroundError, std::fabs(groundError));
        if (groundError < -0.05f) ++stats.GroundPenetrations;
        if (snapshot.Grounded && groundError > 0.15f) ++stats.FloatingFrames;
        if (snapshot.Grounded && snapshot.SlopeDegrees > 48.5f) ++stats.SteepGroundFrames;

        const float cameraGroundY = terrain.HeightAt(
            camera.Position.X, camera.Position.Z);
        const float cameraClearance = camera.Position.Y - cameraGroundY;
        stats.MinCameraClearance = std::min(stats.MinCameraClearance, cameraClearance);
        if (cameraClearance < 0.20f) ++stats.CameraTerrainPenetrations;
    }
}

} // namespace

TEST(Demo001ControlValidationTests, ManorTerrainSlopeSurvey)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());
    ASSERT_GT(ctx.config.MaxSlopeDegrees, 0.0f);

    const float half = ctx.terrain->WorldSize * 0.5f;
    const float step = ctx.terrain->Spacing();
    std::vector<float> slopes;
    float minHeight = 1.0e9f;
    float maxHeight = -1.0e9f;
    for (float z = -half + step; z <= half - step; z += step * 2.0f)
    {
        for (float x = -half + step; x <= half - step; x += step * 2.0f)
        {
            slopes.push_back(ctx.terrainQuery.NormalAt(x, z).Y);
            const float h = ctx.terrainQuery.HeightAt(x, z);
            minHeight = std::min(minHeight, h);
            maxHeight = std::max(maxHeight, h);
        }
    }
    std::vector<float> degrees;
    degrees.reserve(slopes.size());
    for (float ny : slopes)
    {
        degrees.push_back(std::acos(Math::Clamp(ny, -1.0f, 1.0f)) * (180.0f / Math::kPi));
    }
    std::sort(degrees.begin(), degrees.end());
    const auto percentile = [&](float p)
    {
        const std::size_t idx = std::min(degrees.size() - 1u,
            static_cast<std::size_t>(p * static_cast<float>(degrees.size() - 1u)));
        return degrees[idx];
    };
    const float maxSlope = degrees.back();
    const int overLimit = static_cast<int>(std::count_if(degrees.begin(), degrees.end(),
        [&](float d) { return d > ctx.config.MaxSlopeDegrees; }));
    const int overVegetationLimit = static_cast<int>(std::count_if(degrees.begin(), degrees.end(),
        [](float d) { return d > 32.0f; }));

    GTEST_LOG_(INFO) << "M8-01 terrain survey: samples=" << degrees.size()
        << ", height=[" << minHeight << ", " << maxHeight << "]m"
        << ", slope p50=" << percentile(0.50f) << "deg"
        << ", p90=" << percentile(0.90f) << "deg"
        << ", p99=" << percentile(0.99f) << "deg"
        << ", max=" << maxSlope << "deg"
        << ", >" << ctx.config.MaxSlopeDegrees << "deg=" << overLimit
        << ", >32deg=" << overVegetationLimit
        << ", characterMaxSlope=" << ctx.config.MaxSlopeDegrees << "deg";

    EXPECT_GT(degrees.size(), 1000u);
    EXPECT_NEAR(ctx.config.MaxSlopeDegrees, 48.0f, 1.0e-4f);
    EXPECT_LT(percentile(0.99f), ctx.config.MaxSlopeDegrees);
    EXPECT_LT(maxSlope, 90.0f);
}

TEST(Demo001ControlValidationTests, WalkableSlopeFollowsTerrainWithoutFloating)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());

    Renderer::Camera camera;
    CharacterController controller(ctx.physics);
    const float startY = ctx.terrainQuery.HeightAt(10.0f, 72.0f);
    ASSERT_TRUE(controller.Initialize(ctx.config, { 10.0f, startY, 72.0f },
        &ctx.terrainQuery));
    controller.SetCameraDistance(ctx.config.CameraDistance);
    controller.SetLook(Math::kPi, -0.14f);
    controller.Update(0.0f, {}, camera);

    WalkStats stats;
    WalkToward(controller, camera, ctx.terrainQuery, { 8.0f, 0.0f, 63.0f },
        1.0f / 30.0f, 180, stats);
    WalkToward(controller, camera, ctx.terrainQuery, { 4.0f, 0.0f, 54.0f },
        1.0f / 30.0f, 180, stats);
    WalkToward(controller, camera, ctx.terrainQuery, { 0.0f, 0.0f, 42.0f },
        1.0f / 30.0f, 240, stats);

    GTEST_LOG_(INFO) << "M8-01 walkable slope: frames=" << stats.Frames
        << ", traveled=" << stats.Traveled << "m"
        << ", maxGroundError=" << stats.MaxGroundError << "m"
        << ", maxSlope=" << stats.MaxSlope << "deg"
        << ", swimmingFrames=" << stats.SwimmingFrames
        << ", minCameraClearance=" << stats.MinCameraClearance << "m";

    EXPECT_GT(stats.Traveled, 20.0f);
    EXPECT_EQ(stats.GroundPenetrations, 0);
    EXPECT_EQ(stats.FloatingFrames, 0);
    EXPECT_EQ(stats.SteepGroundFrames, 0);
    EXPECT_EQ(stats.CameraTerrainPenetrations, 0);
    EXPECT_LT(stats.MaxGroundError, 0.16f);
    EXPECT_LT(stats.MaxSlope, ctx.config.MaxSlopeDegrees + 0.5f);
    controller.Shutdown();
}

TEST(Demo001ControlValidationTests, SteepSlopeBlocksUphillAndAllowsSlideDown)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());

    SyntheticSlopeQuery steep(1.732f); // ~60.0 degrees, above the 48-degree limit
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(ctx.config, { 0.0f, 0.0f, 0.0f }, &steep));
    controller.SetLook(0.0f, -0.14f);

    CharacterInput uphill;
    uphill.MoveDirection = { 1.0f, 0.0f, 0.0f };
    for (int i = 0; i < 60; ++i)
    {
        controller.Update(1.0f / 30.0f, uphill, camera);
    }
    const auto uphillSnapshot = controller.GetSnapshot();
    GTEST_LOG_(INFO) << "M8-01 steep uphill: slope=" << uphillSnapshot.SlopeDegrees
        << "deg, grounded=" << uphillSnapshot.Grounded
        << ", x=" << uphillSnapshot.FeetPosition.X
        << ", terrainY=" << steep.HeightAt(uphillSnapshot.FeetPosition.X,
            uphillSnapshot.FeetPosition.Z);

    EXPECT_GT(uphillSnapshot.SlopeDegrees, ctx.config.MaxSlopeDegrees);
    EXPECT_FALSE(uphillSnapshot.Grounded);
    EXPECT_LT(uphillSnapshot.FeetPosition.X, 0.5f);
    EXPECT_GE(uphillSnapshot.FeetPosition.Y,
        steep.HeightAt(uphillSnapshot.FeetPosition.X, uphillSnapshot.FeetPosition.Z) - 0.05f);

    CharacterInput downhill;
    downhill.MoveDirection = { -1.0f, 0.0f, 0.0f };
    for (int i = 0; i < 60; ++i)
    {
        controller.Update(1.0f / 30.0f, downhill, camera);
    }
    const auto downhillSnapshot = controller.GetSnapshot();
    GTEST_LOG_(INFO) << "M8-01 steep downhill: x=" << downhillSnapshot.FeetPosition.X
        << ", y=" << downhillSnapshot.FeetPosition.Y;
    EXPECT_LT(downhillSnapshot.FeetPosition.X, -1.0f);
    EXPECT_GE(downhillSnapshot.FeetPosition.Y,
        steep.HeightAt(downhillSnapshot.FeetPosition.X, downhillSnapshot.FeetPosition.Z) - 0.05f);

    controller.Shutdown();
    physics.Shutdown();
}

TEST(Demo001ControlValidationTests, CameraCollisionRetractsAgainstWallAndRestores)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());

    Renderer::Camera camera;
    CharacterController controller(ctx.physics);
    const float startY = ctx.terrainQuery.HeightAt(0.0f, 6.0f);
    ASSERT_TRUE(controller.Initialize(ctx.config, { 0.0f, startY, 6.0f },
        &ctx.terrainQuery));
    controller.SetLook(0.0f, 0.0f);
    controller.Update(0.0f, {}, camera);
    const auto pivot = controller.GetSnapshot().FeetPosition +
        Math::Vector3(0.0f, ctx.config.EyeHeight, 0.0f);
    const float baselineDistance = DistanceTo(pivot, camera.Position);
    EXPECT_NEAR(baselineDistance, ctx.config.CameraDistance, 0.05f);

    const Math::Vector3 toCamera = camera.Position - pivot;
    const Scene::EntityId wallId = AddStaticWall(ctx,
        pivot + toCamera * 0.45f, { 3.0f, 3.0f, 0.15f });
    controller.Update(0.0f, {}, camera);

    const auto retracted = camera.Position;
    const float retractedDistance = DistanceTo(pivot, retracted);
    Physics::RayCastHit hit;
    const bool blocked = ctx.physics.RayCast(pivot,
        (retracted - pivot).Normalize(), retractedDistance, hit);
    GTEST_LOG_(INFO) << "M8-01 camera collision: baseline=" << baselineDistance
        << "m, retracted=" << retractedDistance
        << "m, padding=" << ctx.config.CameraCollisionPadding
        << "m, rayBlocked=" << blocked;

    EXPECT_LT(retractedDistance, baselineDistance - 1.0f);
    EXPECT_GE(retractedDistance, 0.3f - 1.0e-3f);
    EXPECT_FALSE(blocked);

    ctx.world.GetEntity(wallId).Destroy();
    ASSERT_TRUE(ctx.physics.SyncWorld(ctx.world));
    controller.Update(0.0f, {}, camera);
    EXPECT_NEAR(DistanceTo(pivot, camera.Position), ctx.config.CameraDistance, 0.05f);
    controller.Shutdown();
}

TEST(Demo001ControlValidationTests, CameraZoomBoundsAndTerrainOcclusion)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());

    Renderer::Camera camera;
    CharacterController controller(ctx.physics);
    const float startY = ctx.terrainQuery.HeightAt(0.0f, 6.0f);
    ASSERT_TRUE(controller.Initialize(ctx.config, { 0.0f, startY, 6.0f },
        &ctx.terrainQuery));
    controller.SetCameraDistance(0.5f);
    EXPECT_FLOAT_EQ(controller.GetCameraDistance(), 1.2f);
    controller.SetCameraDistance(100.0f);
    EXPECT_FLOAT_EQ(controller.GetCameraDistance(), 8.0f);
    controller.SetCameraDistance(ctx.config.CameraDistance);
    EXPECT_FLOAT_EQ(controller.GetCameraDistance(), ctx.config.CameraDistance);

    float minClearance = 1.0e9f;
    int samples = 0;
    int terrainClamps = 0;
    for (float x = -60.0f; x <= 60.0f; x += 12.0f)
    {
        for (float z = -60.0f; z <= 60.0f; z += 12.0f)
        {
            const float y = ctx.terrainQuery.HeightAt(x, z);
            controller.SetFeetPosition({ x, y, z });
            for (float yaw = 0.0f; yaw < 2.0f * Math::kPi; yaw += Math::kHalfPi)
            {
                controller.SetLook(yaw, -0.35f);
                controller.Update(0.0f, {}, camera);
                const float groundY = ctx.terrainQuery.HeightAt(
                    camera.Position.X, camera.Position.Z);
                const float clearance = camera.Position.Y - groundY;
                minClearance = std::min(minClearance, clearance);
                if (std::fabs(clearance - 0.25f) < 0.01f) ++terrainClamps;
                ++samples;
                EXPECT_GE(clearance, 0.20f)
                    << "at feet=(" << x << "," << y << "," << z << ") yaw=" << yaw;
            }
        }
    }
    GTEST_LOG_(INFO) << "M8-01 camera terrain occlusion: samples=" << samples
        << ", minClearance=" << minClearance
        << "m, terrainClamps=" << terrainClamps
        << ", zoomRange=[1.2, 8.0]m";
    EXPECT_GT(samples, 100);
    controller.Shutdown();
}

TEST(Demo001ControlValidationTests, CameraTerrainClampLiftsCameraAboveSlope)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());

    SyntheticSlopeQuery slope(1.0f); // 45 degrees, within the 48-degree walkable limit
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    Renderer::Camera camera;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(ctx.config, { 0.0f, 0.0f, 0.0f }, &slope));
    controller.SetLook(-Math::kHalfPi, 0.0f); // look toward -X, camera sits uphill at +X
    controller.Update(0.0f, {}, camera);

    const float cameraGroundY = slope.HeightAt(camera.Position.X, camera.Position.Z);
    const float clearance = camera.Position.Y - cameraGroundY;
    GTEST_LOG_(INFO) << "M8-01 camera terrain clamp: camera=(" << camera.Position.X
        << "," << camera.Position.Y << "," << camera.Position.Z
        << "), ground=" << cameraGroundY << "m, clearance=" << clearance << "m";
    EXPECT_GT(camera.Position.X, 3.0f);
    EXPECT_NEAR(clearance, 0.25f, 0.02f);
    controller.Shutdown();
    physics.Shutdown();
}

TEST(Demo001ControlValidationTests, JumpGravityGroundDetectionAndLookFollow)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());

    Renderer::Camera camera;
    CharacterController controller(ctx.physics);
    const float startY = ctx.terrainQuery.HeightAt(0.0f, 6.0f);
    ASSERT_TRUE(controller.Initialize(ctx.config, { 0.0f, startY, 6.0f },
        &ctx.terrainQuery));
    controller.SetLook(0.0f, -0.14f);
    controller.Update(0.0f, {}, camera);
    // Let Jolt CharacterVirtual settle on the ground before testing jump input,
    // matching the runtime where input arrives after several frames.
    for (int i = 0; i < 10; ++i)
    {
        controller.Update(1.0f / 30.0f, {}, camera);
    }
    ASSERT_TRUE(controller.GetSnapshot().Grounded);

    CharacterInput jump;
    jump.JumpPressed = true;
    controller.Update(1.0f / 30.0f, jump, camera);
    EXPECT_EQ(controller.GetSnapshot().State, MovementState::Jump);
    float peakY = controller.GetSnapshot().FeetPosition.Y;
    for (int i = 0; i < 45; ++i)
    {
        controller.Update(1.0f / 30.0f, {}, camera);
        peakY = std::max(peakY, controller.GetSnapshot().FeetPosition.Y);
    }
    const auto landed = controller.GetSnapshot();
    GTEST_LOG_(INFO) << "M8-01 jump/gravity: startY=" << startY
        << "m, peakY=" << peakY << "m, landedY=" << landed.FeetPosition.Y
        << "m, grounded=" << landed.Grounded;
    EXPECT_GT(peakY, startY + 0.6f);
    EXPECT_TRUE(landed.Grounded);
    EXPECT_NEAR(landed.FeetPosition.Y,
        ctx.terrainQuery.HeightAt(landed.FeetPosition.X, landed.FeetPosition.Z), 0.05f);

    // Look rotation drives the third-person camera behind the character.
    controller.SetLook(Math::kHalfPi, 0.0f);
    controller.Update(0.0f, {}, camera);
    const auto pivot = landed.FeetPosition +
        Math::Vector3(0.0f, ctx.config.EyeHeight, 0.0f);
    EXPECT_LT(camera.Position.X, pivot.X - 3.0f);
    EXPECT_NEAR(camera.Position.Z, pivot.Z, 0.05f);
    controller.Shutdown();
}

TEST(Demo001ControlValidationTests, JumpWorksAtHighFrameRatesOnTerrainOnlyWorld)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());

    Renderer::Camera camera;
    CharacterController controller(ctx.physics);
    const float startY = ctx.terrainQuery.HeightAt(6.0f, 18.0f);
    ASSERT_TRUE(controller.Initialize(ctx.config, { 6.0f, startY, 18.0f },
        &ctx.terrainQuery));
    controller.SetLook(0.0f, -0.14f);
    controller.Update(0.0f, {}, camera);
    // At 240 Hz the first jump frame rises ~0.023 m, well below the 0.12 m
    // ground-snap threshold. SnapToTerrain must not cancel the ascent.
    constexpr float dt = 1.0f / 240.0f;
    for (int i = 0; i < 20; ++i)
    {
        controller.Update(dt, {}, camera);
    }
    ASSERT_TRUE(controller.GetSnapshot().Grounded);

    CharacterInput jump;
    jump.JumpPressed = true;
    controller.Update(dt, jump, camera);
    float peakY = controller.GetSnapshot().FeetPosition.Y;
    bool sawJumpState = false;
    for (int i = 0; i < 400; ++i)
    {
        controller.Update(dt, {}, camera);
        peakY = std::max(peakY, controller.GetSnapshot().FeetPosition.Y);
        if (controller.GetSnapshot().State == MovementState::Jump)
        {
            sawJumpState = true;
        }
    }
    GTEST_LOG_(INFO) << "M8-01 240Hz jump: startY=" << startY
        << "m, peakY=" << peakY << "m";
    EXPECT_GT(peakY, startY + 0.6f);
    EXPECT_TRUE(sawJumpState);
    EXPECT_TRUE(controller.GetSnapshot().Grounded);
    EXPECT_NEAR(controller.GetSnapshot().FeetPosition.Y,
        ctx.terrainQuery.HeightAt(controller.GetSnapshot().FeetPosition.X,
            controller.GetSnapshot().FeetPosition.Z), 0.05f);
    controller.Shutdown();
}

TEST(Demo001ControlValidationTests, ManorWalkthroughNoClippingOrFloating)
{
    ManorContext ctx;
    ASSERT_TRUE(ctx.Load());

    Renderer::Camera camera;
    CharacterController controller(ctx.physics);
    const float startY = ctx.terrainQuery.HeightAt(10.0f, 72.0f);
    ASSERT_TRUE(controller.Initialize(ctx.config, { 10.0f, startY, 72.0f },
        &ctx.terrainQuery));
    controller.SetLook(Math::kPi, -0.14f);
    controller.Update(0.0f, {}, camera);

    const std::vector<Math::Vector3> waypoints = {
        {  8.0f, 0.0f, 63.0f },
        {  4.0f, 0.0f, 54.0f },
        {  0.0f, 0.0f, 42.0f },
        { -4.0f, 0.0f, 32.0f },
        { -1.0f, 0.0f, 24.0f },
        {  3.0f, 0.0f, 16.0f },
        {  0.0f, 0.0f,  6.0f },
        {  0.0f, 0.0f, -2.0f }
    };
    WalkStats stats;
    for (const auto& waypoint : waypoints)
    {
        WalkToward(controller, camera, ctx.terrainQuery, waypoint,
            1.0f / 30.0f, 240, stats);
    }
    const auto finalSnapshot = controller.GetSnapshot();
    GTEST_LOG_(INFO) << "M8-01 manor walkthrough: frames=" << stats.Frames
        << ", traveled=" << stats.Traveled << "m"
        << ", swimmingFrames=" << stats.SwimmingFrames
        << ", maxGroundError=" << stats.MaxGroundError << "m"
        << ", maxSlope=" << stats.MaxSlope << "deg"
        << ", minCameraClearance=" << stats.MinCameraClearance << "m"
        << ", penetrations=" << stats.GroundPenetrations
        << ", floating=" << stats.FloatingFrames
        << ", steepGround=" << stats.SteepGroundFrames
        << ", cameraTerrainPenetrations=" << stats.CameraTerrainPenetrations
        << ", end=(" << finalSnapshot.FeetPosition.X << ","
        << finalSnapshot.FeetPosition.Y << "," << finalSnapshot.FeetPosition.Z << ")";

    EXPECT_GT(stats.Frames, 300);
    EXPECT_GT(stats.Traveled, 60.0f);
    EXPECT_EQ(stats.GroundPenetrations, 0);
    EXPECT_EQ(stats.FloatingFrames, 0);
    EXPECT_EQ(stats.SteepGroundFrames, 0);
    EXPECT_EQ(stats.CameraTerrainPenetrations, 0);
    EXPECT_LT(stats.MaxGroundError, 0.16f);
    EXPECT_LT(stats.MaxSlope, ctx.config.MaxSlopeDegrees + 0.5f);
    EXPECT_LT(finalSnapshot.FeetPosition.Z, 4.0f);
    controller.Shutdown();
}
