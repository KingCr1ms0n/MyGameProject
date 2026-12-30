#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Animation/AnimationClip.h"
#include "Animation/AnimationLayer.h"
#include "Animation/AnimationStateMachine.h"
#include "Gameplay/Character/CharacterTypes.h"

namespace Aether::Demo001
{

// M8-02: parameter-driven locomotion + action animation rig for Demo001.
// Base mode consumes Idle / Walk / Run / Jump and drives a six-state machine.
// When the full ten-clip Character.gltf and a Skeleton are supplied, extended
// actions (in-place TurnLeft/TurnRight, hard Stop, Swim, Hit recoil) plus an
// upper-body Interact overlay layer are enabled.
class CharacterAnimationRig
{
public:
    enum class LocomotionState : uint32_t
    {
        Idle = 0,
        Walk = 1,
        Run = 2,
        Jump = 3,
        Fall = 4,
        Land = 5,
        TurnLeft = 6,
        TurnRight = 7,
        Stop = 8,
        Swim = 9,
        Hit = 10,
        Count = 11
    };

    static constexpr const char* kSpeedParam = "Speed";
    static constexpr const char* kGroundedParam = "Grounded";
    static constexpr const char* kVerticalVelocityParam = "VerticalVelocity";
    static constexpr const char* kLocomotionParam = "Locomotion";
    static constexpr const char* kTurnRateParam = "TurnRate";
    static constexpr const char* kSwimmingParam = "Swimming";
    static constexpr const char* kStopParam = "Stop";
    static constexpr const char* kHitParam = "Hit";

    static constexpr float kIdleToWalkSpeed = 0.35f;
    static constexpr float kWalkToRunSpeed = 4.2f;
    static constexpr float kWalkNominalSpeed = 2.6f;
    static constexpr float kRunNominalSpeed = 5.4f;
    static constexpr float kSwimNominalSpeed = 1.8f;
    static constexpr float kTurnRateThreshold = 0.85f;
    static constexpr float kTurnExitThreshold = 0.35f;
    static constexpr float kStopDuration = 0.30f;
    static constexpr float kHitDuration = 0.35f;
    static constexpr float kInteractDuration = 0.55f;
    static constexpr float kInteractFadeIn = 0.12f;
    static constexpr float kInteractFadeOut = 0.15f;

    // clips: Idle, Walk, Run, Jump, [TurnLeft, TurnRight, Stop, Swim, Interact, Hit].
    // skeleton is required for the upper-body Interact layer.
    explicit CharacterAnimationRig(
        std::vector<std::shared_ptr<const Animation::AnimationClip>> clips,
        const Animation::Skeleton* skeleton = nullptr);

    bool IsValid() const noexcept { return m_stateMachine != nullptr; }
    bool HasExtendedActions() const noexcept { return m_extended; }
    std::shared_ptr<Animation::AnimationStateMachine> GetStateMachine() const noexcept
    {
        return m_stateMachine;
    }
    std::shared_ptr<Animation::AnimationLayerStack> GetLayerStack() const noexcept
    {
        return m_layerStack;
    }

    // Updates parameters, timers, cadence and the upper-body overlay weight.
    // AnimationSystem::Tick() evaluates the state machine and layer stack.
    void Update(float deltaTime, const Gameplay::CharacterSnapshot& snapshot);

    // Convenience for deterministic unit tests without a full renderer.
    bool Tick(float deltaTime, const Animation::Skeleton& skeleton,
        Animation::AnimationPose& outPose);

    void TriggerInteract() noexcept;
    void TriggerHit() noexcept;
    bool IsInteracting() const noexcept { return m_interactRemaining > 0.0f; }
    float GetInteractLayerWeight() const noexcept { return m_interactLayerWeight; }
    float GetTurnRate() const noexcept { return m_turnRate; }

    LocomotionState GetState() const noexcept;
    const char* GetStateName() const noexcept;
    float GetPlaybackRate() const noexcept;
    float GetLocomotionLevel() const noexcept { return m_locomotionLevel; }
    float GetPlanarSpeed() const noexcept { return m_planarSpeed; }

private:
    void AddTransition(LocomotionState from, LocomotionState to, float fadeDuration,
        uint32_t priority, std::vector<Animation::TransitionCondition> conditions,
        float exitTime = 0.0f);
    void BuildBaseTransitions();
    void BuildExtendedTransitions();
    static Animation::TransitionCondition Condition(const std::string& name,
        Animation::ParameterConditionOp op, float threshold);

    std::shared_ptr<Animation::AnimationStateMachine> m_stateMachine;
    std::shared_ptr<Animation::AnimationLayerStack> m_layerStack;
    const Animation::Skeleton* m_skeleton = nullptr;
    std::shared_ptr<const Animation::AnimationClip> m_interactClip;

    bool m_extended = false;
    float m_locomotionLevel = 0.0f;
    float m_planarSpeed = 0.0f;
    float m_turnRate = 0.0f;
    float m_lastYaw = 0.0f;
    bool m_hasYaw = false;
    float m_stopRemaining = 0.0f;
    float m_hitRemaining = 0.0f;
    float m_interactRemaining = 0.0f;
    float m_interactLayerWeight = 0.0f;
};

} // namespace Aether::Demo001
