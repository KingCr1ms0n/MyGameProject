#include "Gameplay/AI/NpcSystem.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_set>

#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"
#include "World/Terrain/ITerrainQuery.h"

namespace Aether::Gameplay
{

namespace
{

float HorizontalDistance(const Math::Vector3& a, const Math::Vector3& b) noexcept
{
    const float dx = a.X - b.X;
    const float dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dz * dz);
}

Math::Vector3 NormalizeXZ(const Math::Vector3& v) noexcept
{
    const float len = std::sqrt(v.X * v.X + v.Z * v.Z);
    if (len < 1e-5f) return {};
    return { v.X / len, 0.0f, v.Z / len };
}

} // namespace

struct NpcSystem::Agent
{
    uint32_t Id = 0;
    Scene::EntityId Entity = Scene::EntityId::Invalid();
    std::string Name;
    Scene::NpcComponent Component;
    Math::Vector3 Position{};
    Math::Vector3 Forward{ 0.0f, 0.0f, 1.0f };
    Physics::CharacterHandle Handle = 0;
    Blackboard Board;
    NpcPerception Perception;
    NpcPathFollower Follower;
    std::shared_ptr<BehaviorTree> Tree;
    uint64_t AppliedRevision = 0;
    BtStatus LastStatus = BtStatus::Failure;
    bool Active = false;
    bool Sleeping = false;
};

struct NpcSystem::Impl
{
    struct SoundRecord
    {
        NpcSoundEvent Event;
    };

    Physics::PhysicsWorld* Physics = nullptr;
    const INavigationQuery* Navigation = nullptr;
    const World::ITerrainQuery* Terrain = nullptr;
    World::CellLifecycle* Lifecycle = nullptr;
    World::CellLifecycleSubscription Subscription = World::kInvalidCellSubscription;
    uint32_t NextNpcId = 1;
    float DeltaTime = 0.0f;
    std::unordered_map<uint32_t, Agent> Agents;
    std::vector<uint32_t> Order;
    std::unordered_set<uint32_t> AllowedRepaths;
    std::vector<SoundRecord> Sounds;
};

NpcSystem::NpcSystem()
    : m_impl(std::make_unique<Impl>())
{
}

NpcSystem::~NpcSystem()
{
    Shutdown();
}

bool NpcSystem::Initialize(Physics::PhysicsWorld* physics,
    const INavigationQuery* navigation,
    const World::ITerrainQuery* terrain,
    World::CellLifecycle* cellLifecycle)
{
    Shutdown();
    m_impl->Physics = physics;
    m_impl->Navigation = navigation;
    m_impl->Terrain = terrain;
    m_impl->Lifecycle = cellLifecycle;
    m_impl->NextNpcId = 1;
    m_scheduler.Configure(m_config.CellSize,
        m_config.MaxPathQueriesPerFrame, m_config.MaxActiveAgents);
    m_scheduler.SetDefaultCellsActive(true);
    m_initialized = true;

    if (cellLifecycle)
    {
        m_impl->Subscription = cellLifecycle->Subscribe(
            [this](const World::CellEvent& event)
        {
            if (event.Type == World::CellEventType::Activated)
            {
                SetCellActive(event.Coord, true);
            }
            else if (event.Type == World::CellEventType::Deactivated)
            {
                SetCellActive(event.Coord, false);
            }
        });
    }
    return true;
}

void NpcSystem::Shutdown() noexcept
{
    if (m_impl && m_impl->Lifecycle && m_impl->Subscription != World::kInvalidCellSubscription)
    {
        m_impl->Lifecycle->Unsubscribe(m_impl->Subscription);
        m_impl->Subscription = World::kInvalidCellSubscription;
    }
    if (m_impl)
    {
        for (auto& [id, agent] : m_impl->Agents)
        {
            if (agent.Handle != 0 && m_impl->Physics)
            {
                m_impl->Physics->DestroyCharacter(agent.Handle);
            }
            agent.Handle = 0;
        }
        m_impl->Agents.clear();
        m_impl->Order.clear();
        m_impl->AllowedRepaths.clear();
        m_impl->Sounds.clear();
        m_impl->Physics = nullptr;
        m_impl->Navigation = nullptr;
        m_impl->Terrain = nullptr;
        m_impl->Lifecycle = nullptr;
    }
    m_scheduler.Clear();
    m_library.Clear();
    m_stats = NpcSystemStats{};
    m_elapsed = 0.0;
    m_initialized = false;
}

