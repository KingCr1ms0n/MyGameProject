#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

#include "Gameplay/Time/GameTimeSystem.h"
#include "Scene/Component/GameTimeComponent.h"
#include "Scene/World.h"

namespace
{

using Aether::Gameplay::GameTimeSystem;
using Aether::Gameplay::SystemLocalTime;
using Aether::Scene::GameTimeComponent;
using Aether::Scene::World;

constexpr SystemLocalTime kNewGameTime{ 2024, 2, 29, 13, 45, 30 };
constexpr double kNewGameSeconds = 63876433530.0; // 0000-01-01 -> 2024-02-29 13:45:30

Aether::Scene::EntityId MakeOwner(World& world)
{
    return world.CreateEntity("Player").GetId();
}

float VectorLength(const Aether::Math::Vector4& v) noexcept
{
    return std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z);
}

} // namespace

TEST(Demo001TimeTests, SunDirectionMatches10AMGoldenReference)
{
    const auto sun = GameTimeSystem::SunDirectionFromHour(10, 0, 0);
    EXPECT_FLOAT_EQ(sun.X, 0.5000f);
    EXPECT_FLOAT_EQ(sun.Y, 0.6634f);
    EXPECT_FLOAT_EQ(sun.Z, -0.5567f);
    EXPECT_FLOAT_EQ(sun.W, 0.0f);
    EXPECT_NEAR(VectorLength(sun), 1.0f, 1.0e-4f);
}

TEST(Demo001TimeTests, SunDirectionIsContinuousOver24Hours)
{
    auto previous = GameTimeSystem::SunDirectionFromHour(0, 0, 0);
    float maxStep = 0.0f;
    for (int minute = 1; minute <= 1440; ++minute)
    {
        const int hour = minute / 60;
        const int minuteOfHour = minute % 60;
        const auto current = GameTimeSystem::SunDirectionFromHour(
            hour == 24 ? 0 : hour, minuteOfHour, 0);
        maxStep = std::max(maxStep, VectorLength(current - previous));
        previous = current;
    }
    EXPECT_LT(maxStep, 0.02f);

    const auto endOfDay = GameTimeSystem::SunDirectionFromHour(23, 59, 59);
    const auto startOfDay = GameTimeSystem::SunDirectionFromHour(0, 0, 0);
    EXPECT_LT(VectorLength(endOfDay - startOfDay), 1.0e-4f);
}

TEST(Demo001TimeTests, SunElevationMonotonicMorningAndAfternoonAndNightBelowHorizon)
{
    float previous = GameTimeSystem::SunDirectionFromHour(0, 0, 0).Y;
    EXPECT_LT(previous, 0.0f);
    for (int hour = 1; hour <= 12; ++hour)
    {
        const float y = GameTimeSystem::SunDirectionFromHour(hour, 0, 0).Y;
        EXPECT_GE(y, previous - 1.0e-6f) << "hour=" << hour;
        previous = y;
    }
    EXPECT_GT(previous, 0.7f);
    for (int hour = 13; hour <= 23; ++hour)
    {
        const float y = GameTimeSystem::SunDirectionFromHour(hour, 0, 0).Y;
        EXPECT_LE(y, previous + 1.0e-6f) << "hour=" << hour;
        previous = y;
    }
    EXPECT_LT(previous, 0.0f);
    EXPECT_NEAR(GameTimeSystem::SunDirectionFromHour(6, 0, 0).Y, 0.0f, 1.0e-5f);
    EXPECT_NEAR(GameTimeSystem::SunDirectionFromHour(18, 0, 0).Y, 0.0f, 1.0e-5f);
}

TEST(Demo001TimeTests, SunColorMatches10AMGoldenReference)
{
    const auto color = GameTimeSystem::SunColorFromHour(10, 0, 0);
    EXPECT_FLOAT_EQ(color.X, 2.6f);
    EXPECT_FLOAT_EQ(color.Y, 2.25f);
    EXPECT_FLOAT_EQ(color.Z, 1.85f);
    EXPECT_FLOAT_EQ(color.W, 0.0f);
}

