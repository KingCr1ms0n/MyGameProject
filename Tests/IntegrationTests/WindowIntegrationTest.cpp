#include <gtest/gtest.h>

#include <windows.h>

#include "Platform/Windows/Input/WindowsInput.h"
#include "Platform/Windows/Win32Window.h"

namespace
{

TEST(Win32WindowIntegration, CreateResizeMinimizeInputAndDestroy)
{
    Aether::Input::WindowsInput input;
    Aether::Win32Window window(&input);

    ASSERT_TRUE(window.Initialize(L"AetherEngine Integration Test", 640, 480));
    window.Show();

    const HWND hwnd = window.GetHandle();
    ASSERT_NE(hwnd, nullptr);
    EXPECT_EQ(window.GetWidth(), 640);
    EXPECT_EQ(window.GetHeight(), 480);
    EXPECT_FALSE(window.ShouldClose());

    ASSERT_TRUE(PostMessageW(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(800, 600)));
    window.ProcessMessages();
    EXPECT_EQ(window.GetWidth(), 800);
    EXPECT_EQ(window.GetHeight(), 600);

    ASSERT_TRUE(PostMessageW(hwnd, WM_SIZE, SIZE_MINIMIZED, 0));
    window.ProcessMessages();
    EXPECT_TRUE(window.IsMinimized());

    ASSERT_TRUE(PostMessageW(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(640, 480)));
    window.ProcessMessages();
    EXPECT_FALSE(window.IsMinimized());
    EXPECT_EQ(window.GetWidth(), 640);
    EXPECT_EQ(window.GetHeight(), 480);

    ASSERT_TRUE(PostMessageW(hwnd, WM_KEYDOWN, 'W', 1));
    window.ProcessMessages();
    EXPECT_TRUE(input.IsKeyDown('W'));
    EXPECT_TRUE(input.WasKeyPressed('W'));

    ASSERT_TRUE(PostMessageW(hwnd, WM_KEYUP, 'W', 0xC0000001));
    window.ProcessMessages();
    EXPECT_FALSE(input.IsKeyDown('W'));
    EXPECT_TRUE(input.WasKeyReleased('W'));

    ASSERT_TRUE(PostMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(123, 45)));
    window.ProcessMessages();
    EXPECT_EQ(input.GetMouseX(), 123);
    EXPECT_EQ(input.GetMouseY(), 45);

    ASSERT_TRUE(PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(123, 45)));
    window.ProcessMessages();
    EXPECT_TRUE(input.IsMouseButtonDown(0));

    ASSERT_TRUE(PostMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(123, 45)));
    window.ProcessMessages();
    EXPECT_FALSE(input.IsMouseButtonDown(0));

    ASSERT_TRUE(PostMessageW(hwnd, WM_CLOSE, 0, 0));
    window.ProcessMessages();
    EXPECT_TRUE(window.ShouldClose());
    EXPECT_EQ(window.GetHandle(), nullptr);

    window.Shutdown();
    EXPECT_EQ(window.GetHandle(), nullptr);
}

} // namespace