void NpcSystem::SetConfig(const NpcSystemConfig& config) noexcept
{
    m_config = config;
    m_scheduler.Configure(m_config.CellSize,
        m_config.MaxPathQueriesPerFrame, m_config.MaxActiveAgents);
}

bool NpcSystem::DefineBehavior(std::string name, std::string_view specJson, std::string& error)
{
    return m_library.Define(std::move(name), specJson, error);
}

uint32_t NpcSystem::RegisterNpc(Scene::EntityId entity,
    const Scene::NpcComponent& component, const Math::Vector3& feetPosition,
    std::string_view name)
{
    if (!m_initialized) return 0;
    const uint32_t id = m_impl->NextNpcId++;
    Agent agent;
    agent.Id = id;
    agent.Entity = entity;
    agent.Name = std::string(name);
    agent.Component = component;
    agent.Position = feetPosition;
    if (m_impl->Terrain && m_impl->Terrain->HasTerrain())
    {
        agent.Position.Y = m_impl->Terrain->HeightAt(feetPosition.X, feetPosition.Z);
    }
    if (HorizontalDistance(agent.Component.HomePosition, Math::Vector3{}) < 1e-4f)
    {
        agent.Component.HomePosition = agent.Position;
    }
    agent.Component.GoalPosition = agent.Position;
    agent.Follower.SetNavigation(m_impl->Navigation);
    agent.Follower.SetAutoRepath(false);
    agent.Follower.SetRepathInterval(component.RepathInterval);
    agent.Perception.Configure(component.SightRange,
        component.SightFovDegrees, component.HearingRange);
    agent.Board.Set(NpcKeys::GoalPosition, agent.Position);
    agent.Board.Set(NpcKeys::HasTarget, false);
    agent.Board.Set(NpcKeys::TargetVisible, false);
    agent.Board.Set(NpcKeys::ItemCount, 0);
    agent.Tree = m_library.Get(component.BehaviorTree);
    agent.AppliedRevision = agent.Tree ? agent.Tree->GetRevision() : 0;

    const auto [it, inserted] = m_impl->Agents.emplace(id, std::move(agent));
    if (!inserted) return 0;
    m_impl->Order.push_back(id);
    m_scheduler.Register(id, it->second.Position, component.GroupId);
    ActivateAgent(it->second);
    return id;
}

bool NpcSystem::UnregisterNpc(uint32_t npcId) noexcept
{
    const auto it = m_impl->Agents.find(npcId);
    if (it == m_impl->Agents.end()) return false;
    if (it->second.Handle != 0 && m_impl->Physics)
    {
        m_impl->Physics->DestroyCharacter(it->second.Handle);
    }
    m_impl->Agents.erase(it);
    m_impl->Order.erase(std::remove(m_impl->Order.begin(), m_impl->Order.end(), npcId),
        m_impl->Order.end());
    m_impl->AllowedRepaths.erase(npcId);
    m_scheduler.Unregister(npcId);
    RefreshCounts();
    return true;
}

bool NpcSystem::IsRegistered(uint32_t npcId) const noexcept
{
    return m_impl->Agents.find(npcId) != m_impl->Agents.end();
}

bool NpcSystem::AssignBehavior(uint32_t npcId, std::string_view treeName)
{
    auto it = m_impl->Agents.find(npcId);
    if (it == m_impl->Agents.end()) return false;
    const auto tree = m_library.Get(treeName);
    if (!tree) return false;
    it->second.Component.BehaviorTree = std::string(treeName);
    it->second.Tree = tree;
    it->second.AppliedRevision = tree->GetRevision();
    it->second.Board.Set(NpcKeys::BehaviorRevision,
        static_cast<int32_t>(tree->GetRevision() & 0x7FFFFFFF));
    return true;
}

bool NpcSystem::AssignBehaviorByName(std::string_view npcName, std::string_view treeName)
{
    for (auto& [id, agent] : m_impl->Agents)
    {
        if (agent.Name == npcName) return AssignBehavior(id, treeName);
    }
    return false;
}

bool NpcSystem::SetNpcGoal(uint32_t npcId, const Math::Vector3& goal)
{
    auto it = m_impl->Agents.find(npcId);
    if (it == m_impl->Agents.end()) return false;
    SetAgentGoal(it->second, goal);
    m_scheduler.SetNeedsPath(npcId);
    return true;
}

bool NpcSystem::SetNpcGoalByName(std::string_view npcName, const Math::Vector3& goal)
{
    for (auto& [id, agent] : m_impl->Agents)
    {
        if (agent.Name == npcName) return SetNpcGoal(id, goal);
    }
    return false;
}

