#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Animation/AnimationClip.h"
#include "Animation/AnimationStateMachine.h"
#include "Gameplay/Character/CharacterTypes.h"

namespace Aether::Demo001
{

// M8-02: parameter-driven locomotion animation rig for the Demo001 character.
// Consumes the four Idle / Walk / Run / Jump clips from Character.gltf and
// drives a six-state finite-state machine (Idle, Walk, Run, Jump, Fall, Land)
// with cross-faded transitions and speed-matched playback cadence.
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
        Count = 6
    };

    static constexpr const char* kSpeedParam = "Speed";
    static constexpr const char* kGroundedParam = "Grounded";
    static constexpr const char* kVerticalVelocityParam = "VerticalVelocity";
    static constexpr const char* kLocomotionParam = "Locomotion";

    static constexpr float kIdleToWalkSpeed = 0.35f;
    static constexpr float kWalkToRunSpeed = 4.2f;
    static constexpr float kWalkNominalSpeed = 2.6f;
    static constexpr float kRunNominalSpeed = 5.4f;

    // clips must contain Idle, Walk, Run, Jump in that order.
    explicit CharacterAnimationRig(
        std::vector<std::shared_ptr<const Animation::AnimationClip>> clips);

    bool IsValid() const noexcept { return m_stateMachine != nullptr; }
    std::shared_ptr<Animation::AnimationStateMachine> GetStateMachine() const noexcept
    {
        return m_stateMachine;
    }

    // Updates parameters and per-state cadence from the character snapshot.
    // AnimationSystem::Tick() evaluates the resulting pose via StateMachine::Tick.
    void Update(float deltaTime, const Gameplay::CharacterSnapshot& snapshot);

    // Convenience for deterministic unit tests without a full renderer.
    bool Tick(float deltaTime, const Animation::Skeleton& skeleton,
        Animation::AnimationPose& outPose);

    LocomotionState GetState() const noexcept;
    const char* GetStateName() const noexcept;
    float GetPlaybackRate() const noexcept;
    float GetLocomotionLevel() const noexcept { return m_locomotionLevel; }
    float GetPlanarSpeed() const noexcept { return m_planarSpeed; }

private:
    void AddTransition(LocomotionState from, LocomotionState to, float fadeDuration,
        uint32_t priority, std::vector<Animation::TransitionCondition> conditions,
        float exitTime = 0.0f);
    static Animation::TransitionCondition Condition(const std::string& name,
        Animation::ParameterConditionOp op, float threshold);

    std::shared_ptr<Animation::AnimationStateMachine> m_stateMachine;
    float m_locomotionLevel = 0.0f;
    float m_planarSpeed = 0.0f;
};

} // namespace Aether::Demo001
