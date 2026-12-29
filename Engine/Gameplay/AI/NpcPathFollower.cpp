#include "Gameplay/AI/NpcPathFollower.h"

#include <algorithm>
#include <cmath>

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

} // namespace

NpcPathFollower::NpcPathFollower(const INavigationQuery* navigation) noexcept
    : m_navigation(navigation)
{
}

void NpcPathFollower::SetRepathInterval(float seconds) noexcept
{
    m_repathInterval = std::max(0.0f, seconds);
}

void NpcPathFollower::SetGoal(const Math::Vector3& goal) noexcept
{
    m_goal = goal;
    m_hasGoal = true;
}

bool NpcPathFollower::RequestPath(const Math::Vector3& from,
    const Math::Vector3& to, double now)
{
    m_goal = to;
    m_hasGoal = true;
    m_lastRepathTime = now;
    ++m_repathCount;
    if (!m_navigation)
    {
        m_path = NavPathResult{};
        return false;
    }
    m_path = m_navigation->FindPath(from, to);
    m_waypointIndex = 0;
    if (!HasPath())
    {
        return false;
    }
    constexpr float firstTolerance = 0.35f;
    while (m_waypointIndex + 1 < m_path.Points.size() &&
        HorizontalDistance(from, m_path.Points[m_waypointIndex].Position) <= firstTolerance)
    {
        ++m_waypointIndex;
    }
    return true;
}

void NpcPathFollower::Clear() noexcept
{
    m_path = NavPathResult{};
    m_hasGoal = false;
    m_waypointIndex = 0;
    m_lastRepathTime = -1e9;
}

bool NpcPathFollower::NeedsRepath(const Math::Vector3& position,
    const Math::Vector3& goal, double now) const noexcept
{
    if (!m_hasGoal) return false;
    if (HorizontalDistance(m_goal, goal) > 0.5f) return true;
    if (!HasPath()) return now - m_lastRepathTime >= 0.25;
    if (ReachedGoal(position, 0.6f)) return false;
    return now - m_lastRepathTime >= static_cast<double>(m_repathInterval);
}

bool NpcPathFollower::ReachedGoal(const Math::Vector3& position,
    float arriveRadius) const noexcept
{
    if (!m_hasGoal) return false;
    return HorizontalDistance(position, m_goal) <= std::max(0.1f, arriveRadius);
}

bool NpcPathFollower::Update(const Math::Vector3& position, float arriveRadius,
    double now, Math::Vector3& outDirection, float& outDistanceToGoal)
{
    outDirection = Math::Vector3{};
    outDistanceToGoal = 0.0f;
    if (!m_hasGoal)
    {
        return false;
    }
    const float radius = std::max(0.15f, arriveRadius);
    outDistanceToGoal = HorizontalDistance(position, m_goal);
    if (outDistanceToGoal <= radius)
    {
        return true;
    }

    if (!HasPath() && m_autoRepath && now - m_lastRepathTime >= 0.25)
    {
        RequestPath(position, m_goal, now);
    }

    Math::Vector3 target = m_goal;
    if (HasPath())
    {
        const float waypointTolerance = std::max(0.35f, radius * 0.75f);
        while (m_waypointIndex < m_path.Points.size() &&
            HorizontalDistance(position, m_path.Points[m_waypointIndex].Position) <= waypointTolerance)
        {
            ++m_waypointIndex;
        }
        if (m_waypointIndex < m_path.Points.size())
        {
            target = m_path.Points[m_waypointIndex].Position;
        }
    }

    const float dx = target.X - position.X;
    const float dz = target.Z - position.Z;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len > 1e-5f)
    {
        outDirection = { dx / len, 0.0f, dz / len };
    }
    return false;
}

} // namespace Aether::Gameplay
