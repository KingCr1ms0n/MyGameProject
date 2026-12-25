#pragma once

#include <windows.h>

#include "Platform/Windows/Input/WindowsInput.h"

namespace Aether
{

class Win32Window
{
public:
    explicit Win32Window(Input::WindowsInput* input = nullptr);
    ~Win32Window();

    Win32Window(const Win32Window&) = delete;
    Win32Window& operator=(const Win32Window&) = delete;

    bool Initialize(const wchar_t* title, int width, int height);
    void Shutdown();
    void Show();
    void ProcessMessages();
    void SetTitle(const wchar_t* title);

    bool ShouldClose() const { return m_shouldClose; }
    bool IsMinimized() const { return m_minimized; }
    HWND GetHandle() const { return m_hwnd; }
    int GetWidth() const { return m_width; }
    int GetHeight() const { return m_height; }

private:
    static LRESULT CALLBACK WindowProc(
        HWND hwnd,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);

    HWND m_hwnd = nullptr;
    Input::WindowsInput* m_input = nullptr;
    int m_width = 0;
    int m_height = 0;
    bool m_shouldClose = false;
    bool m_minimized = false;
};

} // namespace Aether