bool NpcSystem::GetNpcPositionByName(std::string_view npcName,
    Math::Vector3& outPosition) const noexcept
{
    for (const auto& [id, agent] : m_impl->Agents)
    {
        if (agent.Name == npcName)
        {
            outPosition = agent.Position;
            return true;
        }
    }
    return false;
}

std::string NpcSystem::GetNpcStateByName(std::string_view npcName) const
{
    static constexpr const char* kTasks[] = {
        "Idle", "Patrol", "Investigate", "Combat", "Interact", "Trade"
    };
    static constexpr const char* kMotions[] = { "Idle", "Walk", "Run", "Blocked" };
    for (const auto& [id, agent] : m_impl->Agents)
    {
        if (agent.Name != npcName) continue;
        const uint32_t task = static_cast<uint32_t>(agent.Component.CurrentTask);
        const uint32_t motion = static_cast<uint32_t>(agent.Component.Motion);
        return std::string(kTasks[task % 6]) + "|" + kMotions[motion % 4] + "|" +
            std::to_string(static_cast<int32_t>(agent.Component.Health));
    }
    return {};
}

bool NpcSystem::SetNpcPosition(uint32_t npcId, const Math::Vector3& feetPosition)
{
    auto it = m_impl->Agents.find(npcId);
    if (it == m_impl->Agents.end()) return false;
    Agent& agent = it->second;
    agent.Position = feetPosition;
    if (m_impl->Terrain && m_impl->Terrain->HasTerrain())
    {
        agent.Position.Y = m_impl->Terrain->HeightAt(feetPosition.X, feetPosition.Z);
    }
    if (agent.Handle != 0 && m_impl->Physics)
    {
        if (!m_impl->Physics->SetCharacterPosition(agent.Handle, agent.Position))
        {
            return false;
        }
    }
    m_scheduler.UpdatePosition(npcId, agent.Position);
    return true;
}

void NpcSystem::EmitSound(const Math::Vector3& position, float radius, uint32_t sourceId)
{
    if (radius <= 0.0f) return;
    NpcSoundEvent sound;
    sound.Position = position;
    sound.Radius = radius;
    sound.Time = m_elapsed;
    sound.SourceId = sourceId;
    m_impl->Sounds.push_back({ sound });
}

void NpcSystem::SetCellActive(World::CellCoord cell, bool active)
{
    m_scheduler.SetCellActive(cell, active);
    for (auto& [id, agent] : m_impl->Agents)
    {
        if (m_scheduler.CellFor(agent.Position) != cell) continue;
        if (active) ActivateAgent(agent);
        else SleepAgent(agent);
    }
    RefreshCounts();
}

bool NpcSystem::IsCellActive(World::CellCoord cell) const noexcept
{
    return m_scheduler.IsCellActive(cell);
}

void NpcSystem::SetAllCellsActive(bool active) noexcept
{
    m_scheduler.SetDefaultCellsActive(active);
    for (auto& [id, agent] : m_impl->Agents)
    {
        if (active) ActivateAgent(agent);
        else SleepAgent(agent);
    }
    RefreshCounts();
}

void NpcSystem::ActivateAgent(Agent& agent)
{
    if (!m_scheduler.IsActive(agent.Id) || agent.Component.Health <= 0.0f) return;
    if (agent.Sleeping)
    {
        agent.Sleeping = false;
        agent.Component.Sleeping = false;
        agent.Board.Set(NpcKeys::BehaviorRevision,
            static_cast<int32_t>((agent.Tree ? agent.Tree->GetRevision() : 0) & 0x7FFFFFFF));
    }
    agent.Active = true;
    if (!agent.Handle && m_impl->Physics)
    {
        Physics::CharacterDesc desc;
        desc.Position = agent.Position;
        desc.Radius = 0.35f;
        desc.HalfHeight = 0.55f;
        desc.Mass = 70.0f;
        desc.MaxSlopeDegrees = 48.0f;
        desc.MaxStepHeight = 0.45f;
        agent.Handle = m_impl->Physics->CreateCharacter(desc);
    }
}

void NpcSystem::SleepAgent(Agent& agent) noexcept
{
    if (agent.Handle != 0 && m_impl->Physics)
    {
        m_impl->Physics->DestroyCharacter(agent.Handle);
        agent.Handle = 0;
    }
    agent.Follower.Clear();
    agent.Board.Clear();
    agent.Perception.Reset();
    agent.Tree.reset();
    agent.AppliedRevision = 0;
    agent.Active = false;
    agent.Sleeping = true;
    agent.LastStatus = BtStatus::Failure;
    agent.Component.Sleeping = true;
    agent.Component.Motion = Scene::NpcComponent::MotionState::Idle;
}

