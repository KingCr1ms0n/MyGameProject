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

    // Copy queue is optional: unsupported devices gracefully fall back to the
    // synchronous Direct-queue upload path.
    m_copyQueue = m_device->CreateCommandQueue(RHICommandQueueType::Copy);
    if (m_copyQueue)
    {
        m_copyFence = m_device->CreateFence();
        if (!m_copyFence)
        {
            m_copyQueue.reset();
        }
    }
    if (m_copyQueue)
    {
        AETHER_LOG_INFO("RHI", "Async copy upload queue enabled");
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

    const double timestampFrequency = m_commandQueue->GetGpuTimestampFrequency();
    if (timestampFrequency > 0.0)
    {
        m_timestampQuery = m_device->CreateTimestampQuery(
            kFramesInFlight, timestampFrequency);
        if (m_timestampQuery)
        {
            AETHER_LOG_INFO("RHI", "GPU timestamp queries enabled (frequency = ",
                timestampFrequency, " Hz)");
        }
    }

    m_currentFrameIndex = 0;
    m_currentBackBufferIndex = 0;
    m_nextFenceValue = 1;
    m_nextCopyFence = 1;
    m_lastSignaledCopyFence = 0;
    m_currentCopySlot = 0;
    for (auto& slot : m_copySlots)
    {
        slot.FenceValue = 0;
        if (m_copyQueue)
        {
            slot.CommandList = m_device->CreateCommandList(RHICommandQueueType::Copy);
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_uploadMutex);
        m_pendingUploads.clear();
    }
    m_frameCounter = 0;
    m_lastGpuFrameTimeMs = 0.0f;
    m_lastFrameDrawCalls = 0;
    m_lastFrameTriangles = 0;
    m_releaseQueue.Clear();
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
    m_releaseQueue.Flush(m_fence->GetCompletedValue());
}

void RHIContext::DeferRelease(
    Threading::FencedReleaseQueue::ReleaseAction action, uint32_t frameLag)
{
    if (!action)
    {
        return;
    }
    if (!m_initialized || !m_fence)
    {
        action();
        return;
    }
    m_releaseQueue.Defer(std::move(action), m_nextFenceValue, frameLag);
}

std::size_t RHIContext::FlushDeferredReleases()
{
    if (!m_fence)
    {
        return 0;
    }
    return m_releaseQueue.Flush(m_fence->GetCompletedValue());
}

std::size_t RHIContext::GetDeferredReleaseCount() const
{
    return m_releaseQueue.GetStats().PendingCount;
}

RHICommandList* RHIContext::BeginFrame(const float clearColor[4])
{
    return BeginFrameInternal(clearColor, {}, {}, 0, 0, 1.0f, {});
}

RHICommandList* RHIContext::BeginFrame(
    const float clearColor[4],
    RHIDescriptorHandle depthStencilOverride,
    float depthClear,
    const FramePrePass& prePass)
{
    return BeginFrameInternal(
        clearColor, {}, depthStencilOverride, 0, 0, depthClear, prePass);
}

RHICommandList* RHIContext::BeginFrame(
    const float clearColor[4],
    RHIDescriptorHandle renderTargetOverride,
    RHIDescriptorHandle depthStencilOverride,
    uint32_t widthOverride,
    uint32_t heightOverride,
    float depthClear,
    const FramePrePass& prePass)
{
    if (!renderTargetOverride.Valid || !depthStencilOverride.Valid ||
        widthOverride == 0 || heightOverride == 0)
    {
        return nullptr;
    }
    return BeginFrameInternal(
        clearColor, renderTargetOverride, depthStencilOverride,
        widthOverride, heightOverride, depthClear, prePass);
}

