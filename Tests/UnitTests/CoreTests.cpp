#include <gtest/gtest.h>

#include <type_traits>

#include "Core/Logging/Log.h"
#include "Platform/Windows/Input/WindowsInput.h"
#include "Platform/Windows/Win32Window.h"

namespace
{

using Aether::Input::WindowsInput;

TEST(LogTests, LevelCanBeSetAndRead)
{
    const auto original = Aether::Log::GetLevel();
    Aether::Log::SetLevel(Aether::LogLevel::Warning);
    EXPECT_EQ(Aether::Log::GetLevel(), Aether::LogLevel::Warning);
    Aether::Log::SetLevel(original);
}

TEST(WindowsInputTests, KeyStateAndEdgeTransitions)
{
    WindowsInput input;
    EXPECT_FALSE(input.IsKeyDown('W'));
    EXPECT_FALSE(input.WasKeyPressed('W'));

    input.OnKeyDown('W', false);
    EXPECT_TRUE(input.IsKeyDown('W'));
    EXPECT_TRUE(input.WasKeyPressed('W'));

    input.OnKeyDown('W', true);
    EXPECT_TRUE(input.IsKeyDown('W'));
    EXPECT_TRUE(input.WasKeyPressed('W'));

    input.BeginFrame();
    EXPECT_TRUE(input.IsKeyDown('W'));
    EXPECT_FALSE(input.WasKeyPressed('W'));

    input.OnKeyUp('W');
    EXPECT_FALSE(input.IsKeyDown('W'));
    EXPECT_TRUE(input.WasKeyReleased('W'));
}

TEST(WindowsInputTests, MouseStateAndDeltas)
{
    WindowsInput input;
    input.OnMouseMove(10, 20);
    input.OnMouseMove(35, 50);
    input.OnMouseButtonDown(0);
    input.OnMouseWheel(120);

    EXPECT_EQ(input.GetMouseX(), 35);
    EXPECT_EQ(input.GetMouseY(), 50);
    EXPECT_EQ(input.GetMouseDeltaX(), 25);
    EXPECT_EQ(input.GetMouseDeltaY(), 30);
    EXPECT_TRUE(input.IsMouseButtonDown(0));
    EXPECT_TRUE(input.WasMouseButtonPressed(0));
    EXPECT_EQ(input.GetMouseWheelDelta(), 120);

    input.BeginFrame();
    EXPECT_EQ(input.GetMouseDeltaX(), 0);
    EXPECT_EQ(input.GetMouseDeltaY(), 0);
    EXPECT_EQ(input.GetMouseWheelDelta(), 0);
    EXPECT_FALSE(input.WasMouseButtonPressed(0));

    input.OnMouseButtonUp(0);
    EXPECT_FALSE(input.IsMouseButtonDown(0));
    EXPECT_TRUE(input.WasMouseButtonReleased(0));
}

TEST(WindowsInputTests, ResetClearsHeldState)
{
    WindowsInput input;
    input.OnKeyDown('A', false);
    input.OnMouseButtonDown(1);
    input.Reset();

    EXPECT_FALSE(input.IsKeyDown('A'));
    EXPECT_FALSE(input.IsMouseButtonDown(1));
    EXPECT_FALSE(input.WasKeyPressed('A'));
}

TEST(WindowsInputTests, OutOfRangeIndicesAreIgnored)
{
    WindowsInput input;
    input.OnKeyDown(999, false);
    input.OnKeyUp(999);
    input.OnMouseButtonDown(99);
    input.OnMouseButtonUp(99);
    EXPECT_FALSE(input.IsKeyDown(999));
    EXPECT_FALSE(input.IsMouseButtonDown(99));
}

TEST(Win32WindowTests, WindowIsNonCopyable)
{
    static_assert(!std::is_copy_constructible_v<Aether::Win32Window>);
    static_assert(!std::is_copy_assignable_v<Aether::Win32Window>);
}

} // namespace