void NpcSystem::UpdatePerception(Agent& agent, float deltaTime,
    const Math::Vector3& playerPosition, const Math::Vector3& playerForward)
{
    (void)deltaTime;
    (void)playerForward;
    const Scene::NpcComponent& c = agent.Component;
    agent.Perception.Configure(c.SightRange, c.SightFovDegrees, c.HearingRange);

    const Math::Vector3 eye = agent.Position + Math::Vector3{ 0.0f, 1.55f, 0.0f };
    const bool unobstructed = m_impl->Navigation
        ? m_impl->Navigation->HasLineOfSight(eye, playerPosition) : true;
    const bool visible = agent.Perception.CanSee(eye, agent.Forward, playerPosition, unobstructed);

    bool heard = false;
    Math::Vector3 heardAt{};
    float heardRadius = 0.0f;
    for (const auto& record : m_impl->Sounds)
    {
        if (!agent.Perception.CanHear(agent.Position, record.Event)) continue;
        heard = true;
        heardAt = record.Event.Position;
        heardRadius = record.Event.Radius;
        ++m_stats.SoundsHeard;
    }

    const Math::Vector3 perceivedPosition = visible ? playerPosition : heardAt;
    const float distance = HorizontalDistance(agent.Position, perceivedPosition);
    agent.Perception.Observe(visible, heard, perceivedPosition, 0, distance, m_elapsed);
    agent.Perception.Update(m_elapsed, m_config.TargetMemorySeconds);

    const auto& state = agent.Perception.GetState();
    agent.Board.Set(NpcKeys::HasTarget, state.HasTarget);
    agent.Board.Set(NpcKeys::TargetVisible, visible);
    agent.Board.Set(NpcKeys::TargetPosition, state.TargetPosition);
    agent.Board.Set(NpcKeys::LastKnownTarget, state.TargetPosition);
    agent.Board.Set(NpcKeys::TargetNpcId, static_cast<int32_t>(state.TargetNpcId));
    if (heard)
    {
        agent.Board.Set(NpcKeys::SoundPosition, heardAt);
        agent.Board.Set(NpcKeys::SoundRadius, heardRadius);
    }
}

void NpcSystem::ApplySeparation(Agent& agent, Math::Vector3& desiredDirection) noexcept
{
    Math::Vector3 separation{};
    for (uint32_t otherId : m_impl->Order)
    {
        if (otherId == agent.Id) continue;
        const auto it = m_impl->Agents.find(otherId);
        if (it == m_impl->Agents.end() || !it->second.Active) continue;
        const float dx = agent.Position.X - it->second.Position.X;
        const float dz = agent.Position.Z - it->second.Position.Z;
        const float distSq = dx * dx + dz * dz;
        const float radius = m_config.SeparationRadius;
        if (distSq >= radius * radius || distSq < 1e-6f) continue;
        const float dist = std::sqrt(distSq);
        const float weight = (radius - dist) / radius;
        separation.X += (dx / dist) * weight;
        separation.Z += (dz / dist) * weight;
        ++m_stats.SeparationEvents;
    }
    if (separation.X != 0.0f || separation.Z != 0.0f)
    {
        const Math::Vector3 push = NormalizeXZ(separation) * m_config.SeparationStrength;
        desiredDirection = desiredDirection + push;
        desiredDirection.Y = 0.0f;
    }
}

