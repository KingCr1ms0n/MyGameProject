#pragma once

namespace Aether::Scene
{

// Demo001 contract: authoritative game calendar/clock. Initialized from
// Windows local time only when starting a NEW game; restored from save otherwise.
struct GameTimeComponent
{
    int     Year = 2026;
    int     Month = 12;
    int     Day = 29;
    int     Hour = 10;
    int     Minute = 0;
    int     Second = 0;
    double  GameSeconds = 0.0;
    float   TimeScale = 1.0f;
    bool    Paused = false;
    bool    InitializedFromSave = false;
};

} // namespace Aether::Scene
