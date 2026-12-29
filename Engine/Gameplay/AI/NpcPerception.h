#pragma once

#include <cstdint>

#include "Core/Math/Vector3.h"
#include "Gameplay/AI/BehaviorTreeTypes.h"

namespace Aether::Gameplay
{

struct NpcSoundEvent
{
    Math::Vector3 Position{};
    float Radius = 0.0f;
    double Time = 0.0;
    uint32_t SourceId = 0;
};

struct PerceptionState
{
    bool HasTarget = false;
    bool Visible = false;
    bool Heard = false;
    Math::Vector3 TargetPosition{};
    uint32_t TargetNpcId = 0;
    float Distance = 0.0f;
    double LastSeenTime = 0.0;
};

// OW-018 sight cone, hearing and short-term target memory. Line-of-sight
// occlusion is supplied by the caller via INavigationQuery::HasLineOfSight.
class NpcPerception
{
public:
    void Configure(float sightRange, float sightFovDegrees, float hearingRange) noexcept;
    bool CanSee(const Math::Vector3& position, const Math::Vector3& forward,
        const Math::Vector3& target, bool unobstructed = true) const noexcept;
    bool CanHear(const Math::Vector3& position, const NpcSoundEvent& sound) const noexcept;

    void Observe(bool visible, bool heard, const Math::Vector3& target,
        uint32_t targetId, float distance, double now) noexcept;
    void Update(double now, float memorySeconds = 5.0f) noexcept;
    void Reset() noexcept;

    const PerceptionState& GetState() const noexcept { return m_state; }
    float GetSightRange() const noexcept { return m_sightRange; }
    float GetSightFovDegrees() const noexcept { return m_sightFovDegrees; }
    float GetHearingRange() const noexcept { return m_hearingRange; }

private:
    float m_sightRange = 18.0f;
    float m_sightFovDegrees = 110.0f;
    float m_hearingRange = 8.0f;
    PerceptionState m_state;
};

} // namespace Aether::Gameplay
