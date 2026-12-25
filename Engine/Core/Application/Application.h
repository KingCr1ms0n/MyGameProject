#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "Platform/Windows/Input/WindowsInput.h"
#include "Platform/Windows/Win32Window.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"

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
    virtual void OnRender(float deltaTime);
    virtual void OnShutdown();

    Win32Window& GetWindow() { return m_window; }
    Input::WindowsInput& GetInput() { return m_input; }
    RHI::RHIContext& GetRHI() { return m_rhi; }
    RHI::RHIDevice& GetDevice() { return *m_device; }

private:
    std::wstring m_title;
    int m_width;
    int m_height;
    Input::WindowsInput m_input;
    Win32Window m_window;
    std::unique_ptr<RHI::RHIDevice> m_device;
    RHI::RHIContext m_rhi;
};

} // namespace Aether
