#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Gameplay/AI/BehaviorTree.h"
#include "Gameplay/AI/NpcPathFollower.h"
#include "Gameplay/AI/NpcPerception.h"
#include "Gameplay/AI/NpcScheduler.h"
#include "Gameplay/AI/NpcSystem.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"
#include "Scripting/ScriptRuntime.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using namespace Aether;
using namespace Aether::Gameplay;
using SceneWorld = Aether::Scene::World;
using Aether::Scene::Entity;
using Aether::Scene::NpcComponent;
using Aether::Scene::TransformComponent;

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

class FakeNavigation final : public INavigationQuery
{
public:
    bool IsCellLoaded(NavCellCoord) const noexcept override { return true; }
    bool ProjectPoint(const Math::Vector3& point, Math::Vector3& out,
        float) const noexcept override
    {
        out = point;
        return true;
    }
    NavPathResult FindPath(const Math::Vector3& start, const Math::Vector3& end,
        float) const noexcept override
    {
        NavPathResult result;
        result.Success = true;
        for (int i = 0; i <= 4; ++i)
        {
            const float t = static_cast<float>(i) * 0.25f;
            NavPathPoint p;
            p.Position = {
                start.X + (end.X - start.X) * t,
                0.0f,
                start.Z + (end.Z - start.Z) * t
            };
            result.Points.push_back(p);
            ++QueryCount;
        }
        result.TotalLength = std::sqrt((end.X - start.X) * (end.X - start.X) +
            (end.Z - start.Z) * (end.Z - start.Z));
        result.CorridorPolyCount = 1;
        return result;
    }
    bool HasLineOfSight(const Math::Vector3&, const Math::Vector3&) const noexcept override
    {
        return true;
    }
    bool AddDynamicObstacle(uint32_t, const NavObstacleBox&) override { return true; }
    bool RemoveDynamicObstacle(uint32_t) override { return true; }
    const NavMeshStats& GetStats() const noexcept override { return Stats; }

    mutable uint32_t QueryCount = 0;
    NavMeshStats Stats;
};

class RecordingHost final : public INpcBehaviorHost
{
public:
    bool EvaluateCondition(std::string_view name, const BtContext&) const override
    {
        Results.push_back(std::string("cond:") + std::string(name));
        return name == "ready" || name == "always";
    }
    BtStatus ExecuteAction(std::string_view name, BtContext&) override
    {
        Results.push_back(std::string("act:") + std::string(name));
        if (name == "fail") return BtStatus::Failure;
        if (name == "wait") return BtStatus::Running;
        return BtStatus::Success;
    }
    mutable std::vector<std::string> Results;
};

BtContext MakeContext(Blackboard& board, INpcBehaviorHost& host,
    NpcComponent& component, float dt = 0.1f, double time = 0.0)
{
    return BtContext{ 1u, dt, time, { 0.0f, 0.0f, 0.0f }, component, board, host };
}

std::filesystem::path NpcTempDir()
{
    const std::filesystem::path dir = std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage12Npc";
    std::filesystem::create_directories(dir);
    return dir;
}

void WriteText(const std::filesystem::path& path, const std::string& content)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << content;
}

} // namespace

