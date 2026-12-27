#include "Platform/Windows/Win32Window.h"

#include <windowsx.h>

#include "Core/Logging/Log.h"

namespace Aether
{

namespace
{
constexpr wchar_t kWindowClassName[] = L"AetherEngineWindow";

void DispatchMouseButton(Input::WindowsInput* input, uint32_t button, bool down)
{
    if (!input)
    {
        return;
    }

    if (down)
    {
        input->OnMouseButtonDown(button);
    }
    else
    {
        input->OnMouseButtonUp(button);
    }
}
} // namespace

Win32Window::Win32Window(Input::WindowsInput* input)
    : m_input(input)
{
}

Win32Window::~Win32Window()
{
    Shutdown();
}

bool Win32Window::Initialize(const wchar_t* title, int width, int height)
{
    if (m_hwnd)
    {
        return true;
    }

    if (width <= 0 || height <= 0)
    {
        return false;
    }

    // Per-monitor v2 DPI awareness on Windows 10 1703+.
    // If it was already set for this process, ERROR_ACCESS_DENIED is expected.
    if (SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) == FALSE)
    {
        const DWORD dpiError = GetLastError();
        AETHER_LOG_WARNING("Window",
            "SetProcessDpiAwarenessContext(PER_MONITOR_V2) failed, error=", dpiError,
            " current awareness=", static_cast<int>(GetAwarenessFromDpiAwarenessContext(
                GetThreadDpiAwarenessContext())));
        if (dpiError != ERROR_ACCESS_DENIED)
        {
            return false;
        }
    }

    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!instance)
    {
        return false;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Win32Window::WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kWindowClassName;

    if (!RegisterClassExW(&wc))
    {
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            return false;
        }
    }

    RECT rect{ 0, 0, width, height };
    if (!AdjustWindowRectEx(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0))
    {
        return false;
    }

    m_width = width;
    m_height = height;
    m_shouldClose = false;
    m_minimized = false;

    m_hwnd = CreateWindowExW(
        0,
        kWindowClassName,
        title,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        rect.right - rect.left,
        rect.bottom - rect.top,
        nullptr,
        nullptr,
        instance,
        this);

    return m_hwnd != nullptr;
}

void Win32Window::Shutdown()
{
    if (m_hwnd)
    {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_shouldClose = true;
}

void Win32Window::Show()
{
    if (m_hwnd)
    {
        ShowWindow(m_hwnd, SW_SHOW);
        UpdateWindow(m_hwnd);
    }
}

void Win32Window::SetTitle(const wchar_t* title)
{
    if (m_hwnd && title)
    {
        SetWindowTextW(m_hwnd, title);
    }
}

void Win32Window::ProcessMessages()
{
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        if (msg.message == WM_QUIT)
        {
            m_shouldClose = true;
            continue;
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

LRESULT CALLBACK Win32Window::WindowProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    Win32Window* window = nullptr;

    if (message == WM_NCCREATE)
    {
        auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<Win32Window*>(createStruct->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    else
    {
        window = reinterpret_cast<Win32Window*>(
            GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (window)
    {
        if (window->m_wndProcHook &&
            window->m_wndProcHook(hwnd, message, wParam, lParam))
        {
            return 0;
        }

        switch (message)
        {
        case WM_SIZE:
            window->m_width = LOWORD(lParam);
            window->m_height = HIWORD(lParam);
            window->m_minimized = (wParam == SIZE_MINIMIZED);
            return 0;

        case WM_KEYDOWN:
            if (window->m_input)
            {
                const bool isRepeat = (lParam & (1LL << 30)) != 0;
                window->m_input->OnKeyDown(static_cast<uint32_t>(wParam), isRepeat);
            }
            return 0;

        case WM_KEYUP:
            if (window->m_input)
            {
                window->m_input->OnKeyUp(static_cast<uint32_t>(wParam));
            }
            return 0;

        case WM_MOUSEMOVE:
            if (window->m_input)
            {
                window->m_input->OnMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            }
            return 0;

        case WM_LBUTTONDOWN:
            DispatchMouseButton(window->m_input, 0, true);
            return 0;

        case WM_LBUTTONUP:
            DispatchMouseButton(window->m_input, 0, false);
            return 0;

        case WM_RBUTTONDOWN:
            DispatchMouseButton(window->m_input, 1, true);
            return 0;

        case WM_RBUTTONUP:
            DispatchMouseButton(window->m_input, 1, false);
            return 0;

        case WM_MBUTTONDOWN:
            DispatchMouseButton(window->m_input, 2, true);
            return 0;

        case WM_MBUTTONUP:
            DispatchMouseButton(window->m_input, 2, false);
            return 0;

        case WM_MOUSEWHEEL:
            if (window->m_input)
            {
                window->m_input->OnMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam));
            }
            return 0;

        case WM_KILLFOCUS:
            if (window->m_input)
            {
                window->m_input->Reset();
            }
            return 0;

        case WM_DESTROY:
            window->m_hwnd = nullptr;
            window->m_shouldClose = true;
            PostQuitMessage(0);
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            window->m_hwnd = nullptr;
            break;

        default:
            break;
        }
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

} // namespace Aether
