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
    "Idle", "Walk", "Run", "Jump", "Fall", "Land",
    "TurnLeft", "TurnRight", "Stop", "Swim", "Hit"
};

constexpr uint32_t kStateClips[] = {
    0u, 1u, 2u, 3u, 3u, 0u, 4u, 5u, 6u, 7u, 9u
};

constexpr float kStateBaseSpeeds[] = {
    1.0f, 1.0f, 1.0f, 1.0f, 0.35f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f
};

constexpr bool kStateLoops[] = {
    true, true, true, false, false, false,
    false, false, false, true, false
};

float SmoothRamp(float value) noexcept
{
    const float x = std::clamp(value, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

} // namespace

CharacterAnimationRig::CharacterAnimationRig(
    std::vector<std::shared_ptr<const Animation::AnimationClip>> clips,
    const Animation::Skeleton* skeleton)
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

    const bool canExtend = clips.size() >= 10u && skeleton != nullptr;
    if (canExtend)
    {
        for (std::size_t i = 4u; i < 10u; ++i)
        {
            if (!clips[i] || !clips[i]->IsValid())
            {
                return;
            }
        }
    }
    m_extended = canExtend;
    const std::size_t stateCount = canExtend
        ? static_cast<std::size_t>(State::Count)
        : static_cast<std::size_t>(State::Land) + 1u;

    auto machine = std::make_shared<AnimationStateMachine>();
    for (std::size_t i = 0; i < stateCount; ++i)
    {
        AnimationState state;
        state.Name = kStateNames[i];
        state.Clip = clips[kStateClips[i]];
        state.Speed = kStateBaseSpeeds[i];
        state.Loop = kStateLoops[i];
        if (machine->AddState(std::move(state)) != static_cast<uint32_t>(i))
        {
            return;
        }
    }
    machine->SetInitialState(static_cast<uint32_t>(State::Idle));
    m_stateMachine = std::move(machine);

    BuildBaseTransitions();
    if (m_extended)
    {
        BuildExtendedTransitions();

        // Upper-body Interact overlay: lets the character reach for objects
        // without interrupting lower-body locomotion.
        m_skeleton = skeleton;
        m_interactClip = clips[8u];
        auto layers = std::make_shared<Animation::AnimationLayerStack>();
        Animation::AnimationLayer layer;
        layer.Name = "Interact";
        layer.BlendMode = Animation::LayerBlendMode::Override;
        layer.Weight = 0.0f;
        layer.Mask = Animation::BoneMask::FromBoneNames(*skeleton, {
            "Spine", "Chest", "Head",
            "LeftUpperArm", "LeftForearm", "RightUpperArm", "RightForearm"
        }, 1.0f);
        if (layers->AddLayer(std::move(layer)))
        {
            m_layerStack = std::move(layers);
        }
    }
}

