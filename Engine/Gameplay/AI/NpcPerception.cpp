#include "Gameplay/AI/NpcPerception.h"

#include <algorithm>
#include <cmath>

namespace Aether::Gameplay
{

namespace
{

constexpr float kHalfPi = 1.57079632679f;

} // namespace

void NpcPerception::Configure(float sightRange, float sightFovDegrees, float hearingRange) noexcept
{
    m_sightRange = std::max(0.0f, sightRange);
    m_sightFovDegrees = std::clamp(sightFovDegrees, 0.0f, 360.0f);
    m_hearingRange = std::max(0.0f, hearingRange);
}

bool NpcPerception::CanSee(const Math::Vector3& position, const Math::Vector3& forward,
    const Math::Vector3& target, bool unobstructed) const noexcept
{
    if (m_sightRange <= 0.0f || !unobstructed) return false;
    const float dx = target.X - position.X;
    const float dy = target.Y - position.Y;
    const float dz = target.Z - position.Z;
    const float distSq = dx * dx + dy * dy + dz * dz;
    if (distSq > m_sightRange * m_sightRange) return false;
    if (m_sightFovDegrees >= 359.9f || distSq < 1e-6f) return true;

    const float forwardLenSq = forward.X * forward.X + forward.Z * forward.Z;
    if (forwardLenSq < 1e-6f) return true;

    const float fwdLen = std::sqrt(forwardLenSq);
    const float horizLen = std::sqrt(dx * dx + dz * dz);
    if (horizLen < 1e-6f) return true;
    const float dot = std::clamp(
        (forward.X * dx + forward.Z * dz) / (fwdLen * horizLen), -1.0f, 1.0f);
    const float halfAngleRad = m_sightFovDegrees * 0.5f * 3.14159265359f / 180.0f;
    return std::acos(dot) <= std::min(halfAngleRad, kHalfPi);
}

bool NpcPerception::CanHear(const Math::Vector3& position,
    const NpcSoundEvent& sound) const noexcept
{
    if (m_hearingRange <= 0.0f || sound.Radius <= 0.0f) return false;
    const float effectiveRange = std::min(m_hearingRange, sound.Radius);
    const float dx = position.X - sound.Position.X;
    const float dz = position.Z - sound.Position.Z;
    return dx * dx + dz * dz <= effectiveRange * effectiveRange;
}

void NpcPerception::Observe(bool visible, bool heard, const Math::Vector3& target,
    uint32_t targetId, float distance, double now) noexcept
{
    m_state.Visible = visible;
    m_state.Heard = heard;
    if (visible || heard)
    {
        m_state.HasTarget = true;
        m_state.TargetPosition = target;
        m_state.TargetNpcId = targetId;
        m_state.Distance = distance;
        m_state.LastSeenTime = now;
    }
}

void NpcPerception::Update(double now, float memorySeconds) noexcept
{
    if (m_state.HasTarget &&
        now - m_state.LastSeenTime > static_cast<double>(std::max(0.0f, memorySeconds)))
    {
        m_state.HasTarget = false;
        m_state.Visible = false;
        m_state.Heard = false;
        m_state.TargetNpcId = 0;
    }
}

void NpcPerception::Reset() noexcept
{
    m_state = PerceptionState{};
}

} // namespace Aether::Gameplay
