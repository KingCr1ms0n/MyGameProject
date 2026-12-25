#include "RHI/RHIContext.h"

#include "Core/Logging/Log.h"
#include "RHI/RHIResource.h"
#include "RHI/RHITexture.h"

namespace Aether::RHI
{

bool RHIContext::Initialize(
    RHIDevice& device,
    void* nativeWindow,
    uint32_t width,
    uint32_t height)
{
    if (m_initialized || !nativeWindow || width == 0 || height == 0)
    {
        return false;
    }

    m_device = &device;

    m_commandQueue = m_device->CreateCommandQueue(RHICommandQueueType::Direct);
    if (!m_commandQueue)
    {
        AETHER_LOG_ERROR("RHI", "Failed to create direct command queue");
        Shutdown();
        return false;
    }

    m_swapChain = m_device->CreateSwapChain(
        *m_commandQueue, nativeWindow, width, height, kFramesInFlight);
    if (!m_swapChain)
    {
        AETHER_LOG_ERROR("RHI", "Failed to create swap chain");
        Shutdown();
        return false;
    }

    m_fence = m_device->CreateFence();
    if (!m_fence)
    {
        AETHER_LOG_ERROR("RHI", "Failed to create fence");
        Shutdown();
        return false;
    }

    for (uint32_t i = 0; i < kFramesInFlight; ++i)
    {
        m_frames[i].CommandList =
            m_device->CreateCommandList(RHICommandQueueType::Direct);
        if (!m_frames[i].CommandList)
        {
            AETHER_LOG_ERROR("RHI", "Failed to create command list ", i);
            Shutdown();
            return false;
        }
        m_frames[i].FenceValue = 0;
    }

    m_currentFrameIndex = 0;
    m_currentBackBufferIndex = 0;
    m_nextFenceValue = 1;
    m_frameCounter = 0;
    m_initialized = true;

    AETHER_LOG_INFO("RHI", "Context initialized (backend = ",
        static_cast<uint32_t>(m_device->GetBackend()),
        ", frames in flight = ", kFramesInFlight, ")");
    return true;
}

void RHIContext::WaitForFence(uint64_t fenceValue)
{
    if (fenceValue == 0 || !m_fence)
    {
        return;
    }

    if (m_fence->GetCompletedValue() < fenceValue)
    {
        if (!m_fence->Wait(fenceValue))
        {
            AETHER_LOG_ERROR("RHI", "Fence wait failed for value ", fenceValue);
        }
    }
}

void RHIContext::WaitForGPU()
{
    if (!m_initialized || !m_commandQueue || !m_fence)
    {
        return;
    }

    const uint64_t fenceValue = m_nextFenceValue++;
    m_commandQueue->Signal(*m_fence, fenceValue);
    WaitForFence(fenceValue);
}

RHICommandList* RHIContext::BeginFrame(const float clearColor[4])
{
    if (!m_initialized)
    {
        return nullptr;
    }

    FrameResource& frame = m_frames[m_currentFrameIndex];
    WaitForFence(frame.FenceValue);

    if (!frame.CommandList->Reset())
    {
        AETHER_LOG_ERROR("RHI", "CommandList::Reset failed");
        return nullptr;
    }

    m_currentBackBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
    RHITexture& backBuffer = m_swapChain->GetBackBuffer(m_currentBackBufferIndex);
    const RHIDescriptorHandle rtv = m_swapChain->GetBackBufferView(m_currentBackBufferIndex);

    // Stage 7 will replace this explicit transition with Render Graph state tracking.
    frame.CommandList->TransitionBarrier(
        backBuffer, RHIResourceState::Present, RHIResourceState::RenderTarget);
    frame.CommandList->ClearRenderTarget(rtv, clearColor);
    frame.CommandList->SetRenderTarget(rtv);
    frame.CommandList->SetViewport(
        0.0f, 0.0f,
        static_cast<float>(m_swapChain->GetWidth()),
        static_cast<float>(m_swapChain->GetHeight()));
    frame.CommandList->SetScissorRect(
        0, 0,
        static_cast<int32_t>(m_swapChain->GetWidth()),
        static_cast<int32_t>(m_swapChain->GetHeight()));

    return frame.CommandList.get();
}

void RHIContext::EndFrame()
{
    if (!m_initialized)
    {
        return;
    }

    FrameResource& frame = m_frames[m_currentFrameIndex];
    RHITexture& backBuffer = m_swapChain->GetBackBuffer(m_currentBackBufferIndex);

    frame.CommandList->TransitionBarrier(
        backBuffer, RHIResourceState::RenderTarget, RHIResourceState::Present);

    if (!frame.CommandList->Close())
    {
        AETHER_LOG_ERROR("RHI", "CommandList::Close failed");
        return;
    }

    m_commandQueue->Execute(*frame.CommandList);
    m_swapChain->Present(1);

    const uint64_t fenceValue = m_nextFenceValue++;
    frame.FenceValue = fenceValue;
    m_commandQueue->Signal(*m_fence, fenceValue);

    ++m_frameCounter;
    m_currentFrameIndex = (m_currentFrameIndex + 1) % kFramesInFlight;
    m_device->FlushDebugMessages();
}

bool RHIContext::Resize(uint32_t width, uint32_t height)
{
    if (!m_initialized || width == 0 || height == 0)
    {
        return true;
    }

    if (width == m_swapChain->GetWidth() && height == m_swapChain->GetHeight())
    {
        return true;
    }

    // In-flight GPU work may still reference the back buffers.
    WaitForGPU();
    const bool ok = m_swapChain->Resize(width, height);
    m_device->FlushDebugMessages();
    return ok;
}

void RHIContext::Shutdown()
{
    if (!m_initialized)
    {
        m_device = nullptr;
        return;
    }

    WaitForGPU();

    for (auto& frame : m_frames)
    {
        frame.CommandList.reset();
        frame.FenceValue = 0;
    }
    m_swapChain.reset();
    m_fence.reset();
    m_commandQueue.reset();

    if (m_device)
    {
        m_device->FlushDebugMessages();
        m_device = nullptr;
    }
    m_initialized = false;
}

} // namespace Aether::RHI