TEST(Stage12NpcTests, SequenceAndSelectorPropagateStatusAndTickOrder)
{
    RecordingHost host;
    Blackboard board;
    NpcComponent component;
    auto ctx = MakeContext(board, host, component);

    BehaviorTreeLibrary library;
    std::string error;
    ASSERT_TRUE(library.Define("ordered",
        R"({"type":"sequence","children":[
            {"type":"condition","name":"ready"},
            {"type":"action","name":"first"},
            {"type":"action","name":"second"}
        ]})", error)) << error;
    auto tree = library.Get("ordered");
    ASSERT_NE(tree, nullptr);
    EXPECT_EQ(tree->Tick(ctx), BtStatus::Success);
    ASSERT_EQ(host.Results.size(), 3u);
    EXPECT_EQ(host.Results[0], "cond:ready");
    EXPECT_EQ(host.Results[1], "act:first");
    EXPECT_EQ(host.Results[2], "act:second");

    host.Results.clear();
    ASSERT_TRUE(library.Define("fail_sequence",
        R"({"type":"sequence","children":[
            {"type":"action","name":"first"},
            {"type":"action","name":"fail"},
            {"type":"action","name":"never_reached"}
        ]})", error)) << error;
    EXPECT_EQ(library.Get("fail_sequence")->Tick(ctx), BtStatus::Failure);
    ASSERT_EQ(host.Results.size(), 2u);
    EXPECT_EQ(host.Results[1], "act:fail");

    host.Results.clear();
    ASSERT_TRUE(library.Define("fallback",
        R"({"type":"selector","children":[
            {"type":"action","name":"fail"},
            {"type":"action","name":"recover"}
        ]})", error)) << error;
    EXPECT_EQ(library.Get("fallback")->Tick(ctx), BtStatus::Success);
    ASSERT_EQ(host.Results.size(), 2u);
    EXPECT_EQ(host.Results[1], "act:recover");
}

TEST(Stage12NpcTests, ParallelAndDecorators)
{
    RecordingHost host;
    Blackboard board;
    NpcComponent component;
    auto ctx = MakeContext(board, host, component);

    BehaviorTreeLibrary library;
    std::string error;
    ASSERT_TRUE(library.Define("parallel_any",
        R"({"type":"parallel","requireAll":false,"failOnAny":false,"children":[
            {"type":"action","name":"fail"},
            {"type":"action","name":"first"}
        ]})", error)) << error;
    EXPECT_EQ(library.Get("parallel_any")->Tick(ctx), BtStatus::Success);

    ASSERT_TRUE(library.Define("parallel_all",
        R"({"type":"parallel","requireAll":true,"children":[
            {"type":"action","name":"first"},
            {"type":"action","name":"second"}
        ]})", error)) << error;
    EXPECT_EQ(library.Get("parallel_all")->Tick(ctx), BtStatus::Success);

    ASSERT_TRUE(library.Define("inverted",
        R"({"type":"inverter","child":{"type":"action","name":"fail"}})", error)) << error;
    EXPECT_EQ(library.Get("inverted")->Tick(ctx), BtStatus::Success);

    ASSERT_TRUE(library.Define("cooldown",
        R"({"type":"cooldown","seconds":1.0,"child":{"type":"condition","name":"ready"}})",
        error)) << error;
    auto tree = library.Get("cooldown");
    EXPECT_EQ(tree->Tick(ctx), BtStatus::Success);
    ctx.ElapsedTime = 0.5;
    EXPECT_EQ(tree->Tick(ctx), BtStatus::Failure);
    ctx.ElapsedTime = 1.5;
    EXPECT_EQ(tree->Tick(ctx), BtStatus::Success);
}

TEST(Stage12NpcTests, BlackboardTypedValuesAndClear)
{
    Blackboard board;
    EXPECT_EQ(board.GetSize(), 0u);
    board.Set(NpcKeys::HasTarget, true);
    board.Set(NpcKeys::ItemCount, 3);
    board.Set(NpcKeys::SoundRadius, 7.5f);
    board.Set(NpcKeys::TargetPosition, Math::Vector3{ 1.0f, 2.0f, 3.0f });
    board.Set(NpcKeys::GoalPosition, std::string("home"));

    EXPECT_TRUE(board.GetBool(NpcKeys::HasTarget));
    EXPECT_EQ(board.GetInt(NpcKeys::ItemCount), 3);
    EXPECT_FLOAT_EQ(board.GetFloat(NpcKeys::SoundRadius), 7.5f);
    EXPECT_FLOAT_EQ(board.GetVector3(NpcKeys::TargetPosition).Y, 2.0f);
    EXPECT_EQ(board.GetString(NpcKeys::GoalPosition), "home");
    EXPECT_EQ(board.GetSize(), 5u);

    board.Erase(NpcKeys::ItemCount);
    EXPECT_FALSE(board.Has(NpcKeys::ItemCount));
    board.Clear();
    EXPECT_EQ(board.GetSize(), 0u);
}