void CharacterAnimationRig::BuildBaseTransitions()
{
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

void CharacterAnimationRig::BuildExtendedTransitions()
{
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
    const TransitionCondition hitOn = Condition(kHitParam, ParameterConditionOp::Greater, 0.5f);
    const TransitionCondition hitOff = Condition(kHitParam, ParameterConditionOp::LessEqual, 0.5f);
    const TransitionCondition swimming = Condition(kSwimmingParam, ParameterConditionOp::Greater, 0.5f);
    const TransitionCondition notSwimming = Condition(kSwimmingParam, ParameterConditionOp::LessEqual, 0.5f);
    const TransitionCondition stopOn = Condition(kStopParam, ParameterConditionOp::Greater, 0.5f);
    const TransitionCondition stopOff = Condition(kStopParam, ParameterConditionOp::LessEqual, 0.5f);
    const TransitionCondition turnLeftOn = Condition(
        kTurnRateParam, ParameterConditionOp::Less, -kTurnRateThreshold);
    const TransitionCondition turnRightOn = Condition(
        kTurnRateParam, ParameterConditionOp::Greater, kTurnRateThreshold);
    const TransitionCondition turnLeftOff = Condition(
        kTurnRateParam, ParameterConditionOp::Greater, -kTurnExitThreshold);
    const TransitionCondition turnRightOff = Condition(
        kTurnRateParam, ParameterConditionOp::Less, kTurnExitThreshold);

    // Reactive Hit interrupts every other state with a very short blend.
    for (uint32_t from = 0u; from < static_cast<uint32_t>(State::Count); ++from)
    {
        if (from != static_cast<uint32_t>(State::Hit))
        {
            AddTransition(static_cast<State>(from), State::Hit, 0.06f, 220u, { hitOn });
        }
    }
    // Swimming overrides grounded locomotion and airborne states (not Hit).
    for (uint32_t from = 0u; from < static_cast<uint32_t>(State::Count); ++from)
    {
        if (from != static_cast<uint32_t>(State::Swim) &&
            from != static_cast<uint32_t>(State::Hit))
        {
            AddTransition(static_cast<State>(from), State::Swim, 0.22f, 200u, { swimming });
        }
    }
    // Extended states can also transition to airborne locomotion.
    for (State from : { State::TurnLeft, State::TurnRight, State::Stop })
    {
        AddTransition(from, State::Jump, 0.10f, 150u, { airborne, rising });
        AddTransition(from, State::Fall, 0.14f, 145u, { airborne, notRising });
    }

    // Hard stop after a sudden deceleration to idle.
    for (State from : { State::Idle, State::Walk, State::Run, State::Land,
                        State::TurnLeft, State::TurnRight })
    {
        AddTransition(from, State::Stop, 0.12f, 115u, { stopOn, grounded });
    }
    AddTransition(State::Stop, State::Idle, 0.16f, 112u,
        { stopOff, locomotionLessWalk, grounded });
    AddTransition(State::Stop, State::Walk, 0.14f, 111u,
        { locomotionAtLeastWalk, locomotionLessRun, grounded });
    AddTransition(State::Stop, State::Run, 0.14f, 110u,
        { locomotionAtLeastRun, grounded });

    // In-place turns while standing.
    AddTransition(State::Idle, State::TurnLeft, 0.12f, 105u,
        { turnLeftOn, grounded });
    AddTransition(State::Idle, State::TurnRight, 0.12f, 105u,
        { turnRightOn, grounded });
    AddTransition(State::TurnLeft, State::Idle, 0.14f, 104u,
        { turnLeftOff, locomotionLessWalk, grounded });
    AddTransition(State::TurnRight, State::Idle, 0.14f, 104u,
        { turnRightOff, locomotionLessWalk, grounded });
    AddTransition(State::TurnLeft, State::Walk, 0.12f, 103u,
        { locomotionAtLeastWalk, locomotionLessRun, grounded });
    AddTransition(State::TurnRight, State::Walk, 0.12f, 103u,
        { locomotionAtLeastWalk, locomotionLessRun, grounded });
    AddTransition(State::TurnLeft, State::Run, 0.12f, 102u,
        { locomotionAtLeastRun, grounded });
    AddTransition(State::TurnRight, State::Run, 0.12f, 102u,
        { locomotionAtLeastRun, grounded });

    // Recovery from reactive/ambient states once their condition clears.
    AddTransition(State::Hit, State::Idle, 0.18f, 82u,
        { hitOff, locomotionLessWalk, grounded });
    AddTransition(State::Hit, State::Walk, 0.18f, 81u,
        { hitOff, locomotionAtLeastWalk, locomotionLessRun, grounded });
    AddTransition(State::Hit, State::Run, 0.18f, 80u,
        { hitOff, locomotionAtLeastRun, grounded });
    AddTransition(State::Swim, State::Idle, 0.20f, 78u,
        { notSwimming, locomotionLessWalk, grounded });
    AddTransition(State::Swim, State::Walk, 0.20f, 77u,
        { notSwimming, locomotionAtLeastWalk, locomotionLessRun, grounded });
    AddTransition(State::Swim, State::Run, 0.20f, 76u,
        { notSwimming, locomotionAtLeastRun, grounded });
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
    if (!m_stateMachine) return;

    const float previousLocomotion = m_locomotionLevel;
    m_planarSpeed = std::sqrt(
        snapshot.Velocity.X * snapshot.Velocity.X +
        snapshot.Velocity.Z * snapshot.Velocity.Z);
    m_locomotionLevel = m_planarSpeed < kIdleToWalkSpeed
        ? 0.0f
        : (m_planarSpeed < kWalkToRunSpeed ? 1.0f : 2.0f);

    // Signed yaw rate with shortest-arc wrap; drives in-place turn states.
    m_turnRate = 0.0f;
    if (deltaTime > 1.0e-5f)
    {
        if (m_hasYaw)
        {
            constexpr float kPi = 3.14159265358979323846f;
            float delta = snapshot.Yaw - m_lastYaw;
            while (delta > kPi) delta -= 2.0f * kPi;
            while (delta < -kPi) delta += 2.0f * kPi;
            m_turnRate = delta / deltaTime;
        }
        m_lastYaw = snapshot.Yaw;
        m_hasYaw = true;
    }

    if (deltaTime > 0.0f)
    {
        m_interactRemaining = std::max(0.0f, m_interactRemaining - deltaTime);
        m_hitRemaining = std::max(0.0f, m_hitRemaining - deltaTime);
        m_stopRemaining = std::max(0.0f, m_stopRemaining - deltaTime);
    }
    const bool swimming = snapshot.Swimming ||
        snapshot.State == Gameplay::MovementState::Swim;
    if (!m_extended)
    {
        m_stopRemaining = 0.0f;
        m_hitRemaining = 0.0f;
        m_interactRemaining = 0.0f;
    }
    else if (snapshot.Grounded && previousLocomotion > 0.5f &&
        m_locomotionLevel < 0.5f && !swimming)
    {
        // Sudden deceleration on ground plays a short braking step.
        m_stopRemaining = kStopDuration;
    }
    else if (snapshot.Grounded && (m_locomotionLevel > 0.5f || swimming))
    {
        m_stopRemaining = 0.0f;
    }

    m_stateMachine->SetParameter(kSpeedParam, m_planarSpeed);
    m_stateMachine->SetParameter(kGroundedParam, snapshot.Grounded ? 1.0f : 0.0f);
    m_stateMachine->SetParameter(kVerticalVelocityParam, snapshot.Velocity.Y);
    m_stateMachine->SetParameter(kLocomotionParam, m_locomotionLevel);
    m_stateMachine->SetParameter(kTurnRateParam, m_turnRate);
    m_stateMachine->SetParameter(kSwimmingParam, swimming ? 1.0f : 0.0f);
    m_stateMachine->SetParameter(kStopParam, m_stopRemaining > 0.0f ? 1.0f : 0.0f);
    m_stateMachine->SetParameter(kHitParam, m_hitRemaining > 0.0f ? 1.0f : 0.0f);

    // Scale clip playback rate with actual ground speed so footsteps stay
    // locked to displacement instead of sliding across the terrain.
    const float walkRate = std::clamp(
        m_planarSpeed / kWalkNominalSpeed, 0.75f, 1.50f);
    const float runRate = std::clamp(
        m_planarSpeed / kRunNominalSpeed, 0.85f, 1.50f);
    (void)m_stateMachine->SetStateSpeed(static_cast<uint32_t>(State::Walk), walkRate);
    (void)m_stateMachine->SetStateSpeed(static_cast<uint32_t>(State::Run), runRate);
    if (m_extended)
    {
        const float swimRate = std::clamp(
            m_planarSpeed / kSwimNominalSpeed, 0.75f, 1.40f);
        (void)m_stateMachine->SetStateSpeed(static_cast<uint32_t>(State::Swim), swimRate);
    }

    // Upper-body interaction overlay: fade in on trigger, fade out over the
    // tail of the action while lower-body locomotion continues uninterrupted.
    m_interactLayerWeight = 0.0f;
    if (m_layerStack && m_skeleton && m_interactClip)
    {
        if (m_interactRemaining > 0.0f)
        {
            const float t = kInteractDuration - m_interactRemaining;
            Animation::AnimationPose upperPose;
            if (m_interactClip->Sample(t, *m_skeleton, upperPose.Bones))
            {
                (void)m_layerStack->SetLayerPose("Interact", std::move(upperPose));
            }
            const float fadeIn = SmoothRamp(t / kInteractFadeIn);
            const float fadeOut = SmoothRamp(m_interactRemaining / kInteractFadeOut);
            m_interactLayerWeight = std::clamp(std::min(fadeIn, fadeOut), 0.0f, 1.0f);
        }
        (void)m_layerStack->SetLayerWeight("Interact", m_interactLayerWeight);
    }
}

void CharacterAnimationRig::TriggerInteract() noexcept
{
    if (m_extended) m_interactRemaining = kInteractDuration;
}

void CharacterAnimationRig::TriggerHit() noexcept
{
    if (m_extended)
    {
        m_hitRemaining = kHitDuration;
        m_interactRemaining = 0.0f;
    }
}

bool CharacterAnimationRig::Tick(float deltaTime, const Animation::Skeleton& skeleton,
    Animation::AnimationPose& outPose)
{
    if (!m_stateMachine || !m_stateMachine->Tick(deltaTime, skeleton, outPose))
    {
        return false;
    }
    if (m_layerStack && m_interactLayerWeight > 0.0f)
    {
        Animation::AnimationPose composed;
        if (m_layerStack->Composite(outPose, skeleton, composed))
        {
            outPose = std::move(composed);
        }
    }
    return true;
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
