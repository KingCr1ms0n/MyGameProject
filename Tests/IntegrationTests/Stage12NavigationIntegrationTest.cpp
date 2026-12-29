#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>

#include "Gameplay/Character/CharacterController.h"
#include "Gameplay/Navigation/NavigationSystem.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Scene/Camera.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"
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
using SceneWorld = Aether::Scene::World;

class FlatTerrain final : public Aether::World::ITerrainQuery
{
public:
    float HeightAt(float, float) const noexcept override { return 0.0f; }
    Vector3 NormalAt(float, float) const noexcept override {
        return Vector3(0.0f, 1.0f, 0.0f);
    }
    uint32_t LayerAt(float, float, float* outWeights, uint32_t maxLayers) const noexcept override
    {
        if (outWeights && maxLayers > 0) outWeights[0] = 1.0f;
        return 1u;
    }
    bool HasTerrain() const noexcept override { return true; }
};

Entity AddStaticBox(SceneWorld& world, const char* name,
    const Vector3& center, const Vector3& halfExtents)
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

float DistanceToBoxXZ(const Vector3& p, const Vector3& lo, const Vector3& hi)
{
    const float dx = std::max({ lo.X - p.X, 0.0f, p.X - hi.X });
    const float dz = std::max({ lo.Z - p.Z, 0.0f, p.Z - hi.Z });
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

// OW-017 integration acceptance: Jolt CharacterVirtual follows a Detour
// funnel-smoothed path around a dynamic obstacle from A to B without
// penetrating the ground or the blocking wall.
TEST(Stage12NavigationIntegrationTest, CharacterFollowsNavPathWithoutPenetration)
{
    FlatTerrain terrain;
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    SceneWorld world;
    AddStaticBox(world, "Ground", { 32.0f, -0.1f, 32.0f }, { 40.0f, 0.1f, 40.0f });
    const Vector3 wallCenter{ 32.0f, 1.5f, 32.0f };
    const Vector3 wallHalf{ 12.0f, 1.5f, 1.0f };
    AddStaticBox(world, "Wall", wallCenter, wallHalf);
    ASSERT_TRUE(physics.SyncWorld(world));

    NavMeshConfig config;
    config.VoxelSize = 0.5f;
    config.VoxelHeight = 0.15f;
    // Navigation agent radius exceeds the physics capsule radius (0.35 m) so
    // waypoint steering keeps a safety margin around obstacle corners.
    config.AgentRadius = 0.6f;
    NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(config, &terrain));
    NavObstacleBox wall;
    wall.Id = 1u;
    wall.Min = wallCenter - wallHalf;
    wall.Max = wallCenter + wallHalf;
    ASSERT_TRUE(nav.AddDynamicObstacle(wall.Id, wall));
    ASSERT_TRUE(nav.BakeCell(NavCellCoord{ 0, 0 }));

    const Vector3 start(32.0f, 0.0f, 20.0f);
    const Vector3 goal(32.0f, 0.0f, 44.0f);
    const NavPathResult path = nav.FindPath(start, goal);
    ASSERT_TRUE(path.Success);
    ASSERT_GT(path.Points.size(), 2u);
    // A direct line crosses the wall; the planned path must detour around it.
    EXPECT_FALSE(nav.HasLineOfSight(start, goal));

    CharacterComponent characterConfig;
    characterConfig.Mode = CharacterComponent::ControlMode::Character;
    characterConfig.WalkSpeed = 3.5f;
    characterConfig.RunSpeed = 7.0f;
    characterConfig.Gravity = -18.0f;
    CharacterController controller(physics);
    ASSERT_TRUE(controller.Initialize(characterConfig, start, &terrain));
    Renderer::Camera camera;

    NavMeshStats statsBefore = nav.GetStats();
    constexpr float CapsuleRadius = 0.35f;
    std::size_t waypointIndex = 1;
    bool penetrated = false;
    bool fellThroughGround = false;
    for (int frame = 0; frame < 1200; ++frame)
    {
        const CharacterSnapshot snap = controller.GetSnapshot();
        if ((snap.FeetPosition - goal).Length() < 1.0f)
        {
            break;
        }
        while (waypointIndex + 1 < path.Points.size())
        {
            const Vector3& target = path.Points[waypointIndex].Position;
            const Vector3 toTarget(target.X - snap.FeetPosition.X,
                0.0f, target.Z - snap.FeetPosition.Z);
            if (toTarget.Length() < 1.2f)
            {
                ++waypointIndex;
            }
            else
            {
                break;
            }
        }
        Vector3 target = path.Points[waypointIndex].Position;
        if (waypointIndex + 1 == path.Points.size())
        {
            target = goal;
        }
        CharacterInput input;
        input.MoveDirection = target - snap.FeetPosition;
        input.MoveDirection.Y = 0.0f;
        input.Sprint = true;
        controller.Update(1.0f / 60.0f, input, camera);

        const CharacterSnapshot after = controller.GetSnapshot();
        if (DistanceToBoxXZ(after.FeetPosition, wall.Min, wall.Max) <
            CapsuleRadius - 0.05f)
        {
            penetrated = true;
        }
        if (after.FeetPosition.Y < terrain.HeightAt(after.FeetPosition.X,
            after.FeetPosition.Z) - 0.1f)
        {
            fellThroughGround = true;
        }
    }

    const CharacterSnapshot finalState = controller.GetSnapshot();
    EXPECT_FALSE(penetrated);
    EXPECT_FALSE(fellThroughGround);
    EXPECT_LT((finalState.FeetPosition - goal).Length(), 1.5f);
    EXPECT_TRUE(finalState.Grounded);
    EXPECT_EQ(nav.GetStats().RebuildCount, statsBefore.RebuildCount);

    controller.Shutdown();
    nav.Shutdown();
    physics.Shutdown();
}