TEST(Stage12NpcTests, BehaviorTreeRunningMemoryAndReset)
{
    RecordingHost host;
    Blackboard board;
    NpcComponent component;
    auto ctx = MakeContext(board, host, component);

    BehaviorTreeLibrary library;
    std::string error;
    ASSERT_TRUE(library.Define("running_seq",
        R"({"type":"sequence","children":[
            {"type":"action","name":"first"},
            {"type":"action","name":"wait"},
            {"type":"action","name":"third"}
        ]})", error)) << error;
    auto tree = library.Get("running_seq");
    EXPECT_EQ(tree->Tick(ctx), BtStatus::Running);
    EXPECT_EQ(host.Results.size(), 2u);
    EXPECT_EQ(tree->Tick(ctx), BtStatus::Running);
    EXPECT_EQ(host.Results.size(), 3u);
    EXPECT_EQ(host.Results[2], "act:wait");

    tree->Reset();
    host.Results.clear();
    EXPECT_EQ(tree->Tick(ctx), BtStatus::Running);
    ASSERT_EQ(host.Results.size(), 2u);
    EXPECT_EQ(host.Results[0], "act:first");
}

TEST(Stage12NpcTests, LibrarySpecValidationAndHotReloadRevision)
{
    BehaviorTreeLibrary library;
    std::string error;
    EXPECT_FALSE(library.Define("bad", R"({"type":"unknown"})", error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(library.Define("bad", R"({"type":"condition"})", error));
    EXPECT_FALSE(library.Define("", R"({"type":"action","name":"idle"})", error));
    EXPECT_TRUE(library.Define("patrol",
        R"({"type":"action","name":"patrol"})", error)) << error;
    const uint64_t rev1 = library.GetRevision("patrol");
    EXPECT_GT(rev1, 0u);
    EXPECT_TRUE(library.Define("patrol",
        R"({"type":"sequence","children":[{"type":"action","name":"wait"}]})", error)) << error;
    const uint64_t rev2 = library.GetRevision("patrol");
    EXPECT_GT(rev2, rev1);
    EXPECT_EQ(library.GetDefinedCount(), 1u);
    EXPECT_TRUE(library.Remove("patrol"));
    EXPECT_EQ(library.Get("patrol"), nullptr);
}

TEST(Stage12NpcTests, PerceptionSightConeHearingAndMemory)
{
    NpcPerception perception;
    perception.Configure(10.0f, 90.0f, 6.0f);
    const Math::Vector3 origin{ 0.0f, 0.0f, 0.0f };
    const Math::Vector3 forward{ 0.0f, 0.0f, 1.0f };

    EXPECT_TRUE(perception.CanSee(origin, forward, { 0.0f, 0.0f, 9.0f }, true));
    EXPECT_FALSE(perception.CanSee(origin, forward, { 0.0f, 0.0f, 11.0f }, true));
    EXPECT_FALSE(perception.CanSee(origin, forward, { 9.0f, 0.0f, 0.0f }, true));
    EXPECT_FALSE(perception.CanSee(origin, forward, { 0.0f, 0.0f, 5.0f }, false));

    NpcSoundEvent sound;
    sound.Position = { 0.0f, 0.0f, 5.0f };
    sound.Radius = 8.0f;
    EXPECT_TRUE(perception.CanHear(origin, sound));
    sound.Position = { 0.0f, 0.0f, 7.0f };
    EXPECT_FALSE(perception.CanHear(origin, sound));

    perception.Observe(true, false, { 0.0f, 0.0f, 5.0f }, 0u, 5.0f, 1.0);
    EXPECT_TRUE(perception.GetState().HasTarget);
    perception.Update(3.0, 1.0);
    EXPECT_FALSE(perception.GetState().HasTarget);
}

TEST(Stage12NpcTests, PathFollowerAdvancesWaypointsAndRepathBudget)
{
    FakeNavigation nav;
    NpcPathFollower follower(&nav);
    follower.SetAutoRepath(false);
    follower.SetRepathInterval(0.5f);
    EXPECT_TRUE(follower.RequestPath({ 0.0f, 0.0f, 0.0f }, { 10.0f, 0.0f, 0.0f }, 0.0));
    EXPECT_EQ(follower.GetWaypointIndex(), 1u);
    EXPECT_FALSE(follower.NeedsRepath({ 0.0f, 0.0f, 0.0f }, { 10.0f, 0.0f, 0.0f }, 0.2));
    EXPECT_TRUE(follower.NeedsRepath({ 0.0f, 0.0f, 0.0f }, { 10.0f, 0.0f, 0.0f }, 0.6));

    Math::Vector3 dir;
    float distance = 0.0f;
    EXPECT_FALSE(follower.Update({ 0.0f, 0.0f, 0.0f }, 0.6f, 0.2, dir, distance));
    EXPECT_GT(dir.X, 0.9f);
    EXPECT_NEAR(distance, 10.0f, 0.01f);
    EXPECT_TRUE(follower.Update({ 9.7f, 0.0f, 0.0f }, 0.6f, 0.3, dir, distance));
    EXPECT_EQ(dir.X, 0.0f);

    EXPECT_TRUE(follower.NeedsRepath({ 0.0f, 0.0f, 0.0f }, { 20.0f, 0.0f, 0.0f }, 0.3));
    follower.Clear();
    EXPECT_FALSE(follower.HasPath());
}

TEST(Stage12NpcTests, SchedulerCellActivationGroupAndBudget)
{
    NpcScheduler scheduler;
    scheduler.Configure(64.0f, 2, 8);
    scheduler.SetCellActive({ 0, 0 }, true);
    scheduler.SetCellActive({ 1, 0 }, false);
    scheduler.Register(1, { 8.0f, 0.0f, 8.0f }, 7u);
    scheduler.Register(2, { 12.0f, 0.0f, 12.0f }, 7u);
    scheduler.Register(3, { 70.0f, 0.0f, 8.0f }, 7u);
    EXPECT_EQ(scheduler.GetRegisteredCount(), 3u);
    EXPECT_EQ(scheduler.GetActiveCount(), 2u);
    EXPECT_EQ(scheduler.GetGroupLeader(7u), 1u);
    EXPECT_EQ(scheduler.GetGroupMembers(7u).size(), 3u);

    scheduler.SetNeedsPath(1);
    scheduler.SetNeedsPath(2);
    scheduler.SetNeedsPath(3);
    const auto selected = scheduler.SelectPathQueries(10.0);
    EXPECT_EQ(selected.size(), 2u);
    EXPECT_EQ(scheduler.SelectPathQueries(10.0).size(), 0u);

    scheduler.SetCellActive({ 1, 0 }, true);
    EXPECT_EQ(scheduler.GetActiveCount(), 3u);
    scheduler.Unregister(2);
    EXPECT_EQ(scheduler.GetRegisteredCount(), 2u);
    EXPECT_EQ(scheduler.GetGroupLeader(7u), 1u);
}

TEST(Stage12NpcTests, NpcComponentRoundTripsThroughSceneSerializer)
{
    SceneWorld world;
    Entity entity = world.CreateEntity("Guard_01");
    TransformComponent transform;
    transform.Position = { 3.0f, 0.0f, 4.0f };
    transform.RefreshLocal();
    world.AddComponent<TransformComponent>(entity.GetId(), transform);
    NpcComponent npc;
    npc.BehaviorTree = "guard_combat";
    npc.GroupId = 9u;
    npc.NpcRole = NpcComponent::Role::Guard;
    npc.CurrentTask = NpcComponent::Task::Combat;
    npc.Motion = NpcComponent::MotionState::Run;
    npc.SightRange = 24.0f;
    npc.Health = 72.0f;
    npc.Gold = 35;
    npc.GoalItemCount = 2;
    npc.Sleeping = true;
    npc.HomePosition = { 1.0f, 0.0f, 2.0f };
    npc.GoalPosition = { 8.0f, 0.0f, 9.0f };
    world.AddComponent<NpcComponent>(entity.GetId(), npc);

    std::string json, error;
    ASSERT_TRUE(Aether::Scene::Serialization::SceneSerializer::SaveToString(
        world, nullptr, "NpcRoundTrip", json, error)) << error;
    SceneWorld reloaded;
    ASSERT_TRUE(Aether::Scene::Serialization::SceneSerializer::LoadFromString(
        reloaded, nullptr, json, error)) << error;
    const auto* restored = reloaded.GetComponent<NpcComponent>(
        reloaded.FindEntityByName("Guard_01").GetId());
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->BehaviorTree, "guard_combat");
    EXPECT_EQ(restored->GroupId, 9u);
    EXPECT_EQ(restored->CurrentTask, NpcComponent::Task::Combat);
    EXPECT_EQ(restored->Motion, NpcComponent::MotionState::Run);
    EXPECT_FLOAT_EQ(restored->SightRange, 24.0f);
    EXPECT_FLOAT_EQ(restored->Health, 72.0f);
    EXPECT_EQ(restored->Gold, 35);
    EXPECT_EQ(restored->GoalItemCount, 2);
    EXPECT_TRUE(restored->Sleeping);
    EXPECT_FLOAT_EQ(restored->HomePosition.Z, 2.0f);
    EXPECT_FLOAT_EQ(restored->GoalPosition.X, 8.0f);
}

TEST(Stage12NpcTests, BehaviorTasksItemsAndCombatLoop)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    FlatTerrain terrain;
    FakeNavigation nav;
    NpcSystem npcs;
    ASSERT_TRUE(npcs.Initialize(&physics, &nav, &terrain));

    std::string error;
    ASSERT_TRUE(npcs.DefineBehavior("patrol_loop",
        R"({"type":"sequence","children":[
            {"type":"action","name":"set_task_patrol"},
            {"type":"action","name":"patrol"}
        ]})", error)) << error;
    ASSERT_TRUE(npcs.DefineBehavior("combat",
        R"({"type":"selector","children":[
            {"type":"sequence","children":[
                {"type":"condition","name":"target_visible"},
                {"type":"condition","name":"is_target_in_attack_range"},
                {"type":"action","name":"set_task_combat"},
                {"type":"action","name":"attack_target"}
            ]},
            {"type":"action","name":"idle"}
        ]})", error)) << error;
    ASSERT_TRUE(npcs.DefineBehavior("item_loop",
        R"({"type":"sequence","children":[
            {"type":"action","name":"set_task_interact"},
            {"type":"action","name":"interact"}
        ]})", error)) << error;
    ASSERT_TRUE(npcs.DefineBehavior("collect_loop",
        R"({"type":"action","name":"collect_item"})", error)) << error;
    ASSERT_TRUE(npcs.DefineBehavior("trade_loop",
        R"({"type":"sequence","children":[
            {"type":"condition","name":"has_goal_items"},
            {"type":"action","name":"trade"}
        ]})", error)) << error;

    NpcComponent config;
    config.BehaviorTree = "patrol_loop";
    config.AttackRange = 3.0f;
    config.SightFovDegrees = 360.0f;
    const uint32_t id = npcs.RegisterNpc(Aether::Scene::EntityId::Invalid(),
        config, { 0.0f, 0.0f, 0.0f }, "Guard_01");
    ASSERT_NE(id, 0u);
    ASSERT_TRUE(npcs.AssignBehavior(id, "patrol_loop"));
    for (int i = 0; i < 20; ++i)
    {
        npcs.Tick(0.05f, { 0.0f, 0.0f, -40.0f });
    }
    EXPECT_EQ(npcs.GetSnapshot(id).Component.CurrentTask, NpcComponent::Task::Patrol);
    EXPECT_GT(npcs.GetStats().TotalPathQueries, 0u);
    EXPECT_GT(npcs.GetStats().PathQueriesThisFrame, 0u);

    ASSERT_TRUE(npcs.AssignBehavior(id, "combat"));
    const Math::Vector3 nearPlayer = npcs.GetSnapshot(id).Position +
        Math::Vector3{ 0.0f, 0.0f, 1.0f };
    npcs.Tick(0.05f, nearPlayer);
    EXPECT_EQ(npcs.GetSnapshot(id).Component.CurrentTask, NpcComponent::Task::Combat);
    EXPECT_GE(npcs.GetStats().Attacks, 1u);

    ASSERT_TRUE(npcs.AssignBehavior(id, "item_loop"));
    npcs.Tick(0.05f, { 0.0f, 0.0f, -40.0f });
    EXPECT_EQ(npcs.GetSnapshot(id).Component.CurrentTask, NpcComponent::Task::Interact);
    EXPECT_GE(npcs.GetStats().ItemsCollected, 1u);

    ASSERT_TRUE(npcs.SetNpcGoal(id, npcs.GetSnapshot(id).Position));
    ASSERT_TRUE(npcs.AssignBehavior(id, "collect_loop"));
    for (int i = 0; i < 3; ++i)
    {
        npcs.Tick(0.05f, { 0.0f, 0.0f, -40.0f });
    }
    ASSERT_EQ(npcs.GetSnapshot(id).Component.GoalItemCount, 3);
    ASSERT_TRUE(npcs.AssignBehavior(id, "trade_loop"));
    npcs.Tick(0.05f, { 0.0f, 0.0f, -40.0f });
    EXPECT_EQ(npcs.GetSnapshot(id).Component.CurrentTask, NpcComponent::Task::Trade);
    EXPECT_EQ(npcs.GetSnapshot(id).Component.Gold, 15);
    EXPECT_EQ(npcs.GetSnapshot(id).Component.GoalItemCount, 0);
    npcs.Shutdown();
    physics.Shutdown();
}