RHICommandList* RHIContext::BeginFrameInternal(
    const float clearColor[4],
    RHIDescriptorHandle renderTargetOverride,
    RHIDescriptorHandle depthStencilOverride,
    uint32_t widthOverride,
    uint32_t heightOverride,
    float depthClear,
    const FramePrePass& prePass)
{
    if (!m_initialized)
    {
        return nullptr;
    }

    FrameResource& frame = m_frames[m_currentFrameIndex];
    WaitForFence(frame.FenceValue);
    if (m_fence)
    {
        // Non-blocking reclamation of resources retired in earlier frames.
        m_releaseQueue.Flush(m_fence->GetCompletedValue());
    }

    frame.CommandList->ResetFrameCounters();
    if (m_timestampQuery)
    {
        double gpuMs = 0.0;
        if (m_timestampQuery->TryRead(m_currentFrameIndex, gpuMs))
        {
            m_lastGpuFrameTimeMs = static_cast<float>(gpuMs);
        }
    }

    if (!frame.CommandList->Reset())
    {
        AETHER_LOG_ERROR("RHI", "CommandList::Reset failed");
        return nullptr;
    }

    // GPU-side wait on the copy queue followed by Direct-queue state
    // transitions; this never blocks the CPU while the copy is in flight.
    FlushAsyncUploads(*frame.CommandList);

    if (m_timestampQuery)
    {
        m_timestampQuery->Begin(*frame.CommandList, m_currentFrameIndex);
    }

    if (prePass)
    {
        prePass(*frame.CommandList);
    }

    m_usingOverrideTarget = renderTargetOverride.Valid;
    const uint32_t renderWidth = m_usingOverrideTarget
        ? widthOverride : m_swapChain->GetWidth();
    const uint32_t renderHeight = m_usingOverrideTarget
        ? heightOverride : m_swapChain->GetHeight();

    RHIDescriptorHandle rtv = renderTargetOverride;
    RHIDescriptorHandle dsv = depthStencilOverride;

    if (!m_usingOverrideTarget)
    {
        m_currentBackBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
        RHITexture& backBuffer = m_swapChain->GetBackBuffer(m_currentBackBufferIndex);
        rtv = m_swapChain->GetBackBufferView(m_currentBackBufferIndex);

        // Stage 7 will replace this explicit transition with Render Graph state tracking.
        frame.CommandList->TransitionBarrier(
            backBuffer, RHIResourceState::Present, RHIResourceState::RenderTarget);
    }

    frame.CommandList->ClearRenderTarget(rtv, clearColor);
    if (dsv.Valid)
    {
        frame.CommandList->ClearDepthStencil(dsv, depthClear);
    }
    frame.CommandList->SetRenderTarget(rtv, dsv);
    frame.CommandList->SetViewport(
        0.0f, 0.0f,
        static_cast<float>(renderWidth),
        static_cast<float>(renderHeight));
    frame.CommandList->SetScissorRect(
        0, 0,
        static_cast<int32_t>(renderWidth),
        static_cast<int32_t>(renderHeight));

    return frame.CommandList.get();
}

