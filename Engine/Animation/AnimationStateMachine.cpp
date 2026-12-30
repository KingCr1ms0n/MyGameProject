#include "Animation/AnimationStateMachine.h"

#include <algorithm>
#include <cmath>

namespace Aether::Animation
{

uint32_t AnimationStateMachine::AddState(AnimationState state)
{
    if (!state.Clip || state.Name.empty())
    {
        return kInvalidState;
    }
    const uint32_t id = static_cast<uint32_t>(m_states.size());
    state.Id = id;
    m_states.push_back(std::move(state));
    if (m_currentState == kInvalidState)
    {
        m_currentState = id;
        if (m_onStateEnter)
        {
            m_onStateEnter(id);
        }
    }
    return id;
}

bool AnimationStateMachine::FindState(const std::string& name, uint32_t& outId) const noexcept
{
    for (std::size_t i = 0; i < m_states.size(); ++i)
    {
        if (m_states[i].Name == name)
        {
            outId = static_cast<uint32_t>(i);
            return true;
        }
    }
    return false;
}

bool AnimationStateMachine::AddTransition(StateTransition transition)
{
    if (transition.FromState >= m_states.size() ||
        transition.ToState >= m_states.size() ||
        !m_states[transition.FromState].Clip ||
        !m_states[transition.ToState].Clip)
    {
        return false;
    }
    m_transitions.push_back(std::move(transition));
    return true;
}

bool AnimationStateMachine::SetInitialState(uint32_t stateId) noexcept
{
    if (stateId >= m_states.size() || !m_states[stateId].Clip)
    {
        return false;
    }
    m_currentState = stateId;
    m_previousState = kInvalidState;
    m_stateTime = 0.0f;
    m_realStateTime = 0.0f;
    m_previousStateTime = 0.0f;
    m_fadeDuration = 0.0f;
    m_fadeElapsed = 0.0f;
    m_blendAlpha = 1.0f;
    m_hasFrozenPreviousPose = false;
    return true;
}

bool AnimationStateMachine::SetState(uint32_t stateId, float fadeDuration)
{
    if (stateId >= m_states.size() || !m_states[stateId].Clip)
    {
        return false;
    }
    if (stateId == m_currentState && !IsBlending())
    {
        return true;
    }
    m_hasFrozenPreviousPose = IsBlending();
    if (m_hasFrozenPreviousPose)
    {
        m_frozenPreviousPose = m_lastOutputPose;
    }
    StateTransition transition;
    transition.FromState = m_currentState;
    transition.ToState = stateId;
    transition.FadeDuration = fadeDuration;
    PerformTransition(transition);
    return true;
}

bool AnimationStateMachine::SetStateSpeed(uint32_t stateId, float speed) noexcept
{
    if (stateId >= m_states.size() || !m_states[stateId].Clip ||
        !std::isfinite(speed) || speed < 0.0f)
    {
        return false;
    }
    m_states[stateId].Speed = speed;
    return true;
}

bool AnimationStateMachine::SetStateLoop(uint32_t stateId, bool loop) noexcept
{
    if (stateId >= m_states.size() || !m_states[stateId].Clip)
    {
        return false;
    }
    m_states[stateId].Loop = loop;
    return true;
}

void AnimationStateMachine::Reset(bool clearParameters)
{
    if (clearParameters)
    {
        m_parameters.Clear();
    }
    m_firedTransitions = 0;
    m_hasFrozenPreviousPose = false;
    m_lastOutputPose = AnimationPose{};
    m_frozenPreviousPose = AnimationPose{};
    if (!m_states.empty())
    {
        SetInitialState(0);
    }
    else
    {
        m_currentState = kInvalidState;
    }
}

bool AnimationStateMachine::SampleState(
    uint32_t stateId, float time, const Skeleton& skeleton,
    AnimationPose& outPose) const noexcept
{
    if (stateId >= m_states.size() || !m_states[stateId].Clip)
    {
        return false;
    }
    return m_states[stateId].Clip->Sample(time, skeleton, outPose.Bones);
}

void AnimationStateMachine::PerformTransition(const StateTransition& transition)
{
    if (m_currentState == kInvalidState)
    {
        m_currentState = transition.ToState;
        m_stateTime = 0.0f;
        m_realStateTime = 0.0f;
        m_fadeDuration = 0.0f;
        m_blendAlpha = 1.0f;
        if (m_onStateEnter)
        {
            m_onStateEnter(m_currentState);
        }
        return;
    }

    m_previousState = m_currentState;
    m_previousStateTime = m_stateTime;
    m_currentState = transition.ToState;
    m_stateTime = 0.0f;
    m_realStateTime = 0.0f;
    m_fadeDuration = std::max(0.0f, transition.FadeDuration);
    m_fadeElapsed = 0.0f;
    m_blendAlpha = m_fadeDuration > 0.0f ? 0.0f : 1.0f;
    ++m_firedTransitions;

    if (m_onStateExit)
    {
        m_onStateExit(m_previousState);
    }
    if (m_onStateEnter)
    {
        m_onStateEnter(m_currentState);
    }
}

bool AnimationStateMachine::Tick(
    float deltaTime, const Skeleton& skeleton, AnimationPose& outPose,
    std::vector<Math::Matrix4x4>* outSkinningMatrices)
{
    if (m_currentState >= m_states.size() ||
        !m_states[m_currentState].Clip ||
        skeleton.GetBoneCount() == 0)
    {
        return false;
    }

    const float realStep = std::max(0.0f, deltaTime);
    const float step = realStep * m_states[m_currentState].Speed;
    const float elapsedInState = m_realStateTime + realStep;

    // Evaluate transitions by priority (stable order on ties) against the
    // elapsed time in the current state.
    const StateTransition* best = nullptr;
    for (const StateTransition& candidate : m_transitions)
    {
        if (candidate.FromState != m_currentState ||
            (candidate.HasExitTime && elapsedInState < candidate.ExitTime))
        {
            continue;
        }
        bool conditionsMet = true;
        for (const TransitionCondition& condition : candidate.Conditions)
        {
            if (!condition.Evaluate(m_parameters))
            {
                conditionsMet = false;
                break;
            }
        }
        if (!conditionsMet)
        {
            continue;
        }
        if (!best || candidate.Priority > best->Priority)
        {
            best = &candidate;
        }
    }
    if (best)
    {
        // Preserve the visible blended pose when a transition interrupts a fade.
        m_hasFrozenPreviousPose = IsBlending();
        if (m_hasFrozenPreviousPose)
        {
            m_frozenPreviousPose = m_lastOutputPose;
        }
        PerformTransition(*best);
    }

    const AnimationState& state = m_states[m_currentState];
    const float duration = state.Clip->GetDuration();
    m_stateTime += step;
    m_realStateTime += realStep;
    if (state.Loop && duration > 0.0f)
    {
        m_stateTime = std::fmod(m_stateTime, duration);
    }
    else if (duration > 0.0f)
    {
        m_stateTime = std::min(m_stateTime, duration);
    }

    AnimationPose targetPose;
    if (!SampleState(m_currentState, m_stateTime, skeleton, targetPose))
    {
        return false;
    }

    if (m_fadeDuration > 0.0f)
    {
        m_fadeElapsed += std::max(0.0f, deltaTime);
        m_blendAlpha = std::clamp(m_fadeElapsed / m_fadeDuration, 0.0f, 1.0f);
    }
    if (m_fadeDuration > 0.0f && m_blendAlpha < 1.0f)
    {
        AnimationPose sourcePose;
        bool hasSource = m_hasFrozenPreviousPose;
        if (hasSource)
        {
            sourcePose = m_frozenPreviousPose;
        }
        else if (m_previousState != kInvalidState)
        {
            hasSource = SampleState(m_previousState, m_previousStateTime, skeleton, sourcePose);
        }
        if (hasSource)
        {
            (void)BlendPoses(sourcePose, targetPose, m_blendAlpha, outPose);
        }
        else
        {
            outPose = targetPose;
        }
        if (m_blendAlpha >= 1.0f)
        {
            m_fadeDuration = 0.0f;
            m_previousState = kInvalidState;
            m_hasFrozenPreviousPose = false;
        }
    }
    else
    {
        outPose = targetPose;
    }

    m_lastOutputPose = outPose;
    if (outSkinningMatrices)
    {
        return skeleton.ComputeSkinningMatrices(outPose.Bones, *outSkinningMatrices);
    }
    return true;
}

} // namespace Aether::Animation