TEST(Stage12NpcTests, CellUnloadDestroysHandlesAndSleepsNpcs)
{
    Physics::PhysicsWorld physics;
    ASSERT_TRUE(physics.Initialize());
    FlatTerrain terrain;
    FakeNavigation nav;
    Aether::World::CellLifecycle lifecycle;
    NpcSystem npcs;
    ASSERT_TRUE(npcs.Initialize(&physics, &nav, &terrain, &lifecycle));
    std::string error;
    ASSERT_TRUE(npcs.DefineBehavior("idle_tree",
        R"({"type":"action","name":"idle"})", error)) << error;

    NpcComponent config;
    config.BehaviorTree = "idle_tree";
    const uint32_t id = npcs.RegisterNpc(Aether::Scene::EntityId::Invalid(),
        config, { 8.0f, 0.0f, 8.0f }, "Villager_01");
    ASSERT_NE(id, 0u);
    ASSERT_TRUE(npcs.AssignBehavior(id, "idle_tree"));
    EXPECT_EQ(physics.GetCharacterCount(), 1u);
    npcs.Tick(0.016f, { 0.0f, 0.0f, 0.0f });
    EXPECT_EQ(npcs.GetStats().ActiveCount, 1u);

    Aether::World::CellEvent event;
    event.Type = Aether::World::CellEventType::Deactivated;
    event.Coord = { 0, 0 };
    lifecycle.Publish(event);
    lifecycle.Dispatch();

    EXPECT_EQ(physics.GetCharacterCount(), 0u);
    EXPECT_TRUE(npcs.GetSnapshot(id).Sleeping);
    EXPECT_EQ(npcs.GetStats().ActiveCount, 0u);
    EXPECT_EQ(npcs.GetStats().SleepingCount, 1u);
    EXPECT_EQ(npcs.GetSnapshot(id).BehaviorTree, "idle_tree");
    EXPECT_EQ(npcs.GetSnapshot(id).BehaviorRevision, 0u);

    event.Type = Aether::World::CellEventType::Activated;
    lifecycle.Publish(event);
    lifecycle.Dispatch();
    EXPECT_FALSE(npcs.GetSnapshot(id).Sleeping);
    EXPECT_EQ(physics.GetCharacterCount(), 1u);
    npcs.Tick(0.016f, { 0.0f, 0.0f, 0.0f });
    EXPECT_EQ(npcs.GetStats().ActiveCount, 1u);
    npcs.Shutdown();
    physics.Shutdown();
}