TEST(Demo001TimeTests, SunColorIsContinuousWithWarmDuskAndBlueNight)
{
    auto previous = GameTimeSystem::SunColorFromHour(0, 0, 0);
    float maxStep = 0.0f;
    for (int minute = 1; minute <= 1440; ++minute)
    {
        const int hour = minute / 60;
        const auto current = GameTimeSystem::SunColorFromHour(
            hour == 24 ? 0 : hour, minute % 60, 0);
        maxStep = std::max(maxStep, VectorLength(current - previous));
        previous = current;
    }
    EXPECT_LT(maxStep, 0.15f);

    const auto night = GameTimeSystem::SunColorFromHour(0, 0, 0);
    const auto dusk = GameTimeSystem::SunColorFromHour(18, 0, 0);
    const auto noon = GameTimeSystem::SunColorFromHour(12, 0, 0);
    EXPECT_GT(night.Z, night.X);   // dark blue
    EXPECT_GT(dusk.X, dusk.Z);     // orange-red
    EXPECT_GT(noon.X, noon.Y);     // warm white
    EXPECT_GT(noon.Y, noon.Z);
    EXPECT_GT(noon.X, dusk.X);
    EXPECT_GT(noon.X, night.X);
}

TEST(Demo001TimeTests, SkyBrightnessIsContinuousAndPeaksAtNoon)
{
    float previous = GameTimeSystem::SkyBrightnessFromHour(0, 0, 0);
    EXPECT_NEAR(previous, 0.05f, 1.0e-5f);
    for (int hour = 1; hour <= 12; ++hour)
    {
        const float value = GameTimeSystem::SkyBrightnessFromHour(hour, 0, 0);
        EXPECT_GE(value, previous - 1.0e-6f) << "hour=" << hour;
        EXPECT_LE(value, 1.0f);
        previous = value;
    }
    const float noon = previous;
    EXPECT_NEAR(noon, 1.0f, 1.0e-5f);
    for (int hour = 13; hour <= 23; ++hour)
    {
        const float value = GameTimeSystem::SkyBrightnessFromHour(hour, 0, 0);
        EXPECT_LE(value, previous + 1.0e-6f) << "hour=" << hour;
        previous = value;
    }
    EXPECT_LT(std::fabs(previous - GameTimeSystem::SkyBrightnessFromHour(0, 0, 0)),
              1.0e-4f);
    EXPECT_NEAR(GameTimeSystem::SkyBrightnessFromHour(10, 0, 0),
                0.9749f, 1.0e-3f);
}

TEST(Demo001TimeTests, InitializeNewGameWritesLocalTimeAndDefaults)
{
    World world;
    const auto owner = MakeOwner(world);
    GameTimeSystem system;
    system.InitializeNewGame(world, owner, kNewGameTime);

    const auto* time = world.GetComponent<GameTimeComponent>(owner);
    ASSERT_NE(time, nullptr);
    EXPECT_EQ(time->Year, 2024);
    EXPECT_EQ(time->Month, 2);
    EXPECT_EQ(time->Day, 29);
    EXPECT_EQ(time->Hour, 13);
    EXPECT_EQ(time->Minute, 45);
    EXPECT_EQ(time->Second, 30);
    EXPECT_DOUBLE_EQ(time->GameSeconds, kNewGameSeconds);
    EXPECT_FLOAT_EQ(time->TimeScale, 1.0f);
    EXPECT_FALSE(time->Paused);
    EXPECT_FALSE(time->InitializedFromSave);
}