void NpcSystem::UpdateMotion(Agent& agent, float deltaTime,
    const Math::Vector3& desiredDirection, float speed)
{
    Math::Vector3 direction = NormalizeXZ(desiredDirection);
    ApplySeparation(agent, direction);
    const Math::Vector3 velocity = NormalizeXZ(direction) * std::max(0.0f, speed);
    const bool moving = velocity.X != 0.0f || velocity.Z != 0.0f;
    if (moving)
    {
        agent.Forward = NormalizeXZ(velocity);
        agent.Component.Motion = speed > agent.Component.WalkSpeed + 0.25f
            ? Scene::NpcComponent::MotionState::Run
            : Scene::NpcComponent::MotionState::Walk;
    }
    else
    {
        agent.Component.Motion = Scene::NpcComponent::MotionState::Idle;
    }

    if (agent.Handle != 0 && m_impl->Physics)
    {
        m_impl->Physics->SetCharacterVelocity(agent.Handle, velocity);
        m_impl->Physics->UpdateCharacter(agent.Handle, deltaTime,
            Math::Vector3{ 0.0f, -18.0f, 0.0f });
        const Physics::CharacterState state = m_impl->Physics->GetCharacterState(agent.Handle);
        agent.Position = state.Position;
        if (m_impl->Terrain && m_impl->Terrain->HasTerrain())
        {
            const float ground = m_impl->Terrain->HeightAt(agent.Position.X, agent.Position.Z);
            if (agent.Position.Y < ground) agent.Position.Y = ground;
        }
    }
    else
    {
        agent.Position.X += velocity.X * deltaTime;
        agent.Position.Z += velocity.Z * deltaTime;
        if (m_impl->Terrain && m_impl->Terrain->HasTerrain())
        {
            agent.Position.Y = m_impl->Terrain->HeightAt(agent.Position.X, agent.Position.Z);
        }
    }
    m_scheduler.UpdatePosition(agent.Id, agent.Position);
}

void NpcSystem::SetAgentGoal(Agent& agent, const Math::Vector3& goal)
{
    if (agent.Follower.HasGoal() &&
        HorizontalDistance(agent.Follower.GetGoal(), goal) > 0.5f)
    {
        agent.Follower.Clear();
    }
    agent.Follower.SetGoal(goal);
    agent.Component.GoalPosition = goal;
    agent.Board.Set(NpcKeys::GoalPosition, goal);
    m_scheduler.SetNeedsPath(agent.Id);
}

bool NpcSystem::MoveAgentToward(Agent& agent, const Math::Vector3& goal,
    bool run, BtStatus& outStatus)
{
    SetAgentGoal(agent, goal);
    const bool allowed = m_impl->AllowedRepaths.count(agent.Id) > 0;
    if (allowed && agent.Follower.NeedsRepath(agent.Position, goal, m_elapsed))
    {
        if (agent.Follower.RequestPath(agent.Position, goal, m_elapsed))
        {
            ++m_stats.TotalPathQueries;
        }
    }
    if (!agent.Follower.HasPath())
    {
        if (agent.Follower.ReachedGoal(agent.Position, agent.Component.ArriveRadius))
        {
            agent.Component.Motion = Scene::NpcComponent::MotionState::Idle;
            outStatus = BtStatus::Success;
            return true;
        }
        if (!m_impl->Navigation)
        {
            // Kinematic fallback when no navigation mesh is attached.
            Math::Vector3 dir;
            float distance = 0.0f;
            const bool arrived = agent.Follower.Update(agent.Position,
                agent.Component.ArriveRadius, m_elapsed, dir, distance);
            if (arrived)
            {
                agent.Component.Motion = Scene::NpcComponent::MotionState::Idle;
                outStatus = BtStatus::Success;
                return true;
            }
            UpdateMotion(agent, m_impl->DeltaTime, dir,
                run ? agent.Component.RunSpeed : agent.Component.WalkSpeed);
            outStatus = BtStatus::Running;
            return false;
        }
        outStatus = BtStatus::Running;
        return false;
    }

    Math::Vector3 dir;
    float distance = 0.0f;
    const bool arrived = agent.Follower.Update(agent.Position,
        agent.Component.ArriveRadius, m_elapsed, dir, distance);
    if (arrived)
    {
        agent.Component.Motion = Scene::NpcComponent::MotionState::Idle;
        outStatus = BtStatus::Success;
        return true;
    }
    UpdateMotion(agent, m_impl->DeltaTime, dir,
        run ? agent.Component.RunSpeed : agent.Component.WalkSpeed);
    outStatus = BtStatus::Running;
    return false;
}

