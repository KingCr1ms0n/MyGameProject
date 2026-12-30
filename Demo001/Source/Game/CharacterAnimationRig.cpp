#include "Demo001/Source/Game/CharacterAnimationRig.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Aether::Demo001
{

namespace
{

using Animation::AnimationState;
using Animation::AnimationStateMachine;
using Animation::ParameterConditionOp;
using Animation::StateTransition;
using Animation::TransitionCondition;
using State = CharacterAnimationRig::LocomotionState;

constexpr const char* kStateNames[] = {
    "Idle", "Walk", "Run", "Jump", "Fall", "Land"
};

} // namespace

CharacterAnimationRig::CharacterAnimationRig(
    std::vector<std::shared_ptr<const Animation::AnimationClip>> clips)
{
    if (clips.size() < 4u)
    {
        return;
    }
    for (std::size_t i = 0; i < 4u; ++i)
    {
        if (!clips[i] || !clips[i]->IsValid())
        {
            return;
        }
    }

    auto machine = std::make_shared<AnimationStateMachine>();

    // Idle / Walk / Run / Jump come directly from Character.gltf.
    // Fall reuses the Jump clip at reduced speed; Land uses a short non-looping
    // slice of Idle so landing blends gently into the next locomotion state.
    const std::pair<uint32_t, float> stateConfigs[static_cast<std::size_t>(State::Count)] = {
        { 0u, 1.0f },  // Idle
        { 1u, 1.0f },  // Walk
        { 2u, 1.0f },  // Run
        { 3u, 1.0f },  // Jump
        { 3u, 0.35f }, // Fall
        { 0u, 1.0f }   // Land
    };
    for (std::size_t i = 0; i < static_cast<std::size_t>(State::Count); ++i)
    {
        const auto [clipIndex, speed] = stateConfigs[i];
        AnimationState state;
        state.Name = kStateNames[i];
        state.Clip = clips[clipIndex];
        state.Speed = speed;
        state.Loop = (i <= static_cast<std::size_t>(State::Run));
        if (machine->AddState(std::move(state)) != static_cast<uint32_t>(i))
        {
            return;
        }
    }
    machine->SetInitialState(static_cast<uint32_t>(State::Idle));
    m_stateMachine = std::move(machine);

    const TransitionCondition grounded = Condition(
        kGroundedParam, ParameterConditionOp::Greater, 0.5f);
    const TransitionCondition airborne = Condition(
        kGroundedParam, ParameterConditionOp::Less, 0.5f);
    const TransitionCondition rising = Condition(
        kVerticalVelocityParam, ParameterConditionOp::Greater, 0.5f);
    const TransitionCondition notRising = Condition(
        kVerticalVelocityParam, ParameterConditionOp::LessEqual, 0.5f);
    const TransitionCondition locomotionAtLeastWalk = Condition(
        kLocomotionParam, ParameterConditionOp::GreaterEqual, 1.0f);
    const TransitionCondition locomotionLessWalk = Condition(
        kLocomotionParam, ParameterConditionOp::Less, 1.0f);
    const TransitionCondition locomotionAtLeastRun = Condition(
        kLocomotionParam, ParameterConditionOp::GreaterEqual, 2.0f);
    const TransitionCondition locomotionLessRun = Condition(
        kLocomotionParam, ParameterConditionOp::Less, 2.0f);

    // Airborne transitions take priority over locomotion changes.
    for (State from : { State::Idle, State::Walk, State::Run, State::Land })
    {
        AddTransition(from, State::Jump, 0.10f, 100u, { airborne, rising });
        AddTransition(from, State::Fall, 0.14f, 95u, { airborne, notRising });
    }
    AddTransition(State::Jump, State::Fall, 0.18f, 90u,
        { airborne, notRising }, 0.12f);
    for (State from : { State::Jump, State::Fall })
    {
        AddTransition(from, State::Land, 0.16f, 85u, { grounded }, 0.10f);
    }

    // Grounded locomotion transitions. Hysteresis prevents flicker around
    // the walk/run boundary, while longer fades smooth out stops.
    AddTransition(State::Idle, State::Walk, 0.20f, 62u,
        { locomotionAtLeastWalk, locomotionLessRun, grounded });
    AddTransition(State::Idle, State::Run, 0.20f, 61u,
        { locomotionAtLeastRun, grounded });
    AddTransition(State::Walk, State::Idle, 0.26f, 56u,
        { locomotionLessWalk, grounded });
    AddTransition(State::Walk, State::Run, 0.20f, 55u,
        { locomotionAtLeastRun, grounded });
    AddTransition(State::Run, State::Walk, 0.24f, 51u,
        { locomotionAtLeastWalk, locomotionLessRun, grounded });
    AddTransition(State::Run, State::Idle, 0.28f, 50u,
        { locomotionLessWalk, grounded });
    AddTransition(State::Land, State::Idle, 0.20f, 46u,
        { locomotionLessWalk, grounded }, 0.18f);
    AddTransition(State::Land, State::Walk, 0.20f, 45u,
        { locomotionAtLeastWalk, locomotionLessRun, grounded }, 0.18f);
    AddTransition(State::Land, State::Run, 0.18f, 44u,
        { locomotionAtLeastRun, grounded }, 0.18f);
}

void CharacterAnimationRig::AddTransition(LocomotionState from, LocomotionState to,
    float fadeDuration, uint32_t priority,
    std::vector<Animation::TransitionCondition> conditions, float exitTime)
{
    if (!m_stateMachine) return;
    StateTransition transition;
    transition.FromState = static_cast<uint32_t>(from);
    transition.ToState = static_cast<uint32_t>(to);
    transition.FadeDuration = fadeDuration;
    transition.Priority = priority;
    transition.HasExitTime = exitTime > 0.0f;
    transition.ExitTime = exitTime;
    transition.Conditions = std::move(conditions);
    (void)m_stateMachine->AddTransition(std::move(transition));
}

Animation::TransitionCondition CharacterAnimationRig::Condition(
    const std::string& name, ParameterConditionOp op, float threshold)
{
    TransitionCondition condition;
    condition.ParameterName = name;
    condition.Op = op;
    condition.Threshold = threshold;
    return condition;
}

void CharacterAnimationRig::Update(
    float deltaTime, const Gameplay::CharacterSnapshot& snapshot)
{
    (void)deltaTime;
    if (!m_stateMachine) return;

    m_planarSpeed = std::sqrt(
        snapshot.Velocity.X * snapshot.Velocity.X +
        snapshot.Velocity.Z * snapshot.Velocity.Z);
    m_locomotionLevel = m_planarSpeed < kIdleToWalkSpeed
        ? 0.0f
        : (m_planarSpeed < kWalkToRunSpeed ? 1.0f : 2.0f);

    m_stateMachine->SetParameter(kSpeedParam, m_planarSpeed);
    m_stateMachine->SetParameter(kGroundedParam, snapshot.Grounded ? 1.0f : 0.0f);
    m_stateMachine->SetParameter(kVerticalVelocityParam, snapshot.Velocity.Y);
    m_stateMachine->SetParameter(kLocomotionParam, m_locomotionLevel);

    // Scale clip playback rate with actual ground speed so footsteps stay
    // locked to displacement instead of sliding across the terrain.
    const float walkRate = std::clamp(
        m_planarSpeed / kWalkNominalSpeed, 0.75f, 1.50f);
    const float runRate = std::clamp(
        m_planarSpeed / kRunNominalSpeed, 0.85f, 1.50f);
    (void)m_stateMachine->SetStateSpeed(static_cast<uint32_t>(State::Walk), walkRate);
    (void)m_stateMachine->SetStateSpeed(static_cast<uint32_t>(State::Run), runRate);
}

bool CharacterAnimationRig::Tick(float deltaTime, const Animation::Skeleton& skeleton,
    Animation::AnimationPose& outPose)
{
    return m_stateMachine && m_stateMachine->Tick(deltaTime, skeleton, outPose);
}

CharacterAnimationRig::LocomotionState CharacterAnimationRig::GetState() const noexcept
{
    if (!m_stateMachine) return State::Idle;
    return static_cast<State>(m_stateMachine->GetCurrentStateId());
}

const char* CharacterAnimationRig::GetStateName() const noexcept
{
    if (!m_stateMachine) return "None";
    const uint32_t id = m_stateMachine->GetCurrentStateId();
    return id < static_cast<uint32_t>(State::Count) ? kStateNames[id] : "None";
}

float CharacterAnimationRig::GetPlaybackRate() const noexcept
{
    if (!m_stateMachine) return 0.0f;
    const auto* state = m_stateMachine->GetState(m_stateMachine->GetCurrentStateId());
    return state ? state->Speed : 0.0f;
}

} // namespace Aether::Demo001
