#pragma once

#include <string>
#include <string_view>

#include "Platform/Windows/Input/WindowsInput.h"
#include "Platform/Windows/Win32Window.h"

namespace Aether
{

class Application
{
public:
    Application(std::wstring_view title, int width = 1280, int height = 720);
    virtual ~Application() = default;

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    int Run();

protected:
    virtual bool OnInit();
    virtual void OnUpdate(float deltaTime);
    virtual void OnShutdown();

    Win32Window& GetWindow() { return m_window; }
    Input::WindowsInput& GetInput() { return m_input; }

private:
    std::wstring m_title;
    int m_width;
    int m_height;
    Input::WindowsInput m_input;
    Win32Window m_window;
};

} // namespace Aether
