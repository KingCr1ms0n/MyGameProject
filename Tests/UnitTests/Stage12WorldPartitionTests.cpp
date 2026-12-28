#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <limits>
#include <thread>
#include <vector>

#include "Scene/Component/TransformComponent.h"
#include "World/CellEvent.h"
#include "World/HLOD.h"
#include "World/WorldPartition.h"
#include "World/WorldPartitionSerializer.h"
#include "World/WorldSpace.h"

namespace
{

using namespace Aether::Math;
using namespace Aether::Scene;
using Aether::World::Cell;
using Aether::World::CellCoord;
using Aether::World::CellEvent;
using Aether::World::CellEventType;
using Aether::World::CellId;
namespace CellLayer = Aether::World::CellLayer;
using Aether::World::CellState;
using Aether::World::CellLifecycle;
using Aether::World::DistanceHLODSelector;
using Aether::World::kInvalidCellSubscription;
using Aether::World::SerializedCell;
using Aether::World::WorldPartition;
using Aether::World::WorldPartitionSerializer;
using Aether::World::WorldSpace;

TEST(Stage12WorldPartitionTests, CellMappingAndBoundary)
{
    WorldSpace space(64.0f);
    EXPECT_EQ(space.CellAt({ 0.0f, 0.0f, 0.0f }), (CellCoord{ 0, 0 }));
    EXPECT_EQ(space.CellAt({ 63.99f, 0.0f, 63.99f }), (CellCoord{ 0, 0 }));
    EXPECT_EQ(space.CellAt({ 64.0f, 0.0f, -0.01f }), (CellCoord{ 1, -1 }));
    EXPECT_EQ(space.CellAt({ -64.0f, 0.0f, -64.0f }), (CellCoord{ -1, -1 }));
    EXPECT_EQ(space.CellAt({ -64.01f, 0.0f, 0.0f }), (CellCoord{ -2, 0 }));

    for (CellCoord coord : { CellCoord{ 0, 0 }, CellCoord{ -100, 250 },
                             CellCoord{ std::numeric_limits<int32_t>::min(),
                                        std::numeric_limits<int32_t>::max() } })
    {
        const CellId id = WorldSpace::ToCellId(coord);
        ASSERT_TRUE(id.IsValid());
        EXPECT_EQ(WorldSpace::FromCellId(id), coord);
    }
    EXPECT_FALSE(CellId::Invalid().IsValid());
    EXPECT_EQ(space.CellIdAt({ 128.0f, 0.0f, 0.0f }),
        WorldSpace::ToCellId({ 2, 0 }));
    const Vector3 center = space.CellCenter({ 2, -3 });
    EXPECT_NEAR(center.X, 160.0f, 1e-5f);
    EXPECT_NEAR(center.Z, -160.0f, 1e-5f);
}

TEST(Stage12WorldPartitionTests, CellsInRadiusAndHLODSelection)
{
    WorldSpace space(64.0f, 256.0f);
    const auto cells = space.CellsInRadius({ 0.0f, 0.0f, 0.0f }, 64.0f);
    EXPECT_GT(cells.size(), 1u);
    EXPECT_LE(cells.size(), 16u);
    for (CellCoord c : cells)
    {
        EXPECT_LE(std::abs(c.X), 2);
        EXPECT_LE(std::abs(c.Z), 2);
    }
    EXPECT_TRUE(space.CellsInRadius({ 0.0f, 0.0f, 0.0f }, -1.0f).empty());

    DistanceHLODSelector selector;
    EXPECT_EQ(selector.SelectLevel(10.0f, 1.0f), 0u);
    EXPECT_EQ(selector.SelectLevel(100.0f, 1.0f), 1u);
    EXPECT_EQ(selector.SelectLevel(500.0f, 1.0f), 2u);
    EXPECT_EQ(selector.SelectLevel(5000.0f, 1.0f), 2u);

    DistanceHLODSelector screenSelector({
        { 0, 100.0f, 0.5f }, { 1, 500.0f, 0.1f }, { 2, 2000.0f, 0.0f }
    });
    EXPECT_EQ(screenSelector.SelectLevel(20.0f, 0.05f), 1u);
}

TEST(Stage12WorldPartitionTests, OriginShiftingPreservesCellPrecision)
{
    WorldSpace space(64.0f, 256.0f, 4096.0f);
    const Vector3 farCamera{ 1'000'000.0f, 0.0f, -2'000'000.0f };
    EXPECT_FALSE(space.NeedsOriginShift({ 100.0f, 0.0f, 100.0f }));
    EXPECT_TRUE(space.NeedsOriginShift(farCamera));

    const Vector3 delta = space.ShiftOrigin(farCamera);
    EXPECT_EQ(std::fmod(delta.X, 64.0f), 0.0f);
    EXPECT_EQ(std::fmod(delta.Z, 64.0f), 0.0f);
    EXPECT_NEAR(space.GetOriginOffset().X, delta.X, 1e-4f);
    EXPECT_NEAR(space.GetOriginOffset().Z, delta.Z, 1e-4f);
    const Vector3 localCamera = farCamera - space.GetOriginOffset();
    EXPECT_LT(std::abs(localCamera.X), 64.0f);
    EXPECT_LT(std::abs(localCamera.Z), 64.0f);
    EXPECT_EQ(space.GlobalCellAt(farCamera), space.CellAt(localCamera));
    EXPECT_EQ(space.GlobalCellAt(farCamera), space.CellAt(farCamera - delta));

    space.ResetOrigin();
    EXPECT_NEAR(space.GetOriginOffset().X, 0.0f, 1e-6f);
    EXPECT_NEAR(space.GetOriginOffset().Z, 0.0f, 1e-6f);
}

TEST(Stage12WorldPartitionTests, ActivateDeactivateAndLifecycleEvents)
{
    WorldSpace space(64.0f);
    WorldPartition partition(space);
    std::vector<CellEvent> events;
    const auto sub = partition.GetLifecycle().Subscribe(
        [&](const CellEvent& e) { events.push_back(e); });
    ASSERT_NE(sub, kInvalidCellSubscription);

    const auto active = partition.Update({ 0.0f, 0.0f, 0.0f }, 160.0f, 100.0f);
    EXPECT_GT(active.size(), 1u);
    EXPECT_EQ(partition.GetActiveCellCount(), active.size());
    EXPECT_EQ(events.size(), active.size());
    EXPECT_TRUE(std::all_of(events.begin(), events.end(),
        [](const CellEvent& e) { return e.Type == CellEventType::Activated; }));
    EXPECT_EQ(partition.GetLifecycle().GetPendingCount(), 0u);
    EXPECT_EQ(partition.GetLifecycle().Dispatch(), 0u);

    const std::size_t activated = events.size();
    const auto fewer = partition.Update({ 1000.0f, 0.0f, 0.0f }, 20.0f, 40.0f);
    EXPECT_EQ(fewer.size(), 2u);
    EXPECT_EQ(partition.GetActiveCellCount(), fewer.size());
    std::size_t deactivated = 0;
    for (const auto& e : events)
    {
        if (e.Type == CellEventType::Deactivated) ++deactivated;
    }
    // All previously active cells are deactivated, plus the new cells activated.
    EXPECT_EQ(events.size(), activated + deactivated + fewer.size());
    EXPECT_EQ(deactivated, activated);

    EXPECT_TRUE(partition.GetLifecycle().Unsubscribe(sub));
    EXPECT_EQ(partition.GetLifecycle().GetSubscriptionCount(), 0u);
}

TEST(Stage12WorldPartitionTests, UpdateHysteresisAndDataLayerChanges)
{
    WorldPartition partition(WorldSpace(64.0f));
    const CellId center = partition.GetSpace().ToCellId({ 0, 0 });
    partition.Update({ 0.0f, 0.0f, 0.0f }, 100.0f, 140.0f);
    const Cell* cell = partition.FindCell(center);
    ASSERT_NE(cell, nullptr);
    EXPECT_EQ(cell->State, CellState::Active);

    EXPECT_TRUE(partition.SetCellLayers(center, CellLayer::Terrain | CellLayer::Water));
    EXPECT_EQ(partition.GetLifecycle().GetPendingCount(), 1u);
    const auto drained = partition.GetLifecycle().Drain();
    ASSERT_EQ(drained.size(), 1u);
    EXPECT_EQ(drained[0].Type, CellEventType::LayerChanged);
    EXPECT_EQ(drained[0].Layers, CellLayer::Terrain | CellLayer::Water);
    EXPECT_EQ(partition.GetLifecycle().GetPendingCount(), 0u);

    // Camera moves between load and unload radii: cell stays active (hysteresis).
    partition.Update({ 110.0f, 0.0f, 0.0f }, 100.0f, 140.0f);
    EXPECT_EQ(partition.FindCell(center)->State, CellState::Active);
}

TEST(Stage12WorldPartitionTests, SceneIntegrationAndParentHierarchy)
{
    World world;
    WorldPartition partition(WorldSpace(64.0f));
    partition.EnableSceneIntegration(world, true);
    const CellId id = partition.GetSpace().ToCellId({ 1, 0 });
    ASSERT_TRUE(partition.ActivateCell(id));

    Cell* cell = partition.FindCell(id);
    ASSERT_NE(cell, nullptr);
    ASSERT_TRUE(cell->RootEntity.IsValid());
    EXPECT_EQ(world.GetEntityName(cell->RootEntity), "Cell_1_0");
    EXPECT_NEAR(world.GetComponent<TransformComponent>(cell->RootEntity)->Position.X,
        96.0f, 1e-4f);

    const Entity prop = world.CreateEntity("Tree");
    world.AddComponent<TransformComponent>(prop.GetId());
    ASSERT_TRUE(partition.AssignEntityToCell(prop.GetId(), id));
    EXPECT_EQ(world.GetParent(prop.GetId()), cell->RootEntity);
    EXPECT_EQ(partition.GetCellOfEntity(prop.GetId()), id);
    EXPECT_TRUE(cell->HasEntity(prop.GetId()));

    partition.DeactivateCell(id);
    EXPECT_FALSE(world.IsAlive(prop.GetId()));
    EXPECT_FALSE(world.IsAlive(cell->RootEntity));
    EXPECT_EQ(partition.GetActiveCellCount(), 0u);
    EXPECT_FALSE(partition.GetCellOfEntity(prop.GetId()).IsValid());
}

TEST(Stage12WorldPartitionTests, CrossCellEntityMigration)
{
    World world;
    WorldPartition partition(WorldSpace(64.0f));
    partition.EnableSceneIntegration(world, false);
    const CellId from = partition.GetSpace().ToCellId({ 0, 0 });
    const CellId to = partition.GetSpace().ToCellId({ 1, 1 });
    partition.ActivateCell(from);
    partition.ActivateCell(to);

    const Entity npc = world.CreateEntity("NPC");
    ASSERT_TRUE(partition.AssignEntityToCell(npc.GetId(), from));
    EXPECT_TRUE(partition.FindCell(from)->HasEntity(npc.GetId()));

    ASSERT_TRUE(partition.MoveEntityToCell(npc.GetId(), to));
    EXPECT_FALSE(partition.FindCell(from)->HasEntity(npc.GetId()));
    EXPECT_TRUE(partition.FindCell(to)->HasEntity(npc.GetId()));
    EXPECT_EQ(partition.GetCellOfEntity(npc.GetId()), to);

    const auto events = partition.GetLifecycle().Drain();
    ASSERT_FALSE(events.empty());
    const CellEvent& moved = events.back();
    EXPECT_EQ(moved.Type, CellEventType::EntityMoved);
    EXPECT_EQ(moved.FromCell, from);
    EXPECT_EQ(moved.Id, to);
    EXPECT_EQ(moved.Entity, npc.GetId());

    EXPECT_TRUE(partition.UnassignEntity(npc.GetId()));
    EXPECT_FALSE(partition.GetCellOfEntity(npc.GetId()).IsValid());
    EXPECT_FALSE(partition.FindCell(to)->HasEntity(npc.GetId()));
}

TEST(Stage12WorldPartitionTests, ChunkedSerializationRoundTrip)
{
    const std::filesystem::path dir =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage12WorldPartition";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    World world;
    WorldPartition partition(WorldSpace(64.0f));
    partition.EnableSceneIntegration(world, true);
    const CellId id = partition.GetSpace().ToCellId({ 2, -1 });
    ASSERT_TRUE(partition.ActivateCell(id, CellLayer::Terrain | CellLayer::Roads));
    const Entity rock = world.CreateEntity("Rock");
    auto& transform = world.AddComponent<TransformComponent>(rock.GetId());
    transform.Position = { 140.0f, 3.0f, -70.0f };
    transform.Rotation = { 0.0f, 0.7f, 0.0f };
    transform.RefreshLocal();
    ASSERT_TRUE(partition.AssignEntityToCell(rock.GetId(), id));

    ASSERT_TRUE(WorldPartitionSerializer::SaveCell(
        partition, world, id, dir / "single.cell"));
    ASSERT_TRUE(WorldPartitionSerializer::SavePartition(partition, world, dir));
    EXPECT_TRUE(std::filesystem::exists(dir / "Partition.manifest"));
    EXPECT_TRUE(std::filesystem::exists(dir / "Cells" /
        WorldPartitionSerializer::CellFileName({ 2, -1 })));

    World restoredWorld;
    WorldPartition restored(WorldSpace(64.0f));
    restored.EnableSceneIntegration(restoredWorld, true);
    std::vector<SerializedCell> loadedCells;
    ASSERT_TRUE(WorldPartitionSerializer::LoadPartition(
        dir, restored, restoredWorld, &loadedCells));
    ASSERT_EQ(loadedCells.size(), 1u);
    EXPECT_EQ(loadedCells[0].Coord, (CellCoord{ 2, -1 }));
    EXPECT_EQ(loadedCells[0].Layers, CellLayer::Terrain | CellLayer::Roads);
    ASSERT_EQ(loadedCells[0].Entities.size(), 1u);
    EXPECT_EQ(loadedCells[0].Entities[0].Name, "Rock");
    EXPECT_NEAR(loadedCells[0].Entities[0].Position.X, 140.0f, 1e-3f);
    EXPECT_NEAR(loadedCells[0].Entities[0].Rotation.Y, 0.7f, 1e-3f);
    EXPECT_EQ(restored.GetCellCount(), 1u);
    EXPECT_EQ(restored.GetActiveCellCount(), 1u);

    SerializedCell single;
    World singleWorld;
    WorldPartition singlePartition;
    singlePartition.EnableSceneIntegration(singleWorld, false);
    ASSERT_TRUE(WorldPartitionSerializer::LoadCell(
        dir / "single.cell", singlePartition, singleWorld, &single));
    EXPECT_EQ(single.Entities.size(), 1u);
}

TEST(Stage12WorldPartitionTests, CellLifecycleConcurrentPublish)
{
    CellLifecycle lifecycle;
    std::atomic<int> received{ 0 };
    const auto sub = lifecycle.Subscribe(
        [&](const CellEvent&) { received.fetch_add(1, std::memory_order_relaxed); });
    ASSERT_NE(sub, kInvalidCellSubscription);

    constexpr int kThreads = 4;
    constexpr int kPerThread = 250;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t)
    {
        threads.emplace_back([&, t]()
        {
            for (int i = 0; i < kPerThread; ++i)
            {
                CellEvent event;
                event.Type = CellEventType::Activated;
                event.Id = WorldSpace::ToCellId({ t, i });
                lifecycle.Publish(event);
            }
        });
    }
    for (auto& thread : threads) thread.join();

