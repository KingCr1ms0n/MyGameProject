#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Animation/AnimationController.h"
#include "Animation/AnimationParameters.h"
#include "Animation/Skeleton.h"

namespace Aether::Animation
{

struct AnimationState
{
    uint32_t Id = 0;
    std::string Name;
    std::shared_ptr<const AnimationClip> Clip;
    float Speed = 1.0f;
    bool Loop = true;
};

struct StateTransition
{
    uint32_t FromState = 0;
    uint32_t ToState = 0;
    // All conditions must be satisfied (logical AND). Empty means immediate.
    std::vector<TransitionCondition> Conditions;
    float FadeDuration = 0.0f;
    bool HasExitTime = false;
    // Minimum time spent in FromState (seconds) before the transition fires.
    float ExitTime = 0.0f;
    // Higher priority wins; ties resolve in insertion order.
    uint32_t Priority = 0;
};

// Parameter-driven finite-state machine with cross-faded transitions.
// Evaluates a single clip per state; combine with BlendTree / AnimationLayer
// for hierarchical motion.
class AnimationStateMachine
{
public:
    static constexpr uint32_t kInvalidState = 0xFFFFFFFFu;

    using StateCallback = std::function<void(uint32_t)>;

    uint32_t AddState(AnimationState state);
    bool FindState(const std::string& name, uint32_t& outId) const noexcept;
    bool AddTransition(StateTransition transition);
    void ClearTransitions() noexcept { m_transitions.clear(); }

    bool SetInitialState(uint32_t stateId) noexcept;
    bool SetState(uint32_t stateId, float fadeDuration = 0.0f);
    void Reset(bool clearParameters = true);

    // Runtime playback tuning (e.g. locomotion speed-matched cadence).
    bool SetStateSpeed(uint32_t stateId, float speed) noexcept;
    bool SetStateLoop(uint32_t stateId, bool loop) noexcept;

    bool SetParameter(const std::string& name, float value) { return m_parameters.Set(name, value); }
    float GetParameter(const std::string& name, float fallback = 0.0f) const noexcept
    {
        return m_parameters.Get(name, fallback);
    }
    void SetParameters(const AnimationParameters& parameters) { m_parameters = parameters; }
    const AnimationParameters& GetParameters() const noexcept { return m_parameters; }

    void SetOnStateEnter(StateCallback callback) { m_onStateEnter = std::move(callback); }
    void SetOnStateExit(StateCallback callback) { m_onStateExit = std::move(callback); }

    // Advances time, evaluates parameter/exit-time transitions, and samples
    // the blended state pose. Optionally computes skinning matrices.
    bool Tick(
        float deltaTime, const Skeleton& skeleton, AnimationPose& outPose,
        std::vector<Math::Matrix4x4>* outSkinningMatrices = nullptr);

    uint32_t GetStateCount() const noexcept { return static_cast<uint32_t>(m_states.size()); }
    uint32_t GetTransitionCount() const noexcept { return static_cast<uint32_t>(m_transitions.size()); }
    uint32_t GetFiredTransitionCount() const noexcept { return m_firedTransitions; }
    uint32_t GetCurrentStateId() const noexcept { return m_currentState; }
    uint32_t GetPreviousStateId() const noexcept { return m_previousState; }
    float GetStateTime() const noexcept { return m_stateTime; }
    float GetBlendAlpha() const noexcept { return m_blendAlpha; }
    bool IsBlending() const noexcept { return m_fadeDuration > 0.0f && m_blendAlpha < 1.0f; }
    bool HasState(uint32_t stateId) const noexcept
    {
        return stateId < m_states.size() && m_states[stateId].Clip != nullptr;
    }
    const AnimationState* GetState(uint32_t stateId) const noexcept
    {
        return stateId < m_states.size() ? &m_states[stateId] : nullptr;
    }

private:
    bool SampleState(uint32_t stateId, float time, const Skeleton& skeleton,
        AnimationPose& outPose) const noexcept;
    void PerformTransition(const StateTransition& transition);

    std::vector<AnimationState> m_states;
    std::vector<StateTransition> m_transitions;
    AnimationParameters m_parameters;

    uint32_t m_currentState = kInvalidState;
    uint32_t m_previousState = kInvalidState;
    float m_stateTime = 0.0f;
    float m_realStateTime = 0.0f; // Wall-clock seconds in state (ExitTime basis)
    float m_previousStateTime = 0.0f;
    float m_fadeDuration = 0.0f;
    float m_fadeElapsed = 0.0f;
    float m_blendAlpha = 1.0f;
    uint32_t m_firedTransitions = 0;

    // Snapshot of the in-progress crossfade when a second transition fires.
    AnimationPose m_lastOutputPose;
    AnimationPose m_frozenPreviousPose;
    bool m_hasFrozenPreviousPose = false;

    StateCallback m_onStateEnter;
    StateCallback m_onStateExit;
};

} // namespace Aether::Animation