TEST(Demo001TimeTests, RestoreFromSaveSetsInitializedFromSave)
{
    World world;
    const auto owner = MakeOwner(world);
    GameTimeSystem system;
    system.InitializeNewGame(world, owner, kNewGameTime);
    auto* time = world.GetComponent<GameTimeComponent>(owner);
    ASSERT_NE(time, nullptr);
    time->Paused = true;
    time->TimeScale = 4.0f;

    const SystemLocalTime saved{ 2023, 6, 15, 8, 30, 0 };
    system.RestoreFromSave(world, owner, saved);
    EXPECT_TRUE(time->InitializedFromSave);
    EXPECT_EQ(time->Year, 2023);
    EXPECT_EQ(time->Month, 6);
    EXPECT_EQ(time->Day, 15);
    EXPECT_EQ(time->Hour, 8);
    EXPECT_EQ(time->Minute, 30);
    EXPECT_EQ(time->Second, 0);
    EXPECT_DOUBLE_EQ(time->GameSeconds,
                     GameTimeSystem::SecondsFromCivil(2023, 6, 15, 8, 30, 0));
    // SaveGameSystem may restore TimeScale/Paused before calling RestoreFromSave.
    EXPECT_FLOAT_EQ(time->TimeScale, 4.0f);
    EXPECT_TRUE(time->Paused);
}

TEST(Demo001TimeTests, UpdateAdvancesByDeltaTimeTimesTimeScale)
{
    World world;
    const auto owner = MakeOwner(world);
    GameTimeSystem system;
    system.InitializeNewGame(world, owner, SystemLocalTime{ 2026, 12, 29, 10, 0, 0 });
    auto* time = world.GetComponent<GameTimeComponent>(owner);
    ASSERT_NE(time, nullptr);
    const double initial = time->GameSeconds;

    system.Update(world, owner, 0.5f);
    EXPECT_DOUBLE_EQ(time->GameSeconds, initial + 0.5);
    EXPECT_EQ(time->Second, 0);

    system.SetTimeScale(world, owner, 2.0f);
    system.Update(world, owner, 0.5f);
    EXPECT_DOUBLE_EQ(time->GameSeconds, initial + 1.5);
    EXPECT_EQ(time->Second, 1);

    system.SetTimeScale(world, owner, 0.5f);
    system.Update(world, owner, 0.5f);
    EXPECT_DOUBLE_EQ(time->GameSeconds, initial + 1.75);
}

TEST(Demo001TimeTests, UpdateDoesNotAdvanceWhenPausedOrNonPositiveScale)
{
    World world;
    const auto owner = MakeOwner(world);
    GameTimeSystem system;
    system.InitializeNewGame(world, owner, kNewGameTime);
    auto* time = world.GetComponent<GameTimeComponent>(owner);
    ASSERT_NE(time, nullptr);
    const double initial = time->GameSeconds;

    system.SetPaused(world, owner, true);
    system.Update(world, owner, 5.0f);
    EXPECT_DOUBLE_EQ(time->GameSeconds, initial);

    system.SetPaused(world, owner, false);
    system.SetTimeScale(world, owner, 0.0f);
    system.Update(world, owner, 5.0f);
    EXPECT_DOUBLE_EQ(time->GameSeconds, initial);

    system.SetTimeScale(world, owner, -1.0f);
    system.Update(world, owner, 5.0f);
    EXPECT_DOUBLE_EQ(time->GameSeconds, initial);

    system.SetTimeScale(world, owner, 1.0f);
    system.Update(world, owner, 0.0f);
    system.Update(world, owner, -2.0f);
    EXPECT_DOUBLE_EQ(time->GameSeconds, initial);
}

TEST(Demo001TimeTests, UpdateCrossesMidnightMonthEndAndLeapYear)
{
    World world;
    const auto owner = MakeOwner(world);
    GameTimeSystem system;
    system.InitializeNewGame(world, owner,
                             SystemLocalTime{ 2024, 2, 28, 23, 59, 59 });
    auto* time = world.GetComponent<GameTimeComponent>(owner);
    ASSERT_NE(time, nullptr);

    system.Update(world, owner, 2.0f);
    EXPECT_EQ(time->Year, 2024);
    EXPECT_EQ(time->Month, 2);
    EXPECT_EQ(time->Day, 29); // leap day
    EXPECT_EQ(time->Hour, 0);
    EXPECT_EQ(time->Minute, 0);
    EXPECT_EQ(time->Second, 1);
    EXPECT_DOUBLE_EQ(time->GameSeconds, 63876383999.0 + 2.0);

    system.Update(world, owner, 86400.0f);
    EXPECT_EQ(time->Month, 3);
    EXPECT_EQ(time->Day, 1);
    EXPECT_EQ(time->Hour, 0);
    EXPECT_EQ(time->Minute, 0);
    EXPECT_EQ(time->Second, 1);
    EXPECT_DOUBLE_EQ(time->GameSeconds, 63876470401.0);

    system.InitializeNewGame(world, owner,
                             SystemLocalTime{ 2024, 12, 31, 23, 59, 59 });
    system.Update(world, owner, 2.0f);
    EXPECT_EQ(time->Year, 2025);
    EXPECT_EQ(time->Month, 1);
    EXPECT_EQ(time->Day, 1);
    EXPECT_EQ(time->Second, 1);
    EXPECT_DOUBLE_EQ(time->GameSeconds, 63902908801.0);
}

