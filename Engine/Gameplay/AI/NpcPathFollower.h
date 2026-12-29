#pragma once

#include <cstddef>
#include <cstdint>

#include "Core/Math/Vector3.h"
#include "Gameplay/Navigation/NavigationTypes.h"

namespace Aether::Gameplay
{

// OW-018 path following built on the frozen OW-017 INavigationQuery contract.
// Owns one funnel-smoothed path per NPC, advances waypoints, and decides when
// a throttle-limited repath is needed.
class NpcPathFollower
{
public:
    explicit NpcPathFollower(const INavigationQuery* navigation = nullptr) noexcept;

    void SetNavigation(const INavigationQuery* navigation) noexcept { m_navigation = navigation; }
    const INavigationQuery* GetNavigation() const noexcept { return m_navigation; }
    void SetRepathInterval(float seconds) noexcept;
    float GetRepathInterval() const noexcept { return m_repathInterval; }
    void SetAutoRepath(bool enabled) noexcept { m_autoRepath = enabled; }
    void SetGoal(const Math::Vector3& goal) noexcept;

    bool RequestPath(const Math::Vector3& from, const Math::Vector3& to, double now);
    void Clear() noexcept;

    // Returns true when the final goal has been reached. Always writes a
    // normalized horizontal desired direction (zero when parked/at goal).
    bool Update(const Math::Vector3& position, float arriveRadius, double now,
        Math::Vector3& outDirection, float& outDistanceToGoal);

    bool HasPath() const noexcept { return m_path.Success && !m_path.Points.empty(); }
    bool NeedsRepath(const Math::Vector3& position, const Math::Vector3& goal,
        double now) const noexcept;
    bool ReachedGoal(const Math::Vector3& position, float arriveRadius) const noexcept;
    const NavPathResult& GetPath() const noexcept { return m_path; }
    std::size_t GetWaypointIndex() const noexcept { return m_waypointIndex; }
    uint32_t GetRepathCount() const noexcept { return m_repathCount; }
    const Math::Vector3& GetGoal() const noexcept { return m_goal; }
    bool HasGoal() const noexcept { return m_hasGoal; }

private:
    const INavigationQuery* m_navigation = nullptr;
    NavPathResult m_path;
    Math::Vector3 m_goal{};
    bool m_hasGoal = false;
    bool m_autoRepath = true;
    float m_repathInterval = 0.75f;
    double m_lastRepathTime = -1e9;
    std::size_t m_waypointIndex = 0;
    uint32_t m_repathCount = 0;
};

} // namespace Aether::Gameplay