void NpcSystem::Tick(float deltaTime, const Math::Vector3& playerPosition,
    const Math::Vector3& playerForward)
{
    if (!m_initialized) return;
    const auto started = std::chrono::steady_clock::now();
    const float dt = std::min(std::max(deltaTime, 0.0f), 0.05f);
    m_impl->DeltaTime = dt;
    m_elapsed += static_cast<double>(dt);

    m_impl->Sounds.erase(std::remove_if(m_impl->Sounds.begin(), m_impl->Sounds.end(),
        [this](const Impl::SoundRecord& s) { return m_elapsed - s.Event.Time > 1.5; }),
        m_impl->Sounds.end());

    for (uint32_t id : m_scheduler.SelectActiveIds())
    {
        const auto it = m_impl->Agents.find(id);
        if (it != m_impl->Agents.end() &&
            it->second.Follower.HasGoal() && !it->second.Follower.HasPath())
        {
            m_scheduler.SetNeedsPath(id);
        }
    }
    const std::vector<uint32_t> selected = m_scheduler.SelectPathQueries(m_elapsed);
    m_impl->AllowedRepaths.clear();
    m_impl->AllowedRepaths.insert(selected.begin(), selected.end());
    m_stats.PathQueriesThisFrame = static_cast<uint32_t>(selected.size());

    for (uint32_t id : m_scheduler.SelectActiveIds())
    {
        auto it = m_impl->Agents.find(id);
        if (it == m_impl->Agents.end()) continue;
        Agent& agent = it->second;
        if (!agent.Active)
        {
            ActivateAgent(agent);
            if (!agent.Active) continue;
        }
        agent.Component.Sleeping = false;

        UpdatePerception(agent, dt, playerPosition, playerForward);

        if (agent.Tree)
        {
            const uint64_t revision = agent.Tree->GetRevision();
            if (agent.AppliedRevision != revision)
            {
                agent.AppliedRevision = revision;
                agent.Follower.Clear();
                agent.Board.Set(NpcKeys::BehaviorRevision,
                    static_cast<int32_t>(revision & 0x7FFFFFFF));
            }
            BtContext ctx{
                agent.Id, dt, m_elapsed, agent.Position,
                agent.Component, agent.Board, *this
            };
            agent.LastStatus = agent.Tree->Tick(ctx);
            agent.Component = ctx.Component;
            ++m_stats.BehaviorTicks;
        }

        if (agent.Handle != 0 && m_impl->Physics)
        {
            const Physics::CharacterState state = m_impl->Physics->GetCharacterState(agent.Handle);
            agent.Position = state.Position;
        }
        m_scheduler.UpdatePosition(agent.Id, agent.Position);
    }

    RefreshCounts();
    m_stats.LastTickMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
}

void NpcSystem::RefreshCounts() noexcept
{
    m_stats.RegisteredCount = static_cast<uint32_t>(m_impl->Agents.size());
    m_stats.ActiveCount = static_cast<uint32_t>(m_scheduler.GetActiveCount());
    m_stats.SleepingCount = 0;
    for (auto& [id, agent] : m_impl->Agents)
    {
        if (agent.Sleeping) ++m_stats.SleepingCount;
        agent.Component.Sleeping = agent.Sleeping;
    }
}

void NpcSystem::SyncToWorld(Scene::World& world)
{
    for (const auto& [id, agent] : m_impl->Agents)
    {
        if (!agent.Entity.IsValid() || !world.IsAlive(agent.Entity)) continue;
        auto* component = world.GetComponent<Scene::NpcComponent>(agent.Entity);
        if (component) *component = agent.Component;
        auto* transform = world.GetComponent<Scene::TransformComponent>(agent.Entity);
        if (transform)
        {
            transform->UseCustomLocalMatrix = false;
            transform->Position = agent.Position;
            transform->RefreshLocal();
        }
    }
    world.UpdateTransforms();
}

NpcAgentSnapshot NpcSystem::GetSnapshot(uint32_t npcId) const noexcept
{
    NpcAgentSnapshot snapshot;
    const auto it = m_impl->Agents.find(npcId);
    if (it == m_impl->Agents.end()) return snapshot;
    const Agent& agent = it->second;
    snapshot.Id = agent.Id;
    snapshot.Entity = agent.Entity;
    snapshot.Position = agent.Position;
    snapshot.Goal = agent.Follower.HasGoal() ? agent.Follower.GetGoal() : agent.Component.GoalPosition;
    snapshot.Component = agent.Component;
    snapshot.BehaviorTree = agent.Component.BehaviorTree;
    snapshot.BehaviorRevision = agent.AppliedRevision;
    snapshot.LastStatus = agent.LastStatus;
    snapshot.Active = agent.Active;
    snapshot.Sleeping = agent.Sleeping;
    snapshot.PathRepathCount = agent.Follower.GetRepathCount();
    snapshot.DistanceToGoal = HorizontalDistance(agent.Position, snapshot.Goal);
    return snapshot;
}

std::vector<NpcAgentSnapshot> NpcSystem::GetSnapshots() const
{
    std::vector<NpcAgentSnapshot> snapshots;
    snapshots.reserve(m_impl->Agents.size());
    for (uint32_t id : m_impl->Order)
    {
        snapshots.push_back(GetSnapshot(id));
    }
    return snapshots;
}

