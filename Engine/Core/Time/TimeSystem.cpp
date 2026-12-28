#include "Core/Time/TimeSystem.h"

#include <algorithm>
#include <cmath>

namespace Aether::Time
{

void TimeSystem::Update()
{
    const auto now = std::chrono::steady_clock::now();
    if (!m_initialized)
    {
        m_initialized = true;
        m_lastTime = now;
        return;
    }
    const float elapsed = std::chrono::duration<float>(now - m_lastTime).count();
    m_lastTime = now;
    ApplyDelta(m_fixedDelta > 0.0f ? m_fixedDelta : elapsed);
}

void TimeSystem::AdvanceManual(float unscaledSeconds)
{
    ApplyDelta(std::max(0.0f, unscaledSeconds));
}

void TimeSystem::ApplyDelta(float unscaledSeconds)
{
    m_snapshot.UnscaledDeltaSeconds = unscaledSeconds;
    m_snapshot.DeltaSeconds = std::max(0.0f, unscaledSeconds * m_timeScale);
    m_snapshot.ElapsedSeconds += m_snapshot.DeltaSeconds;
    ++m_snapshot.FrameCount;
    m_snapshot.Fps = m_snapshot.UnscaledDeltaSeconds > 0.0f
        ? 1.0f / m_snapshot.UnscaledDeltaSeconds
        : 0.0f;
}

void TimeSystem::Reset()
{
    m_initialized = false;
    m_lastTime = {};
    m_snapshot = TimeSnapshot{};
}

} // namespace Aether::Time
