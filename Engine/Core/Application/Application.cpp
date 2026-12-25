#include "Core/Application/Application.h"

#include <chrono>

#include "Core/Logging/Log.h"

namespace Aether
{

namespace
{
constexpr float kClearColor[4] = { 0.05f, 0.07f, 0.11f, 1.0f };
} // namespace

Application::Application(std::wstring_view title, int width, int height)
    : m_title(title),
      m_width(width),
      m_height(height),
      m_window(&m_input)
{
}

bool Application::OnInit()
{
    if (!m_rhi.Initialize(m_window))
    {
        AETHER_LOG_ERROR("Application", "Failed to initialize D3D12 RHI");
        return false;
    }

    AETHER_LOG_INFO("Application", "Initialized");
    return true;
}

void Application::OnUpdate(float /*deltaTime*/)
{
    if (!m_rhi.Resize(
            static_cast<uint32_t>(m_window.GetWidth()),
            static_cast<uint32_t>(m_window.GetHeight())))
    {
        AETHER_LOG_ERROR("Application", "SwapChain resize failed");
        return;
    }

    m_rhi.BeginFrame(kClearColor);
    m_rhi.EndFrame();
}

void Application::OnShutdown()
{
    m_rhi.Shutdown();
    AETHER_LOG_INFO("Application", "Shutdown");
}

int Application::Run()
{
    if (!m_window.Initialize(m_title.c_str(), m_width, m_height))
    {
        AETHER_LOG_ERROR("Application", "Failed to create window");
        return 1;
    }

    m_window.Show();

    if (!OnInit())
    {
        AETHER_LOG_ERROR("Application", "Initialization callback failed");
        OnShutdown();
        m_window.Shutdown();
        return 1;
    }

    using Clock = std::chrono::steady_clock;
    auto lastFrame = Clock::now();

    while (!m_window.ShouldClose())
    {
        // Clear previous frame's edge-triggered state before dispatching
        // this frame's messages, so WasKeyPressed/WasMouseButtonPressed work.
        m_input.BeginFrame();

        m_window.ProcessMessages();
        if (m_window.ShouldClose())
        {
            break;
        }

        const auto now = Clock::now();
        const float deltaTime =
            std::chrono::duration<float>(now - lastFrame).count();
        lastFrame = now;

        OnUpdate(deltaTime);
    }

    OnShutdown();
    m_window.Shutdown();
    return 0;
}

} // namespace Aether