bool NpcSystem::EvaluateCondition(std::string_view name, const BtContext& ctx) const
{
    const auto it = m_impl->Agents.find(ctx.NpcId);
    if (it == m_impl->Agents.end()) return false;
    const Agent& agent = it->second;
    const auto& board = ctx.Board;
    const auto& c = ctx.Component;

    if (name == "always") return true;
    if (name == "never") return false;
    if (name == "has_target") return board.GetBool(NpcKeys::HasTarget, false);
    if (name == "target_visible") return agent.Perception.GetState().Visible;
    if (name == "heard_sound") return board.Has(NpcKeys::SoundPosition);
    if (name == "is_at_home")
        return HorizontalDistance(ctx.Position, c.HomePosition) <= c.ArriveRadius;
    if (name == "is_at_goal")
        return HorizontalDistance(ctx.Position, c.GoalPosition) <= c.ArriveRadius;
    if (name == "is_target_in_attack_range")
        return board.GetBool(NpcKeys::HasTarget, false) &&
               HorizontalDistance(ctx.Position, board.GetVector3(NpcKeys::TargetPosition)) <= c.AttackRange;
    if (name == "is_healthy") return c.Health > 0.0f;
    if (name == "is_dead") return c.Health <= 0.0f;
    if (name == "has_goal_items")
        return c.GoalItemCount >= board.GetInt("required_items", 3);
    if (name == "is_group_leader")
    {
        const uint32_t group = c.GroupId;
        return group != 0 && m_scheduler.GetGroupLeader(group) == ctx.NpcId;
    }
    if (name == "is_sleeping") return agent.Sleeping;
    return false;
}