TEST(Stage12NpcTests, ScriptBindingsDefineBehaviorAndHotReload)
{
    const std::filesystem::path script = NpcTempDir() / "npc_behavior.lua";
    WriteText(script, R"(
function OnStart()
    engine.define_behavior('patrol_v1', '{"type":"action","name":"set_task_patrol"}')
    engine.assign_behavior('Guard_01', 'patrol_v1')
end
function OnScriptReloaded(path)
    engine.define_behavior('patrol_v1', '{"type":"action","name":"set_task_combat"}')
    engine.assign_behavior('Guard_01', 'patrol_v1')
end
)");

    FlatTerrain terrain;
    FakeNavigation nav;
    NpcSystem npcs;
    ASSERT_TRUE(npcs.Initialize(nullptr, &nav, &terrain));
    const uint32_t id = npcs.RegisterNpc(Aether::Scene::EntityId::Invalid(),
        NpcComponent{}, { 0.0f, 0.0f, 0.0f }, "Guard_01");
    ASSERT_NE(id, 0u);

    Aether::Scripting::ScriptBindings bindings;
    bindings.DefineBehavior = [&npcs](std::string_view name, std::string_view spec)
    {
        std::string error;
        return npcs.DefineBehavior(std::string(name), spec, error);
    };
    bindings.AssignBehavior = [&npcs](std::string_view npc, std::string_view tree)
    {
        return npcs.AssignBehaviorByName(npc, tree);
    };
    bindings.GetNpcState = [&npcs](std::string_view npc)
    {
        return npcs.GetNpcStateByName(npc);
    };
    bindings.GetNpcCount = [&npcs]() { return npcs.GetStats().RegisteredCount; };

    Aether::Scripting::ScriptRuntime runtime;
    ASSERT_TRUE(runtime.Initialize(bindings));
    std::string error;
    ASSERT_TRUE(runtime.LoadScript(script, error)) << error;
    runtime.CallOnStart();
    const uint64_t rev1 = npcs.GetSnapshot(id).BehaviorRevision;
    EXPECT_GT(rev1, 0u);
    npcs.Tick(0.05f, { 0.0f, 0.0f, -40.0f });
    EXPECT_EQ(npcs.GetSnapshot(id).Component.CurrentTask, NpcComponent::Task::Patrol);

    WriteText(script, R"(
function OnStart()
    engine.define_behavior('patrol_v1', '{"type":"action","name":"set_task_patrol"}')
    engine.assign_behavior('Guard_01', 'patrol_v1')
end
function OnScriptReloaded(path)
    engine.define_behavior('patrol_v1', '{"type":"action","name":"set_task_combat"}')
    engine.assign_behavior('Guard_01', 'patrol_v1')
    engine.log('reloaded')
end
)");
    std::error_code ec;
    std::filesystem::last_write_time(script,
        std::chrono::file_clock::now() + std::chrono::seconds(2), ec);
    ASSERT_TRUE(runtime.ReloadChangedScripts(error)) << error;
    EXPECT_EQ(runtime.GetReloadCount(), 1u);
    const uint64_t rev2 = npcs.GetSnapshot(id).BehaviorRevision;
    EXPECT_GT(rev2, rev1);
    npcs.Tick(0.05f, { 0.0f, 0.0f, -40.0f });
    EXPECT_EQ(npcs.GetSnapshot(id).Component.CurrentTask, NpcComponent::Task::Combat);
    npcs.Shutdown();
}
