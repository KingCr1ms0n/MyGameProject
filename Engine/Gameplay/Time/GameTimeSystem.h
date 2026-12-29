#pragma once

#include "Core/Math/Vector4.h"
#include "Scene/Component/GameTimeComponent.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace Aether::Gameplay
{

// Mirrors the Win32 SYSTEMTIME calendar fields used to seed a new game.
struct SystemLocalTime
{
    int Year = 2026;
    int Month = 12;
    int Day = 29;
    int Hour = 10;
    int Minute = 0;
    int Second = 0;
};

// Authoritative game calendar/clock; the ECS GameTimeComponent is the only
// source of truth. Demo001 calls InitializeNewGame only when no save exists,
// and RestoreFromSave otherwise (never both in the same process lifetime).
class GameTimeSystem
{
public:
    // Reads Win32 GetLocalTime(&SYSTEMTIME) once for a brand-new game.
    static SystemLocalTime ReadWindowsLocalTime();

    // Seeds a new game from system local time. InitializedFromSave = false.
    void InitializeNewGame(Scene::World& world, Scene::EntityId owner,
                           const SystemLocalTime& localTime);

    // Restores the calendar from a save. InitializedFromSave = true forbids any
    // subsequent overwrite by system local time; existing TimeScale/Paused are
    // preserved so SaveGameSystem::ApplyToWorld can restore them first.
    void RestoreFromSave(Scene::World& world, Scene::EntityId owner,
                         const SystemLocalTime& savedTime);

    // Advances the calendar by deltaTime * TimeScale unless paused or non-positive.
    void Update(Scene::World& world, Scene::EntityId owner, float deltaTime) const;

    void SetTimeScale(Scene::World& world, Scene::EntityId owner, float scale) const;
    void SetPaused(Scene::World& world, Scene::EntityId owner, bool paused) const;

    // Direction toward the sun at 40N equinox. 10:00:00 == {0.5000, 0.6634, -0.5567, 0}.
    // The curve is continuous across sunrise, sunset and midnight.
    static Math::Vector4 SunDirectionFromHour(int hour, int minute, int second);

    // Continuous HDR sun radiance: warm white at noon, orange-red at dusk,
    // dark blue at night. 10:00:00 == {2.6, 2.25, 1.85, 0}.
    static Math::Vector4 SunColorFromHour(int hour, int minute, int second);

    // Continuous smooth sky brightness in [0.05, 1.0], peaking at noon.
    static float SkyBrightnessFromHour(int hour, int minute, int second);

    // Seconds since 0000-01-01 00:00:00 (proleptic Gregorian), matching GameSeconds.
    static double SecondsFromCivil(int year, int month, int day,
                                   int hour, int minute, int second);
};

} // namespace Aether::Gameplay