BtStatus NpcSystem::ExecuteAction(std::string_view name, BtContext& ctx)
{
    auto it = m_impl->Agents.find(ctx.NpcId);
    if (it == m_impl->Agents.end()) return BtStatus::Failure;
    Agent& agent = it->second;
    Scene::NpcComponent& c = ctx.Component;
    BtStatus moveStatus = BtStatus::Failure;

    if (name == "set_task_idle") { c.CurrentTask = Scene::NpcComponent::Task::Idle; return BtStatus::Success; }
    if (name == "set_task_patrol") { c.CurrentTask = Scene::NpcComponent::Task::Patrol; return BtStatus::Success; }
    if (name == "set_task_investigate") { c.CurrentTask = Scene::NpcComponent::Task::Investigate; return BtStatus::Success; }
    if (name == "set_task_combat") { c.CurrentTask = Scene::NpcComponent::Task::Combat; return BtStatus::Success; }
    if (name == "set_task_interact") { c.CurrentTask = Scene::NpcComponent::Task::Interact; return BtStatus::Success; }
    if (name == "set_task_trade") { c.CurrentTask = Scene::NpcComponent::Task::Trade; return BtStatus::Success; }

    if (name == "idle")
    {
        agent.Follower.Clear();
        c.Motion = Scene::NpcComponent::MotionState::Idle;
        return BtStatus::Running;
    }
    if (name == "wait")
    {
        float remaining = ctx.Board.GetFloat(NpcKeys::WaitRemaining, 0.0f);
        if (remaining <= 0.0f)
        {
            remaining = std::max(0.05f, ctx.Board.GetFloat("wait_seconds", 0.5f));
        }
        remaining -= ctx.DeltaTime;
        if (remaining > 0.0f)
        {
            ctx.Board.Set(NpcKeys::WaitRemaining, remaining);
            c.Motion = Scene::NpcComponent::MotionState::Idle;
            return BtStatus::Running;
        }
        ctx.Board.Set(NpcKeys::WaitRemaining, 0.0f);
        return BtStatus::Success;
    }

    if (name == "move_to_target" || name == "move_to_last_known")
    {
        if (!ctx.Board.GetBool(NpcKeys::HasTarget, false)) return BtStatus::Failure;
        const Math::Vector3 target = ctx.Board.GetVector3(name == "move_to_target"
            ? NpcKeys::TargetPosition : NpcKeys::LastKnownTarget);
        const bool arrived = MoveAgentToward(agent, target, false, moveStatus);
        if (arrived) c.CurrentTask = Scene::NpcComponent::Task::Investigate;
        return moveStatus;
    }
    if (name == "move_to_home")
    {
        MoveAgentToward(agent, c.HomePosition, false, moveStatus);
        return moveStatus;
    }
    if (name == "move_to_goal")
    {
        MoveAgentToward(agent, c.GoalPosition, false, moveStatus);
        return moveStatus;
    }
    if (name == "investigate_sound")
    {
        if (!ctx.Board.Has(NpcKeys::SoundPosition)) return BtStatus::Failure;
        c.CurrentTask = Scene::NpcComponent::Task::Investigate;
        const bool arrived = MoveAgentToward(agent,
            ctx.Board.GetVector3(NpcKeys::SoundPosition), false, moveStatus);
        if (arrived) ctx.Board.Erase(NpcKeys::SoundPosition);
        return moveStatus;
    }
    if (name == "patrol")
    {
        c.CurrentTask = Scene::NpcComponent::Task::Patrol;
        const int32_t index = ctx.Board.GetInt(NpcKeys::PatrolIndex, 0);
        const float angle = static_cast<float>(index % 8) * 0.7853981634f;
        const float radius = std::max(2.0f, ctx.Board.GetFloat("patrol_radius", 6.0f));
        const Math::Vector3 point{
            c.HomePosition.X + std::cos(angle) * radius,
            c.HomePosition.Y,
            c.HomePosition.Z + std::sin(angle) * radius
        };
        if (MoveAgentToward(agent, point, false, moveStatus))
        {
            ctx.Board.Set(NpcKeys::PatrolIndex, index + 1);
            return BtStatus::Success;
        }
        return moveStatus;
    }
    if (name == "follow_leader")
    {
        const uint32_t leaderId = m_scheduler.GetGroupLeader(c.GroupId);
        if (leaderId == 0 || leaderId == ctx.NpcId) return BtStatus::Failure;
        const auto leaderIt = m_impl->Agents.find(leaderId);
        if (leaderIt == m_impl->Agents.end()) return BtStatus::Failure;
        const float angle = static_cast<float>(ctx.NpcId % 8) * 0.7853981634f;
        const Math::Vector3 followPoint{
            leaderIt->second.Position.X + std::cos(angle) * 2.0f,
            leaderIt->second.Position.Y,
            leaderIt->second.Position.Z + std::sin(angle) * 2.0f
        };
        MoveAgentToward(agent, followPoint, false, moveStatus);
        return moveStatus;
    }
    if (name == "attack_target")
    {
        if (!ctx.Board.GetBool(NpcKeys::HasTarget, false)) return BtStatus::Failure;
        c.CurrentTask = Scene::NpcComponent::Task::Combat;
        const Math::Vector3 target = ctx.Board.GetVector3(NpcKeys::TargetPosition);
        if (HorizontalDistance(ctx.Position, target) > c.AttackRange)
        {
            MoveAgentToward(agent, target, true, moveStatus);
            return moveStatus;
        }
        float targetHp = ctx.Board.GetFloat("target_health", 100.0f);
        targetHp = std::max(0.0f, targetHp - c.AttackDamage);
        ctx.Board.Set("target_health", targetHp);
        ++m_stats.Attacks;
        return BtStatus::Success;
    }
    if (name == "interact")
    {
        c.CurrentTask = Scene::NpcComponent::Task::Interact;
        const int32_t items = ctx.Board.GetInt(NpcKeys::ItemCount, 0) + 1;
        ctx.Board.Set(NpcKeys::ItemCount, items);
        ++m_stats.ItemsCollected;
        return BtStatus::Success;
    }
    if (name == "collect_item")
    {
        c.CurrentTask = Scene::NpcComponent::Task::Interact;
        if (MoveAgentToward(agent, c.GoalPosition, false, moveStatus))
        {
            ctx.Board.Set(NpcKeys::ItemCount,
                ctx.Board.GetInt(NpcKeys::ItemCount, 0) + 1);
            ++c.GoalItemCount;
            ++m_stats.ItemsCollected;
            return BtStatus::Success;
        }
        return moveStatus;
    }
    if (name == "trade")
    {
        const int32_t required = ctx.Board.GetInt("required_items", 3);
        if (c.GoalItemCount < required) return BtStatus::Failure;
        c.Gold += c.GoalItemCount * 5;
        c.GoalItemCount = 0;
        c.CurrentTask = Scene::NpcComponent::Task::Trade;
        return BtStatus::Success;
    }
    if (name == "heal")
    {
        c.Health = std::min(c.MaxHealth, c.Health + 10.0f);
        return BtStatus::Success;
    }
    return BtStatus::Failure;
}

} // namespace Aether::Gameplay
