#include "RHI/D3D12/D3D12Context.h"

#include "Core/Logging/Log.h"

namespace Aether::RHI
{

namespace
{
void TransitionBarrier(
    ID3D12GraphicsCommandList* commandList,
    ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,
    D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    commandList->ResourceBarrier(1, &barrier);
}
} // namespace

bool D3D12Context::Initialize(const Win32Window& window)
{
    if (m_initialized || !window.GetHandle())
    {
        return false;
    }

    if (!m_device.Initialize())
    {
        return false;
    }

    // Mark initialized so any later failure can route through Shutdown()
    // and release resources created so far.
    m_initialized = true;

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    queueDesc.NodeMask = 0;

    if (FAILED(m_device.GetDevice()->CreateCommandQueue(
            &queueDesc, IID_PPV_ARGS(&m_commandQueue))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create command queue");
        Shutdown();
        return false;
    }

    if (!m_swapChain.Initialize(
            m_device, m_commandQueue.Get(), window.GetHandle(),
            static_cast<uint32_t>(window.GetWidth()),
            static_cast<uint32_t>(window.GetHeight()),
            kFramesInFlight))
    {
        Shutdown();
        return false;
    }

    if (FAILED(m_device.GetDevice()->CreateFence(
            0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create GPU fence");
        Shutdown();
        return false;
    }

    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_fenceEvent)
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create fence event");
        Shutdown();
        return false;
    }

    for (uint32_t i = 0; i < kFramesInFlight; ++i)
    {
        if (FAILED(m_device.GetDevice()->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&m_frames[i].CommandAllocator))))
        {
            AETHER_LOG_ERROR("D3D12", "Failed to create command allocator ", i);
            Shutdown();
            return false;
        }
        m_frames[i].FenceValue = 0;
    }

    if (FAILED(m_device.GetDevice()->CreateCommandList(
            0,
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            m_frames[0].CommandAllocator.Get(),
            nullptr,
            IID_PPV_ARGS(&m_commandList))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create command list");
        Shutdown();
        return false;
    }

    // A newly created command list starts in the recording state and must be
    // closed before the first Reset().
    if (FAILED(m_commandList->Close()))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to close initial command list");
        Shutdown();
        return false;
    }

    m_currentFrameIndex = 0;
    m_nextFenceValue = 1;
    m_frameCounter = 0;
    m_debugErrorCount = 0;

    AETHER_LOG_INFO("D3D12", "Context initialized (frames in flight = ",
        kFramesInFlight, ")");
    return true;
}

void D3D12Context::WaitForFence(uint64_t fenceValue)
{
    if (fenceValue == 0 || !m_fence || !m_fenceEvent)
    {
        return;
    }

    if (m_fence->GetCompletedValue() < fenceValue)
    {
        if (FAILED(m_fence->SetEventOnCompletion(fenceValue, m_fenceEvent)))
        {
            AETHER_LOG_ERROR("D3D12", "SetEventOnCompletion failed");
            return;
        }
        WaitForSingleObject(m_fenceEvent, INFINITE);
    }
}

void D3D12Context::WaitForGPU()
{
    if (!m_initialized || !m_commandQueue || !m_fence)
    {
        return;
    }

    const uint64_t fenceValue = m_nextFenceValue++;
    m_commandQueue->Signal(m_fence.Get(), fenceValue);
    WaitForFence(fenceValue);
}

void D3D12Context::BeginFrame(const float clearColor[4])
{
    FrameResource& frame = m_frames[m_currentFrameIndex];

    // Wait until the GPU has finished using this frame's allocator and its
    // back buffer from kFramesInFlight frames ago.
    WaitForFence(frame.FenceValue);

    if (FAILED(frame.CommandAllocator->Reset()))
    {
        AETHER_LOG_ERROR("D3D12", "CommandAllocator::Reset failed");
        return;
    }

    if (FAILED(m_commandList->Reset(frame.CommandAllocator.Get(), nullptr)))
    {
        AETHER_LOG_ERROR("D3D12", "CommandList::Reset failed");
        return;
    }

    const uint32_t backBufferIndex = m_swapChain.GetCurrentBackBufferIndex();
    ID3D12Resource* backBuffer = m_swapChain.GetBackBuffer(backBufferIndex);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_swapChain.GetBackBufferView(backBufferIndex);

    // Stage 2 tracks back-buffer states explicitly; Stage 7 will replace this
    // with Render Graph resource-state tracking.
    TransitionBarrier(
        m_commandList.Get(), backBuffer,
        D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);

    m_commandList->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
}

void D3D12Context::EndFrame()
{
    const uint32_t backBufferIndex = m_swapChain.GetCurrentBackBufferIndex();
    ID3D12Resource* backBuffer = m_swapChain.GetBackBuffer(backBufferIndex);

    TransitionBarrier(
        m_commandList.Get(), backBuffer,
        D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);

    if (FAILED(m_commandList->Close()))
    {
        AETHER_LOG_ERROR("D3D12", "CommandList::Close failed");
        return;
    }

    ID3D12CommandList* lists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(1, lists);

    m_swapChain.Present(1);

    FrameResource& frame = m_frames[m_currentFrameIndex];
    const uint64_t fenceValue = m_nextFenceValue++;
    frame.FenceValue = fenceValue;
    if (FAILED(m_commandQueue->Signal(m_fence.Get(), fenceValue)))
    {
        AETHER_LOG_ERROR("D3D12", "CommandQueue::Signal failed");
    }

    ++m_frameCounter;
    m_currentFrameIndex = (m_currentFrameIndex + 1) % kFramesInFlight;
    m_debugErrorCount += m_device.FlushDebugMessages();
}

bool D3D12Context::Resize(uint32_t width, uint32_t height)
{
    if (!m_initialized || width == 0 || height == 0)
    {
        return true;
    }

    if (width == m_swapChain.GetWidth() && height == m_swapChain.GetHeight())
    {
        return true;
    }

    // All in-flight GPU work may still reference the back buffers.
    WaitForGPU();
    const bool ok = m_swapChain.Resize(width, height);
    m_debugErrorCount += m_device.FlushDebugMessages();
    return ok;
}

void D3D12Context::Shutdown()
{
    if (!m_initialized)
    {
        m_device.Shutdown();
        return;
    }

    WaitForGPU();

    m_commandList.Reset();
    for (auto& frame : m_frames)
    {
        frame.CommandAllocator.Reset();
        frame.FenceValue = 0;
    }

    m_swapChain.Shutdown();
    m_fence.Reset();
    if (m_fenceEvent)
    {
        CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }
    m_commandQueue.Reset();

    m_debugErrorCount += m_device.FlushDebugMessages();
    m_device.Shutdown();
    m_initialized = false;
}

} // namespace Aether::RHI
