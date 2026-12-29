#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Gameplay/AI/BehaviorTree.h"
#include "Gameplay/AI/NpcPathFollower.h"
#include "Gameplay/AI/NpcPerception.h"
#include "Gameplay/AI/NpcScheduler.h"
#include "Gameplay/Navigation/NavigationTypes.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/EntityId.h"
#include "World/CellEvent.h"

namespace Aether::World
{
class ITerrainQuery;
class CellLifecycle;
} // namespace Aether::World

namespace Aether::Scene
{
class World;
} // namespace Aether::Scene

namespace Aether::Gameplay
{

struct NpcSystemConfig
{
    float CellSize = 64.0f;
    uint32_t MaxPathQueriesPerFrame = 4;
    uint32_t MaxActiveAgents = 64;
    float SeparationRadius = 1.1f;
    float SeparationStrength = 2.0f;
    float TargetMemorySeconds = 5.0f;
};

struct NpcAgentSnapshot
{
    uint32_t Id = 0;
    Scene::EntityId Entity = Scene::EntityId::Invalid();
    Math::Vector3 Position{};
    Math::Vector3 Goal{};
    Scene::NpcComponent Component;
    std::string BehaviorTree;
    uint64_t BehaviorRevision = 0;
    BtStatus LastStatus = BtStatus::Failure;
    bool Active = false;
    bool Sleeping = false;
    uint32_t PathRepathCount = 0;
    float DistanceToGoal = 0.0f;
};

struct NpcSystemStats
{
    uint32_t RegisteredCount = 0;
    uint32_t ActiveCount = 0;
    uint32_t SleepingCount = 0;
    uint32_t PathQueriesThisFrame = 0;
    uint32_t TotalPathQueries = 0;
    uint32_t SeparationEvents = 0;
    uint32_t SoundsHeard = 0;
    uint32_t Attacks = 0;
    uint32_t ItemsCollected = 0;
    uint32_t BehaviorTicks = 0;
    double LastTickMs = 0.0;
};

// OW-018 full NPC behavior system: behavior tree execution, sight/hearing
// perception, INavigationQuery path following, separation avoidance, group
// scheduling, minimal task/item/combat loop and World Partition sleep/wake.
class NpcSystem final : public INpcBehaviorHost
{
public:
    NpcSystem();
    ~NpcSystem() override;
    NpcSystem(const NpcSystem&) = delete;
    NpcSystem& operator=(const NpcSystem&) = delete;

    bool Initialize(Physics::PhysicsWorld* physics,
        const INavigationQuery* navigation,
        const World::ITerrainQuery* terrain = nullptr,
        World::CellLifecycle* cellLifecycle = nullptr);
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_initialized; }
    void SetConfig(const NpcSystemConfig& config) noexcept;
    const NpcSystemConfig& GetConfig() const noexcept { return m_config; }

    BehaviorTreeLibrary& GetBehaviorLibrary() noexcept { return m_library; }
    const BehaviorTreeLibrary& GetBehaviorLibrary() const noexcept { return m_library; }
    bool DefineBehavior(std::string name, std::string_view specJson, std::string& error);

    uint32_t RegisterNpc(Scene::EntityId entity, const Scene::NpcComponent& component,
        const Math::Vector3& feetPosition, std::string_view name = {});
    bool UnregisterNpc(uint32_t npcId) noexcept;
    bool IsRegistered(uint32_t npcId) const noexcept;
    bool AssignBehavior(uint32_t npcId, std::string_view treeName);
    bool AssignBehaviorByName(std::string_view npcName, std::string_view treeName);
    bool SetNpcGoal(uint32_t npcId, const Math::Vector3& goal);
    bool SetNpcGoalByName(std::string_view npcName, const Math::Vector3& goal);
    bool GetNpcPositionByName(std::string_view npcName,
        Math::Vector3& outPosition) const noexcept;
    std::string GetNpcStateByName(std::string_view npcName) const;
    bool SetNpcPosition(uint32_t npcId, const Math::Vector3& feetPosition);
    void EmitSound(const Math::Vector3& position, float radius, uint32_t sourceId = 0);

    // World Partition cell activation/sleep. Deactivating destroys physics
    // handles and clears paths; no raw agent pointers survive unloading.
    void SetCellActive(World::CellCoord cell, bool active);
    bool IsCellActive(World::CellCoord cell) const noexcept;
    void SetAllCellsActive(bool active) noexcept;

    void Tick(float deltaTime, const Math::Vector3& playerPosition,
        const Math::Vector3& playerForward = { 0.0f, 0.0f, 1.0f });
    void SyncToWorld(Scene::World& world);

    NpcAgentSnapshot GetSnapshot(uint32_t npcId) const noexcept;
    std::vector<NpcAgentSnapshot> GetSnapshots() const;
    const NpcSystemStats& GetStats() const noexcept { return m_stats; }
    double GetElapsedTime() const noexcept { return m_elapsed; }

    // INpcBehaviorHost
    bool EvaluateCondition(std::string_view name, const BtContext& ctx) const override;
    BtStatus ExecuteAction(std::string_view name, BtContext& ctx) override;

private:
    struct Agent;
    struct Impl;

    void ActivateAgent(Agent& agent);
    void SleepAgent(Agent& agent) noexcept;
    void UpdatePerception(Agent& agent, float deltaTime,
        const Math::Vector3& playerPosition, const Math::Vector3& playerForward);
    void UpdateMotion(Agent& agent, float deltaTime,
        const Math::Vector3& desiredDirection, float speed);
    void ApplySeparation(Agent& agent, Math::Vector3& desiredDirection) noexcept;
    void RefreshCounts() noexcept;
    void SetAgentGoal(Agent& agent, const Math::Vector3& goal);
    bool MoveAgentToward(Agent& agent, const Math::Vector3& goal,
        bool run, BtStatus& outStatus);

    std::unique_ptr<Impl> m_impl;
    NpcSystemConfig m_config;
    BehaviorTreeLibrary m_library;
    NpcScheduler m_scheduler;
    NpcSystemStats m_stats;
    double m_elapsed = 0.0;
    bool m_initialized = false;
};

} // namespace Aether::Gameplay
