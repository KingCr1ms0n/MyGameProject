#pragma once

#include <cstdint>
#include <string>

#include "Core/Math/Vector3.h"

namespace Aether::Scene
{

// OW-018: data-driven NPC description attached to ECS entities. The runtime
// state is written back by Gameplay::NpcSystem and round-trips through
// SceneSerializer ("npc" node). Pure data: no dependency on AI/Physics/Script.
struct NpcComponent
{
    enum class Role : uint8_t { Villager = 0, Guard = 1, Merchant = 2, Follower = 3 };
    enum class Task : uint8_t
    {
        Idle = 0,
        Patrol = 1,
        Investigate = 2,
        Combat = 3,
        Interact = 4,
        Trade = 5
    };
    enum class MotionState : uint8_t { Idle = 0, Walk = 1, Run = 2, Blocked = 3 };

    std::string BehaviorTree;       // name of the (hot-reloadable) behavior tree
    uint32_t GroupId = 0;           // 0 = no group
    uint32_t FollowTargetId = 0;    // 0 = not a follower
    Role NpcRole = Role::Villager;
    Task CurrentTask = Task::Idle;
    MotionState Motion = MotionState::Idle;

    float WalkSpeed = 2.2f;
    float RunSpeed = 4.5f;
    float SightRange = 18.0f;
    float SightFovDegrees = 110.0f;
    float HearingRange = 8.0f;
    float AttackRange = 2.0f;
    float AttackDamage = 8.0f;
    float Health = 100.0f;
    float MaxHealth = 100.0f;
    float RepathInterval = 0.75f;
    float ArriveRadius = 0.6f;

    int32_t Gold = 0;
    int32_t InventoryCapacity = 8;
    int32_t GoalItemCount = 0;      // minimal task/item loop: collect N items

    bool Active = true;
    bool Sleeping = false;          // set when owning World Partition cell unloads
    Math::Vector3 HomePosition{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 GoalPosition{ 0.0f, 0.0f, 0.0f };
};

} // namespace Aether::Scene
