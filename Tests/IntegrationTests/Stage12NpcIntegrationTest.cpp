#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#include "Gameplay/AI/NpcSystem.h"
#include "Gameplay/Navigation/NavigationSystem.h"
#include "Physics/PhysicsWorld.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using namespace Aether;
using namespace Aether::Gameplay;

class FlatTerrain final : public Aether::World::ITerrainQuery
{
public:
    float HeightAt(float, float) const noexcept override { return 0.0f; }
    Math::Vector3 NormalAt(float, float) const noexcept override
    {
        return { 0.0f, 1.0f, 0.0f };
    }
    uint32_t LayerAt(float, float, float*, uint32_t) const noexcept override { return 0u; }
    bool HasTerrain() const noexcept override { return true; }
};

float DistanceXZ(const Math::Vector3& a, const Math::Vector3& b) noexcept
{
    const float dx = a.X - b.X;
    const float dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

TEST(Stage12NpcIntegrationTest, TwentyFourNpcsPathFindAvoidEachOtherAndSleepOnCellUnload)
{
    constexpr uint32_t kNpcCount = 24u;
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    FlatTerrain terrain;

    NavMeshConfig navConfig;
    navConfig.VoxelSize = 0.75f;
    navConfig.VoxelHeight = 0.2f;
    NavigationSystem navigation;
    ASSERT_TRUE(navigation.Initialize(navConfig, &terrain));
    ASSERT_TRUE(navigation.BakeCell(NavCellCoord{ 0, 0 }));

    NpcSystem npcs;
    NpcSystemConfig npcConfig;
    npcConfig.CellSize = 64.0f;
    npcConfig.MaxPathQueriesPerFrame = 6;
    npcConfig.MaxActiveAgents = 32;
    npcConfig.SeparationRadius = 1.4f;
    npcConfig.SeparationStrength = 2.5f;
    npcs.SetConfig(npcConfig);
    ASSERT_TRUE(npcs.Initialize(&physics, &navigation, &terrain));

    std::string error;
    ASSERT_TRUE(npcs.DefineBehavior("seek_goal",
        R"({"type":"selector","children":[
            {"type":"sequence","children":[
                {"type":"condition","name":"is_at_goal"},
                {"type":"action","name":"set_task_idle"},
                {"type":"action","name":"idle"}
            ]},
            {"type":"sequence","children":[
                {"type":"action","name":"set_task_patrol"},
                {"type":"action","name":"move_to_goal"}
            ]}
        ]})", error)) << error;

    std::vector<Math::Vector3> starts;
    std::vector<uint32_t> ids;
    for (uint32_t i = 0; i < kNpcCount; ++i)
    {
        const float row = static_cast<float>(i / 6);
        const float col = static_cast<float>(i % 6);
        const Math::Vector3 start{ 6.0f + col * 3.0f, 0.0f, 6.0f + row * 3.0f };
        const Math::Vector3 goal{ 50.0f - col * 3.0f, 0.0f, 50.0f - row * 3.0f };
        starts.push_back(start);
        Scene::NpcComponent component;
        component.BehaviorTree = "seek_goal";
        component.ArriveRadius = 0.8f;
        component.RepathInterval = 0.4f;
        component.WalkSpeed = 3.0f;
        const uint32_t id = npcs.RegisterNpc(Scene::EntityId::Invalid(),
            component, start, "Npc_" + std::to_string(i));
        ASSERT_NE(id, 0u);
        ASSERT_TRUE(npcs.AssignBehavior(id, "seek_goal"));
        ASSERT_TRUE(npcs.SetNpcGoal(id, goal));
        ids.push_back(id);
    }
    ASSERT_EQ(physics.GetCharacterCount(), kNpcCount);
    ASSERT_TRUE(npcs.IsCellActive(World::CellCoord{ 0, 0 }));

    const auto started = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 360; ++frame)
    {
        npcs.Tick(0.016f, { 62.0f, 0.0f, 62.0f });
        ASSERT_LE(npcs.GetStats().PathQueriesThisFrame,
            npcConfig.MaxPathQueriesPerFrame);
    }
    const double elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
    const double avgFrameMs = elapsedMs / 360.0;

    uint32_t movedCount = 0;
    float minPairDistance = 1e9f;
    const auto snapshots = npcs.GetSnapshots();
    ASSERT_EQ(snapshots.size(), kNpcCount);
    for (uint32_t i = 0; i < kNpcCount; ++i)
    {
        if (DistanceXZ(snapshots[i].Position, starts[i]) > 2.0f) ++movedCount;
        for (uint32_t j = i + 1; j < kNpcCount; ++j)
        {
            minPairDistance = std::min(minPairDistance,
                DistanceXZ(snapshots[i].Position, snapshots[j].Position));
        }
    }
    EXPECT_GE(movedCount, 20u) << "avgFrameMs=" << avgFrameMs;
    EXPECT_LT(avgFrameMs, 25.0) << "avgFrameMs=" << avgFrameMs;
    EXPECT_GT(npcs.GetStats().TotalPathQueries, 0u);
    EXPECT_GT(npcs.GetStats().SeparationEvents, 0u);
    EXPECT_GT(minPairDistance, 0.25f) << "minPairDistance=" << minPairDistance;

    npcs.SetCellActive(World::CellCoord{ 0, 0 }, false);
    EXPECT_EQ(npcs.GetStats().SleepingCount, kNpcCount);
    EXPECT_EQ(npcs.GetStats().ActiveCount, 0u);
    EXPECT_EQ(physics.GetCharacterCount(), 0u);
    for (uint32_t id : ids)
    {
        EXPECT_TRUE(npcs.IsRegistered(id));
        EXPECT_TRUE(npcs.GetSnapshot(id).Sleeping);
    }

    npcs.SetCellActive(World::CellCoord{ 0, 0 }, true);
    EXPECT_EQ(npcs.GetStats().SleepingCount, 0u);
    EXPECT_EQ(physics.GetCharacterCount(), kNpcCount);
    npcs.Tick(0.016f, { 62.0f, 0.0f, 62.0f });
    EXPECT_EQ(npcs.GetStats().ActiveCount, kNpcCount);

    npcs.Shutdown();
    navigation.Shutdown();
    physics.Shutdown();
}
