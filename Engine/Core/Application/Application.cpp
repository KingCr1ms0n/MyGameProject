#include "Core/Application/Application.h"

#include <chrono>

#include "Core/Logging/Log.h"
#include "Core/Profiling/PerformanceStats.h"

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
    // The application layer only selects a backend through the RHI factory;
    // no concrete D3D12 type is referenced here.
    m_device = RHI::RHICreateDevice(RHI::RHIBackend::D3D12);
    if (!m_device)
    {
        AETHER_LOG_ERROR("Application", "Failed to create RHI device");
        return false;
    }

    if (!m_rhi.Initialize(
            *m_device, m_window.GetHandle(),
            static_cast<uint32_t>(m_window.GetWidth()),
            static_cast<uint32_t>(m_window.GetHeight())))
    {
        AETHER_LOG_ERROR("Application", "Failed to initialize RHI context");
        return false;
    }

    AETHER_LOG_INFO("Application", "Initialized (adapter = ",
        m_device->GetAdapterName(), ")");
    return true;
}

void Application::OnUpdate(float deltaTime)
{
    if (!m_rhi.Resize(
            static_cast<uint32_t>(m_window.GetWidth()),
            static_cast<uint32_t>(m_window.GetHeight())))
    {
        AETHER_LOG_ERROR("Application", "SwapChain resize failed");
        return;
    }

    OnRender(deltaTime);
}

void Application::OnRender(float /*deltaTime*/)
{
    if (m_rhi.BeginFrame(kClearColor))
    {
        m_rhi.EndFrame();
    }
}

void Application::OnShutdown()
{
    m_rhi.Shutdown();
    m_device.reset();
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

        const auto cpuStart = Clock::now();
        OnUpdate(deltaTime);
        const float cpuFrameMs =
            std::chrono::duration<float, std::milli>(Clock::now() - cpuStart).count();

        auto& stats = Profiling::GlobalPerformanceStats();
        stats.RecordFrame(
            cpuFrameMs,
            m_rhi.GetLastGpuFrameTimeMs(),
            m_rhi.GetLastFrameDrawCalls(),
            m_rhi.GetLastFrameTriangles(),
            deltaTime * 1000.0f);
        stats.SetGpuMemoryBytes(
            m_device->GetAllocatedGpuMemoryBytes(),
            m_device->GetDedicatedVideoMemory());
    }

    OnShutdown();
    m_window.Shutdown();
    return 0;
}

} // namespace Aether
