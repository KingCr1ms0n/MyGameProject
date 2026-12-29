#include "Gameplay/Time/GameTimeSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace Aether::Gameplay
{

namespace
{

constexpr double kSecondsPerDay = 86400.0;
constexpr int64_t kDaysYearZeroToUnix = 719528; // 0000-01-01 -> 1970-01-01

// Proleptic Gregorian days since 1970-01-01 (Howard Hinnant's algorithm).
int64_t DaysFromCivil(int year, int month, int day) noexcept
{
    const int64_t y = static_cast<int64_t>(year) - (month <= 2 ? 1 : 0);
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t mp = static_cast<int64_t>(month) + (month > 2 ? -3 : 9);
    const int64_t doy = (153 * mp + 2) / 5 + static_cast<int64_t>(day) - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

// Inverse of DaysFromCivil; takes days since 0000-01-01.
void CivilFromDaysSinceYearZero(int64_t daysSinceYearZero,
                                int& year, int& month, int& day) noexcept
{
    int64_t z = daysSinceYearZero - kDaysYearZeroToUnix + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int64_t d = doy - (153 * mp + 2) / 5 + 1;
    const int64_t m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2 ? 1 : 0);
    year = static_cast<int>(y);
    month = static_cast<int>(m);
    day = static_cast<int>(d);
}

bool IsLeapYear(int year) noexcept
{
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

int DaysInMonth(int year, int month) noexcept
{
    static constexpr int kDays[12] = { 31, 28, 31, 30, 31, 30,
                                       31, 31, 30, 31, 30, 31 };
    if (month < 1 || month > 12) return 31;
    return (month == 2 && IsLeapYear(year)) ? 29 : kDays[month - 1];
}

SystemLocalTime NormalizeLocalTime(const SystemLocalTime& input) noexcept
{
    SystemLocalTime out = input;
    out.Year = std::clamp(out.Year, 0, 9999);
    out.Month = std::clamp(out.Month, 1, 12);
    out.Day = std::clamp(out.Day, 1, DaysInMonth(out.Year, out.Month));
    out.Hour = std::clamp(out.Hour, 0, 23);
    out.Minute = std::clamp(out.Minute, 0, 59);
    out.Second = std::clamp(out.Second, 0, 59);
    return out;
}

double SecondsOfDay(int hour, int minute, int second) noexcept
{
    double seconds = static_cast<double>(hour) * 3600.0 +
                     static_cast<double>(minute) * 60.0 +
                     static_cast<double>(second);
    seconds = std::fmod(seconds, kSecondsPerDay);
    if (seconds < 0.0) seconds += kSecondsPerDay;
    return seconds;
}

float SmoothStep(float edge0, float edge1, float x) noexcept
{
    const float t = Math::Clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct ColorKey
{
    double Hour;
    Math::Vector4 Color;
};

// Continuous 24h HDR solar radiance. Values at 10:00 match the Stage 11
// AtmosphereGoldenScene::LightColor() reference; night is dark blue, dusk orange-red.
constexpr ColorKey kSunColorKeys[] = {
    {  0.0, { 0.04f, 0.06f, 0.13f, 0.0f } },
    {  4.5, { 0.04f, 0.06f, 0.13f, 0.0f } },
    {  5.5, { 0.28f, 0.16f, 0.20f, 0.0f } },
    {  6.0, { 1.10f, 0.48f, 0.26f, 0.0f } },
    {  7.5, { 2.30f, 1.75f, 1.25f, 0.0f } },
    { 10.0, { 2.60f, 2.25f, 1.85f, 0.0f } },
    { 12.0, { 2.75f, 2.55f, 2.25f, 0.0f } },
    { 14.0, { 2.60f, 2.25f, 1.85f, 0.0f } },
    { 16.5, { 2.25f, 1.55f, 1.00f, 0.0f } },
    { 17.5, { 1.45f, 0.62f, 0.30f, 0.0f } },
    { 18.0, { 1.35f, 0.58f, 0.30f, 0.0f } },
    { 19.0, { 0.20f, 0.13f, 0.18f, 0.0f } },
    { 20.0, { 0.04f, 0.06f, 0.13f, 0.0f } },
    { 24.0, { 0.04f, 0.06f, 0.13f, 0.0f } },
};

void SetCalendarFromGameSeconds(Scene::GameTimeComponent& time) noexcept
{
    // GameSeconds is a double epoch count (~6.4e10 for 2026), whose ULP is
    // ~7.6e-6 s. A sub-millisecond tolerance absorbs frame-delta rounding
    // without ever double-ticking a whole calendar second.
    const int64_t totalSeconds =
        static_cast<int64_t>(std::floor(time.GameSeconds + 1.0e-4));
    const int64_t day = totalSeconds / static_cast<int64_t>(kSecondsPerDay);
    const int64_t secondOfDay = totalSeconds % static_cast<int64_t>(kSecondsPerDay);
    CivilFromDaysSinceYearZero(day, time.Year, time.Month, time.Day);
    time.Hour = static_cast<int>(secondOfDay / 3600);
    time.Minute = static_cast<int>((secondOfDay % 3600) / 60);
    time.Second = static_cast<int>(secondOfDay % 60);
}

Scene::GameTimeComponent* EnsureComponent(Scene::World& world, Scene::EntityId owner)
{
    if (!world.IsAlive(owner)) return nullptr;
    Scene::GameTimeComponent* component = world.GetComponent<Scene::GameTimeComponent>(owner);
    return component ? component : &world.AddComponent<Scene::GameTimeComponent>(owner);
}

void WriteCalendar(Scene::GameTimeComponent& time, const SystemLocalTime& raw)
{
    const SystemLocalTime local = NormalizeLocalTime(raw);
    time.Year = local.Year;
    time.Month = local.Month;
    time.Day = local.Day;
    time.Hour = local.Hour;
    time.Minute = local.Minute;
    time.Second = local.Second;
    time.GameSeconds = GameTimeSystem::SecondsFromCivil(
        local.Year, local.Month, local.Day,
        local.Hour, local.Minute, local.Second);
}

} // namespace

SystemLocalTime GameTimeSystem::ReadWindowsLocalTime()
{
    SYSTEMTIME systemTime{};
    GetLocalTime(&systemTime);
    return SystemLocalTime{
        static_cast<int>(systemTime.wYear),
        static_cast<int>(systemTime.wMonth),
        static_cast<int>(systemTime.wDay),
        static_cast<int>(systemTime.wHour),
        static_cast<int>(systemTime.wMinute),
        static_cast<int>(systemTime.wSecond)
    };
}

double GameTimeSystem::SecondsFromCivil(int year, int month, int day,
                                        int hour, int minute, int second)
{
    const SystemLocalTime normalized = NormalizeLocalTime(
        SystemLocalTime{ year, month, day, hour, minute, second });
    const int64_t days = DaysFromCivil(normalized.Year, normalized.Month, normalized.Day) +
                         kDaysYearZeroToUnix;
    return static_cast<double>(days) * kSecondsPerDay +
           static_cast<double>(normalized.Hour) * 3600.0 +
           static_cast<double>(normalized.Minute) * 60.0 +
           static_cast<double>(normalized.Second);
}

void GameTimeSystem::InitializeNewGame(Scene::World& world, Scene::EntityId owner,
                                       const SystemLocalTime& localTime)
{
    Scene::GameTimeComponent* time = EnsureComponent(world, owner);
    if (!time) return;
    WriteCalendar(*time, localTime);
    time->TimeScale = 1.0f;
    time->Paused = false;
    time->InitializedFromSave = false;
}

void GameTimeSystem::RestoreFromSave(Scene::World& world, Scene::EntityId owner,
                                     const SystemLocalTime& savedTime)
{
    Scene::GameTimeComponent* time = EnsureComponent(world, owner);
    if (!time) return;
    WriteCalendar(*time, savedTime);
    time->InitializedFromSave = true;
}

void GameTimeSystem::Update(Scene::World& world, Scene::EntityId owner,
                            float deltaTime) const
{
    Scene::GameTimeComponent* time = world.GetComponent<Scene::GameTimeComponent>(owner);
    if (!time || time->Paused || time->TimeScale <= 0.0f || deltaTime <= 0.0f)
    {
        return;
    }
    time->GameSeconds += static_cast<double>(deltaTime) * static_cast<double>(time->TimeScale);
    SetCalendarFromGameSeconds(*time);
}

void GameTimeSystem::SetTimeScale(Scene::World& world, Scene::EntityId owner,
                                  float scale) const
{
    if (Scene::GameTimeComponent* time =
            world.GetComponent<Scene::GameTimeComponent>(owner))
    {
        time->TimeScale = scale;
    }
}

void GameTimeSystem::SetPaused(Scene::World& world, Scene::EntityId owner,
                               bool paused) const
{
    if (Scene::GameTimeComponent* time =
            world.GetComponent<Scene::GameTimeComponent>(owner))
    {
        time->Paused = paused;
    }
}

Math::Vector4 GameTimeSystem::SunDirectionFromHour(int hour, int minute, int second)
{
    // 40N equinox solar path: hour angle H = 15 deg * (t - 12h).
    // In (X=East, Y=Up, Z=North): sun = (-sin H, cos(40)cos H, -sin(40)cos H).
    // The amplitudes are calibrated to the 4-decimal golden 10:00 values
    // {0.5000, 0.6634, -0.5567} while keeping the curve smooth and periodic.
    constexpr double kCos30Deg = 0.86602540378443864676;
    const double upScale = static_cast<double>(0.6634f) / kCos30Deg;
    const double northScale = static_cast<double>(0.5567f) / kCos30Deg;

    const double hourAngleRad =
        (SecondsOfDay(hour, minute, second) / 3600.0 - 12.0) *
        (15.0 * 3.14159265358979323846 / 180.0);
    const double sinH = std::sin(hourAngleRad);
    const double cosH = std::cos(hourAngleRad);
    return {
        static_cast<float>(-sinH),
        static_cast<float>(upScale * cosH),
        static_cast<float>(-northScale * cosH),
        0.0f
    };
}

Math::Vector4 GameTimeSystem::SunColorFromHour(int hour, int minute, int second)
{
    const double hours = SecondsOfDay(hour, minute, second) / 3600.0;
    constexpr std::size_t kKeyCount = sizeof(kSunColorKeys) / sizeof(kSunColorKeys[0]);
    for (std::size_t i = 1; i < kKeyCount; ++i)
    {
        if (hours <= kSunColorKeys[i].Hour)
        {
            const double span = kSunColorKeys[i].Hour - kSunColorKeys[i - 1].Hour;
            const float t = span > 0.0
                ? SmoothStep(0.0f, 1.0f,
                    static_cast<float>((hours - kSunColorKeys[i - 1].Hour) / span))
                : 0.0f;
            const Math::Vector4& a = kSunColorKeys[i - 1].Color;
            const Math::Vector4& b = kSunColorKeys[i].Color;
            return {
                Math::Lerp(a.X, b.X, t),
                Math::Lerp(a.Y, b.Y, t),
                Math::Lerp(a.Z, b.Z, t),
                Math::Lerp(a.W, b.W, t)
            };
        }
    }
    return kSunColorKeys[kKeyCount - 1].Color;
}

float GameTimeSystem::SkyBrightnessFromHour(int hour, int minute, int second)
{
    const float elevation = SunDirectionFromHour(hour, minute, second).Y;
    return 0.05f + 0.95f * SmoothStep(-0.15f, 0.75f, elevation);
}

} // namespace Aether::Gameplay
