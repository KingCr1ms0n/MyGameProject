#pragma once

#include <chrono>
#include <cstdint>

namespace Aether::Time
{

struct TimeSnapshot
{
    float DeltaSeconds = 0.0f;
    float UnscaledDeltaSeconds = 0.0f;
    float ElapsedSeconds = 0.0f;
    float Fps = 0.0f;
    uint64_t FrameCount = 0;
};

// Deterministic, testable engine clock. Supports wall-clock sampling,
// fixed-step mode and manual advancement for unit tests.
class TimeSystem
{
public:
    void Update();
    void AdvanceManual(float unscaledSeconds);

    void SetFixedDelta(float seconds) noexcept { m_fixedDelta = seconds; }
    float GetFixedDelta() const noexcept { return m_fixedDelta; }
    void SetTimeScale(float scale) noexcept { m_timeScale = scale; }
    float GetTimeScale() const noexcept { return m_timeScale; }
    void Reset();

    const TimeSnapshot& GetSnapshot() const noexcept { return m_snapshot; }
    float GetDeltaTime() const noexcept { return m_snapshot.DeltaSeconds; }
    float GetElapsedTime() const noexcept { return m_snapshot.ElapsedSeconds; }
    uint64_t GetFrameCount() const noexcept { return m_snapshot.FrameCount; }

private:
    void ApplyDelta(float unscaledSeconds);

    std::chrono::steady_clock::time_point m_lastTime{};
    bool m_initialized = false;
    float m_fixedDelta = 0.0f;
    float m_timeScale = 1.0f;
    TimeSnapshot m_snapshot{};
};

} // namespace Aether::Time