    EXPECT_EQ(lifecycle.GetPendingCount(), kThreads * kPerThread);
    EXPECT_EQ(lifecycle.Dispatch(), kThreads * kPerThread);
    EXPECT_EQ(received.load(), kThreads * kPerThread);
    EXPECT_EQ(lifecycle.GetPendingCount(), 0u);
}

TEST(Stage12WorldPartitionTests, UpdateHLODLevelsAndReturnedActiveSet)
{
    WorldPartition partition(WorldSpace(64.0f));
    partition.SetHLODSelector(std::make_unique<DistanceHLODSelector>(
        DistanceHLODSelector::DefaultLevels()));
    std::size_t activatedEvents = 0;
    const auto sub = partition.GetLifecycle().Subscribe(
        [&](const CellEvent& e)
        {
            if (e.Type == CellEventType::Activated) ++activatedEvents;
        });
    ASSERT_NE(sub, kInvalidCellSubscription);

    const DistanceHLODSelector selector(DistanceHLODSelector::DefaultLevels());
    const auto active = partition.Update({ 0.0f, 0.0f, 0.0f }, 100.0f, 140.0f,
        CellLayer::Terrain | CellLayer::Vegetation);
    EXPECT_EQ(active.size(), partition.GetActiveCellCount());
    EXPECT_TRUE(std::is_sorted(active.begin(), active.end()));
    for (CellId id : active)
    {
        const Cell* cell = partition.FindCell(id);
        ASSERT_NE(cell, nullptr);
        EXPECT_EQ(cell->State, CellState::Active);
        EXPECT_EQ(cell->Layers, CellLayer::Terrain | CellLayer::Vegetation);
        EXPECT_EQ(cell->HlodLevel, selector.SelectLevel(cell->Distance, 0.0f));
    }
    const Cell* center = partition.FindCell(
        partition.GetSpace().ToCellId({ 0, 0 }));
    ASSERT_NE(center, nullptr);
    EXPECT_EQ(center->HlodLevel, 0u);
    EXPECT_EQ(activatedEvents, active.size());
    EXPECT_EQ(partition.GetLifecycle().GetPendingCount(), 0u);
    EXPECT_EQ(partition.GetLifecycle().Dispatch(), 0u);
}

TEST(Stage12WorldPartitionTests, DeactivateAllCleansManagedEntities)
{
    World world;
    WorldPartition partition(WorldSpace(64.0f));
    partition.EnableSceneIntegration(world, true);
    const CellId id = partition.GetSpace().ToCellId({ 0, 0 });
    ASSERT_TRUE(partition.ActivateCell(id));
    const Entity prop = world.CreateEntity("Prop");
    world.AddComponent<TransformComponent>(prop.GetId());
    ASSERT_TRUE(partition.AssignEntityToCell(prop.GetId(), id));
    const CellId other = partition.GetSpace().ToCellId({ 1, 0 });
    ASSERT_TRUE(partition.ActivateCell(other));

    partition.DeactivateAll();
    EXPECT_EQ(partition.GetActiveCellCount(), 0u);
    EXPECT_FALSE(world.IsAlive(prop.GetId()));
    EXPECT_FALSE(partition.GetCellOfEntity(prop.GetId()).IsValid());
    EXPECT_FALSE(partition.FindCell(id)->RootEntity.IsValid());
    EXPECT_FALSE(partition.FindCell(other)->RootEntity.IsValid());
    EXPECT_EQ(partition.GetLifecycle().GetPendingCount(), 0u);
}

} // namespace