TEST(Demo001TimeTests, GameSecondsAccumulatesAndMatchesCivilCalendar)
{
    World world;
    const auto owner = MakeOwner(world);
    GameTimeSystem system;
    system.InitializeNewGame(world, owner, SystemLocalTime{ 2026, 12, 29, 10, 0, 0 });
    auto* time = world.GetComponent<GameTimeComponent>(owner);
    ASSERT_NE(time, nullptr);
    const double initial = time->GameSeconds;

    for (int i = 0; i < 10; ++i)
    {
        system.Update(world, owner, 0.1f);
    }
    // Double epoch seconds at ~6.4e10 have a ~7.6e-6 s ULP.
    EXPECT_NEAR(time->GameSeconds - initial, 1.0, 1.0e-4);
    EXPECT_EQ(time->Hour, 10);
    EXPECT_EQ(time->Minute, 0);
    EXPECT_EQ(time->Second, 1);

    const auto other = world.CreateEntity("ReferenceClock").GetId();
    system.InitializeNewGame(world, other, SystemLocalTime{ 2026, 12, 29, 10, 0, 1 });
    // Adding an entity may reallocate component pools; re-acquire the pointer.
    time = world.GetComponent<GameTimeComponent>(owner);
    const auto* reference = world.GetComponent<GameTimeComponent>(other);
    ASSERT_NE(time, nullptr);
    ASSERT_NE(reference, nullptr);
    EXPECT_DOUBLE_EQ(time->GameSeconds, reference->GameSeconds);
}

TEST(Demo001TimeTests, SetTimeScaleAndSetPausedMutateComponent)
{
    World world;
    const auto owner = MakeOwner(world);
    GameTimeSystem system;
    system.InitializeNewGame(world, owner, kNewGameTime);
    auto* time = world.GetComponent<GameTimeComponent>(owner);
    ASSERT_NE(time, nullptr);

    system.SetTimeScale(world, owner, 60.0f);
    EXPECT_FLOAT_EQ(time->TimeScale, 60.0f);
    system.SetPaused(world, owner, true);
    EXPECT_TRUE(time->Paused);
    system.SetPaused(world, owner, false);
    EXPECT_FALSE(time->Paused);
    // Missing component / dead entity must be harmless.
    const auto empty = world.CreateEntity("NoClock").GetId();
    system.SetTimeScale(world, empty, 2.0f);
    system.SetPaused(world, empty, true);
    system.Update(world, empty, 1.0f);
}

TEST(Demo001TimeTests, ReadWindowsLocalTimeReturnsPlausibleCalendar)
{
    const auto local = GameTimeSystem::ReadWindowsLocalTime();
    EXPECT_GE(local.Year, 2026);
    EXPECT_LE(local.Year, 9999);
    EXPECT_GE(local.Month, 1);
    EXPECT_LE(local.Month, 12);
    EXPECT_GE(local.Day, 1);
    EXPECT_LE(local.Day, 31);
    EXPECT_GE(local.Hour, 0);
    EXPECT_LE(local.Hour, 23);
    EXPECT_GE(local.Minute, 0);
    EXPECT_LE(local.Minute, 59);
    EXPECT_GE(local.Second, 0);
    EXPECT_LE(local.Second, 59);
}