void RHIContext::EndFrame()
{
    if (!m_initialized)
    {
        return;
    }

    FrameResource& frame = m_frames[m_currentFrameIndex];
    if (m_frameOverlay)
    {
        m_frameOverlay(*frame.CommandList);
    }
    if (!m_usingOverrideTarget)
    {
        RHITexture& backBuffer = m_swapChain->GetBackBuffer(m_currentBackBufferIndex);
        frame.CommandList->TransitionBarrier(
            backBuffer, RHIResourceState::RenderTarget, RHIResourceState::Present);
    }
    m_usingOverrideTarget = false;

    if (m_timestampQuery)
    {
        m_timestampQuery->End(*frame.CommandList, m_currentFrameIndex);
        m_timestampQuery->Resolve(*frame.CommandList, m_currentFrameIndex);
    }
    m_lastFrameDrawCalls = frame.CommandList->GetFrameDrawCalls();
    m_lastFrameTriangles = frame.CommandList->GetFrameTriangles();

    if (!frame.CommandList->Close())
    {
        AETHER_LOG_ERROR("RHI", "CommandList::Close failed");
        m_device->FlushDebugMessages();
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
    if (m_copyFence && m_lastSignaledCopyFence > 0)
    {
        m_copyFence->Wait(m_lastSignaledCopyFence);
        std::lock_guard<std::mutex> lock(m_uploadMutex);
        m_pendingUploads.clear();
    }
    WaitForGPU();
    const bool ok = m_swapChain->Resize(width, height);
    m_device->FlushDebugMessages();
    return ok;
}

uint64_t RHIContext::AsyncUpload(AsyncUploadRequest request)
{
    if (!m_initialized || !m_copyQueue || !m_copyFence || !request.RecordCopy)
    {
        return 0;
    }

    // Rotate between two copy command lists so an allocator is never reset
    // while the GPU is still executing its previous command list.
    CopySlot& slot = m_copySlots[m_currentCopySlot];
    m_currentCopySlot = (m_currentCopySlot + 1) % kFramesInFlight;
    if (!slot.CommandList)
    {
        AETHER_LOG_ERROR("RHI", "Copy command list unavailable");
        return 0;
    }
    if (slot.FenceValue > 0 && m_copyFence->GetCompletedValue() < slot.FenceValue)
    {
        m_copyFence->Wait(slot.FenceValue);
    }
    if (!slot.CommandList->Reset())
    {
        AETHER_LOG_ERROR("RHI", "Failed to reset copy command list");
        return 0;
    }
    request.RecordCopy(*slot.CommandList);
    if (!slot.CommandList->Close())
    {
        AETHER_LOG_ERROR("RHI", "Failed to close copy command list");
        return 0;
    }

    const uint64_t fenceValue = ++m_nextCopyFence;
    m_copyQueue->Execute(*slot.CommandList);
    m_copyQueue->Signal(*m_copyFence, fenceValue);
    slot.FenceValue = fenceValue;
    m_lastSignaledCopyFence = fenceValue;
    {
        std::lock_guard<std::mutex> lock(m_uploadMutex);
        m_pendingUploads.push_back(std::move(request));
    }
    return fenceValue;
}

std::size_t RHIContext::FlushAsyncUploads(RHICommandList& directList)
{
    std::vector<AsyncUploadRequest> batch;
    {
        std::lock_guard<std::mutex> lock(m_uploadMutex);
        batch.swap(m_pendingUploads);
    }
    if (batch.empty())
    {
        return 0;
    }

    // One GPU-side wait covers the entire batch; the CPU is not blocked.
    if (m_commandQueue && m_copyFence && m_lastSignaledCopyFence > 0)
    {
        m_commandQueue->Wait(*m_copyFence, m_lastSignaledCopyFence);
    }
    for (auto& request : batch)
    {
        if (request.RecordDirectTransition)
        {
            request.RecordDirectTransition(directList);
        }
        if (!request.KeepAlive.empty())
        {
            auto keepAlive = std::move(request.KeepAlive);
            DeferRelease([keepAlive = std::move(keepAlive)]() {}, kFramesInFlight);
        }
    }
    return batch.size();
}

std::size_t RHIContext::GetPendingAsyncUploadCount() const
{
    std::lock_guard<std::mutex> lock(m_uploadMutex);
    return m_pendingUploads.size();
}

void RHIContext::Shutdown()
{
    if (!m_initialized)
    {
        m_device = nullptr;
        return;
    }

    if (m_copyFence && m_lastSignaledCopyFence > 0)
    {
        m_copyFence->Wait(m_lastSignaledCopyFence);
    }
    WaitForGPU();
    m_releaseQueue.FlushAll();
    {
        std::lock_guard<std::mutex> lock(m_uploadMutex);
        m_pendingUploads.clear();
    }
    for (auto& slot : m_copySlots)
    {
        slot.FenceValue = 0;
        slot.CommandList.reset();
    }
    m_timestampQuery.reset();

    for (auto& frame : m_frames)
    {
        frame.CommandList.reset();
        frame.FenceValue = 0;
    }
    m_swapChain.reset();
    m_copyFence.reset();
    m_copyQueue.reset();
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
