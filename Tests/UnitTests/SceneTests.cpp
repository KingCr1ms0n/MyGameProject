#include <gtest/gtest.h>

#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "Scene/Entity.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace
{

using Aether::Scene::Entity;
using Aether::Scene::EntityId;
using Aether::Scene::World;

TEST(EntityIdTests, PackingEqualityAndHash)
{
    EXPECT_FALSE(EntityId::Invalid().IsValid());
    EXPECT_EQ(EntityId::Invalid().GetValue(), 0ull);
    EXPECT_EQ(EntityId::Invalid().GetIndex(), 0u);
    EXPECT_EQ(EntityId::Invalid().GetGeneration(), 0u);

    const EntityId id(7, 3);
    EXPECT_TRUE(id.IsValid());
    EXPECT_EQ(id.GetIndex(), 7u);
    EXPECT_EQ(id.GetGeneration(), 3u);
    EXPECT_EQ(id.GetValue(), (3ull << 32) | 7ull);
    EXPECT_EQ(id, EntityId(7, 3));
    EXPECT_NE(id, EntityId(7, 4));
    EXPECT_NE(id, EntityId(8, 3));

    const EntityId extremes(0xFFFFFFFFu, 0xFFFFFFFFu);
    EXPECT_EQ(extremes.GetIndex(), 0xFFFFFFFFu);
    EXPECT_EQ(extremes.GetGeneration(), 0xFFFFFFFFu);

    std::unordered_map<EntityId, std::string> lookup;
    lookup.emplace(id, "first");
    lookup.emplace(extremes, "second");
    EXPECT_EQ(lookup.at(EntityId(7, 3)), "first");
    EXPECT_EQ(lookup.at(extremes), "second");
}

TEST(EntityTests, DefaultAndUnownedHandlesAreSafe)
{
    static_assert(!std::is_copy_constructible_v<World>);
    static_assert(!std::is_move_constructible_v<World>);

    Entity empty;
    EXPECT_FALSE(empty.IsValid());
    EXPECT_FALSE(static_cast<bool>(empty));
    EXPECT_EQ(empty.GetId(), EntityId::Invalid());
    EXPECT_EQ(empty.GetWorld(), nullptr);
    EXPECT_TRUE(empty.GetName().empty());
    empty.SetName("ignored");
    empty.Destroy();
    EXPECT_FALSE(empty.IsValid());

    World world;
    const Entity invalidId(&world, EntityId::Invalid());
    EXPECT_FALSE(invalidId.IsValid());
    EXPECT_TRUE(invalidId.GetName().empty());
    invalidId.SetName("ignored");
    invalidId.Destroy();

    const Entity unknownId(&world, EntityId(0, 1));
    EXPECT_FALSE(unknownId.IsValid());
    EXPECT_TRUE(unknownId.GetName().empty());
    unknownId.Destroy();
    EXPECT_EQ(world.GetEntityCount(), 0u);
}

TEST(WorldTests, CreateDestroyAndSlotReuse)
{
    World world;
    const Entity a = world.CreateEntity("A");
    const Entity b = world.CreateEntity("B");
    const Entity c = world.CreateEntity("C");

    EXPECT_TRUE(a.IsValid());
    EXPECT_TRUE(b.IsValid());
    EXPECT_TRUE(c.IsValid());
    EXPECT_EQ(a.GetId(), EntityId(0, 1));
    EXPECT_EQ(b.GetId(), EntityId(1, 1));
    EXPECT_EQ(c.GetId(), EntityId(2, 1));
    EXPECT_EQ(world.GetEntityCount(), 3u);
    EXPECT_EQ(world.GetSlotCount(), 3u);
    EXPECT_EQ(world.GetEntityName(c.GetId()), "C");

    EXPECT_TRUE(world.DestroyEntity(b.GetId()));
    EXPECT_FALSE(world.IsAlive(b.GetId()));
    EXPECT_FALSE(b.IsValid());
    EXPECT_EQ(world.GetEntityCount(), 2u);
    EXPECT_FALSE(world.DestroyEntity(b.GetId()));
    EXPECT_EQ(world.GetEntityCount(), 2u);

    const Entity d = world.CreateEntity("D");
    EXPECT_EQ(d.GetId(), EntityId(1, 2));
    EXPECT_EQ(d.GetName(), "D");
    EXPECT_EQ(world.GetEntityCount(), 3u);
    EXPECT_EQ(world.GetSlotCount(), 3u);
    EXPECT_EQ(world.GetEntityName(b.GetId()), "");
    EXPECT_FALSE(world.IsAlive(b.GetId()));
    EXPECT_EQ(world.GetEntity(d.GetId()), d);
    EXPECT_EQ(world.GetEntity(b.GetId()), Entity{});
}

TEST(WorldTests, StaleHandlesNeverResolveToNewEntities)
{
    World world;
    const Entity first = world.CreateEntity("Original");
    const EntityId staleId = first.GetId();
    Entity current = first;

    for (uint32_t i = 0; i < 20; ++i)
    {
        current.Destroy();
        EXPECT_FALSE(current.IsValid());
        EXPECT_FALSE(world.IsAlive(staleId));
        EXPECT_EQ(world.GetEntity(staleId), Entity{});
        EXPECT_FALSE(world.DestroyEntity(staleId));

        current = world.CreateEntity("Recycled " + std::to_string(i));
        EXPECT_EQ(current.GetId().GetIndex(), staleId.GetIndex());
        EXPECT_NE(current.GetId(), staleId);
        EXPECT_FALSE(first.IsValid());
        EXPECT_TRUE(first.GetName().empty());
        first.SetName("Must not affect current entity");
        first.Destroy();
        EXPECT_TRUE(current.IsValid());
        EXPECT_EQ(current.GetName(), "Recycled " + std::to_string(i));
    }
    EXPECT_EQ(world.GetEntityCount(), 1u);
    EXPECT_EQ(world.GetEntityName(staleId), "");
}

TEST(WorldTests, NameLookupAndMutation)
{
    World world;
    const Entity cameraA = world.CreateEntity("Camera");
    const Entity light = world.CreateEntity("Light");
    const Entity cameraB = world.CreateEntity("Camera");
    const Entity unnamed = world.CreateEntity();

    EXPECT_EQ(world.FindEntityByName("Camera"), cameraA);
    EXPECT_EQ(world.FindEntityByName("Light"), light);
    EXPECT_EQ(world.FindEntityByName("Missing"), Entity{});
    EXPECT_EQ(world.FindEntityByName(""), unnamed);

    cameraA.SetName("MainCamera");
    EXPECT_EQ(world.GetEntityName(cameraA.GetId()), "MainCamera");
    EXPECT_EQ(world.GetEntityName(cameraB.GetId()), "Camera");
    EXPECT_EQ(world.FindEntityByName("Camera"), cameraB);
    EXPECT_EQ(world.FindEntityByName("MainCamera"), cameraA);

    world.SetEntityName(light.GetId(), "SunLight");
    EXPECT_EQ(light.GetName(), "SunLight");
    EXPECT_EQ(world.FindEntityByName("Light"), Entity{});

    light.Destroy();
    EXPECT_EQ(world.FindEntityByName("SunLight"), Entity{});
    EXPECT_EQ(world.GetEntityName(light.GetId()), "");
    world.SetEntityName(light.GetId(), "Ignored");
    EXPECT_EQ(world.GetEntityCount(), 3u);
}

TEST(WorldTests, IterationOrderAndDestroyWhileIterating)
{
    World world;
    world.Reserve(32);
    for (uint32_t i = 0; i < 6; ++i)
    {
        world.CreateEntity("E" + std::to_string(i));
    }

    const std::vector<Entity> entities = world.GetEntities();
    ASSERT_EQ(entities.size(), 6u);
    for (uint32_t i = 0; i < 6; ++i)
    {
        EXPECT_EQ(entities[i].GetId().GetIndex(), i);
        EXPECT_EQ(entities[i].GetName(), "E" + std::to_string(i));
    }

    const std::vector<EntityId> ids = world.GetEntityIds();
    ASSERT_EQ(ids.size(), 6u);
    for (uint32_t i = 0; i < 6; ++i)
    {
        EXPECT_EQ(ids[i], entities[i].GetId());
    }

    uint32_t visited = 0;
    world.ForEachEntity([&world, &visited](Entity entity)
    {
        ++visited;
        const uint32_t index = entity.GetId().GetIndex();
        if (index % 2 == 0)
        {
            entity.Destroy();
            EXPECT_FALSE(world.IsAlive(entity.GetId()));
        }
    });
    EXPECT_EQ(visited, 6u);
    EXPECT_EQ(world.GetEntityCount(), 3u);

    const std::vector<Entity> remaining = world.GetEntities();
    ASSERT_EQ(remaining.size(), 3u);
    EXPECT_EQ(remaining[0].GetName(), "E1");
    EXPECT_EQ(remaining[1].GetName(), "E3");
    EXPECT_EQ(remaining[2].GetName(), "E5");
}

TEST(WorldTests, ClearInvalidatesAllHandlesAndReusesSlots)
{
    World world;
    world.Reserve(64);
    std::vector<EntityId> oldIds;
    for (uint32_t i = 0; i < 10; ++i)
    {
        oldIds.push_back(world.CreateEntity("N" + std::to_string(i)).GetId());
    }
    EXPECT_GE(world.GetCapacity(), 64u);

    world.Clear();
    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_EQ(world.GetSlotCount(), 10u);
    EXPECT_GE(world.GetCapacity(), 64u);
    EXPECT_TRUE(world.GetEntities().empty());
    EXPECT_TRUE(world.GetEntityIds().empty());
    for (EntityId id : oldIds)
    {
        EXPECT_FALSE(world.IsAlive(id));
        EXPECT_EQ(world.GetEntity(id), Entity{});
        EXPECT_TRUE(world.GetEntityName(id).empty());
        EXPECT_FALSE(world.DestroyEntity(id));
    }

    for (uint32_t i = 0; i < 10; ++i)
    {
        const Entity fresh = world.CreateEntity("Fresh" + std::to_string(i));
        EXPECT_EQ(fresh.GetId().GetIndex(), i);
        EXPECT_GE(fresh.GetId().GetGeneration(), 2u);
        EXPECT_NE(fresh.GetId(), oldIds[i]);
        EXPECT_FALSE(world.IsAlive(oldIds[i]));
    }
    EXPECT_EQ(world.GetEntityCount(), 10u);
    EXPECT_EQ(world.GetSlotCount(), 10u);
}

TEST(WorldTests, MultipleWorldsAreIsolated)
{
    World first;
    World second;
    const Entity a = first.CreateEntity("A");
    const Entity b = second.CreateEntity("B");

    EXPECT_EQ(a.GetWorld(), &first);
    EXPECT_EQ(b.GetWorld(), &second);
    EXPECT_EQ(a.GetId(), b.GetId());
    EXPECT_NE(a, b);

    EXPECT_FALSE(first.DestroyEntity(b));
    EXPECT_FALSE(second.DestroyEntity(a));
    EXPECT_TRUE(a.IsValid());
    EXPECT_TRUE(b.IsValid());

    // A hand-built handle with the right World and ID is valid there, but
    // destroying it only affects its own World.
    const Entity aliasInSecond(&second, a.GetId());
    EXPECT_TRUE(aliasInSecond.IsValid());
    EXPECT_EQ(aliasInSecond.GetName(), "B");
    aliasInSecond.Destroy();
    EXPECT_FALSE(b.IsValid());
    EXPECT_TRUE(a.IsValid());
    EXPECT_EQ(first.GetEntityCount(), 1u);
    EXPECT_EQ(second.GetEntityCount(), 0u);
}

TEST(WorldTests, HighVolumeCreateDestroyStress)
{
    World world;
    constexpr uint32_t kEntities = 16;

    for (uint32_t round = 0; round < 200; ++round)
    {
        std::vector<Entity> live;
        live.reserve(kEntities);
        for (uint32_t i = 0; i < kEntities; ++i)
        {
            live.push_back(world.CreateEntity("R" + std::to_string(round)));
        }
        ASSERT_EQ(world.GetEntityCount(), kEntities);
        // Free-list reuse order is LIFO, so creation order need not match
        // slot-index iteration order; verify iteration resolves every handle.
        const std::vector<EntityId> ids = world.GetEntityIds();
        ASSERT_EQ(ids.size(), kEntities);
        uint32_t previousIndex = 0;
        for (EntityId id : ids)
        {
            EXPECT_GE(id.GetIndex(), previousIndex);
            previousIndex = id.GetIndex();
            EXPECT_EQ(world.GetEntity(id).GetId(), id);
        }
        for (const Entity& entity : live)
        {
            EXPECT_TRUE(entity.IsValid());
        }

        for (uint32_t i = 0; i < kEntities; i += 2)
        {
            live[i].Destroy();
            EXPECT_FALSE(live[i].IsValid());
        }
        EXPECT_EQ(world.GetEntityCount(), kEntities / 2);
        EXPECT_EQ(world.GetEntities().size(), kEntities / 2);

        for (const Entity& entity : live)
        {
            entity.Destroy();
        }
        EXPECT_EQ(world.GetEntityCount(), 0u);
        EXPECT_TRUE(world.GetEntities().empty());
    }

    EXPECT_EQ(world.GetSlotCount(), kEntities);
    world.Clear();
    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_TRUE(world.GetEntities().empty());
}

} // namespace
