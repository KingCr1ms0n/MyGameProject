#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "Core/Threading/FencedReleaseQueue.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIFence.h"
#include "RHI/RHISwapChain.h"
#include "RHI/RHITimestampQuery.h"

namespace Aether::RHI
{

// Backend-neutral frame orchestration. Upper layers (Application, Renderer)
// use only this class and the RHI interfaces, never concrete backend headers.
class RHIContext
{
public:
    static constexpr uint32_t kFramesInFlight = 2;

    // Called after the frame command list is reset but before the main render
    // target is bound/cleared. Used by offscreen pre-passes such as shadow maps.
    using FramePrePass = std::function<void(RHICommandList&)>;

    // Called at the end of EndFrame while the display render target is still
    // bound, before closing/executing the command list. Used by the Editor UI
    // to composite an ImGui overlay on top of the rendered scene.
    using FrameOverlay = std::function<void(RHICommandList&)>;
    void SetFrameOverlay(FrameOverlay overlay) { m_frameOverlay = std::move(overlay); }

    // OW-005: copy-queue upload request. CPU staging work is already done;
    // RecordCopy is issued on the Copy queue, and RecordDirectTransition is
    // issued on the Direct queue after GPU-side fence synchronization.
    struct AsyncUploadRequest
    {
        std::function<void(RHICommandList& copyList)> RecordCopy;
        std::function<void(RHICommandList& directList)> RecordDirectTransition;
        std::vector<std::shared_ptr<void>> KeepAlive;
    };

    bool Initialize(
        RHIDevice& device,
        void* nativeWindow,
        uint32_t width,
        uint32_t height);
    void Shutdown();

    // Returns the command list for recording this frame's draw calls, or
    // nullptr if a GPU synchronization or command-list reset failed.
    RHICommandList* BeginFrame(const float clearColor[4]);

    // Renders into the swapchain back buffer with an explicit depth buffer.
    RHICommandList* BeginFrame(
        const float clearColor[4],
        RHIDescriptorHandle depthStencilOverride,
        float depthClear = 1.0f,
        const FramePrePass& prePass = {});

    // Renders into an explicit offscreen target (used by render tests and
    // screenshot capture). Both RTV and DSV must be valid.
    RHICommandList* BeginFrame(
        const float clearColor[4],
        RHIDescriptorHandle renderTargetOverride,
        RHIDescriptorHandle depthStencilOverride,
        uint32_t widthOverride,
        uint32_t heightOverride,
        float depthClear = 1.0f,
        const FramePrePass& prePass = {});
    void EndFrame();
    bool Resize(uint32_t width, uint32_t height);
    void WaitForGPU();

    // OW-004: retire GPU resources once the fence for this frame plus
    // frameLag frames has completed, without stalling the entire pipeline.
    void DeferRelease(
        Threading::FencedReleaseQueue::ReleaseAction action,
        uint32_t frameLag = kFramesInFlight);
    std::size_t FlushDeferredReleases();
    std::size_t GetDeferredReleaseCount() const;
    uint64_t GetCompletedFenceValue() const { return m_fence ? m_fence->GetCompletedValue() : 0; }
    uint64_t GetCurrentSubmissionFence() const { return m_nextFenceValue; }

    // Submits copy work on the dedicated Copy queue. Returns the copy fence
    // value that Direct work must wait for. FlushAsyncUploads is called
    // automatically at BeginFrame, but may also be invoked explicitly.
    uint64_t AsyncUpload(AsyncUploadRequest request);
    std::size_t FlushAsyncUploads(RHICommandList& directList);
    bool IsAsyncUploadEnabled() const noexcept { return m_copyQueue != nullptr; }
    uint64_t GetCopyFenceValue() const noexcept { return m_nextCopyFence; }
    std::size_t GetPendingAsyncUploadCount() const;

    RHIDevice* GetDevice() const { return m_device; }
    RHISwapChain* GetSwapChain() const { return m_swapChain.get(); }
    RHICommandQueue* GetQueue() const { return m_commandQueue.get(); }
    uint32_t GetWidth() const { return m_swapChain ? m_swapChain->GetWidth() : 0; }
    uint32_t GetHeight() const { return m_swapChain ? m_swapChain->GetHeight() : 0; }
    uint32_t GetFrameCount() const { return m_frameCounter; }
    uint32_t GetCurrentFrameIndex() const { return m_currentFrameIndex; }
    uint32_t GetDebugErrorCount() const { return m_device ? m_device->GetDebugErrorCount() : 0; }
    bool IsInitialized() const { return m_initialized; }

    // Stage 11.4 frame telemetry (timestamp readback is one frame delayed by
    // design so the CPU never stalls waiting for the GPU).
    bool IsGpuTimingEnabled() const { return m_timestampQuery != nullptr; }
    float GetLastGpuFrameTimeMs() const { return m_lastGpuFrameTimeMs; }
    uint32_t GetLastFrameDrawCalls() const { return m_lastFrameDrawCalls; }
    uint64_t GetLastFrameTriangles() const { return m_lastFrameTriangles; }

private:
    struct FrameResource
    {
        std::unique_ptr<RHICommandList> CommandList;
        uint64_t FenceValue = 0;
    };

    void WaitForFence(uint64_t fenceValue);
    RHICommandList* BeginFrameInternal(
        const float clearColor[4],
        RHIDescriptorHandle renderTargetOverride,
        RHIDescriptorHandle depthStencilOverride,
        uint32_t widthOverride,
        uint32_t heightOverride,
        float depthClear,
        const FramePrePass& prePass);

    RHIDevice* m_device = nullptr;
    Threading::FencedReleaseQueue m_releaseQueue;
    std::unique_ptr<RHICommandQueue> m_commandQueue;
    std::unique_ptr<RHICommandQueue> m_copyQueue;
    std::unique_ptr<RHIFence> m_copyFence;
    uint64_t m_nextCopyFence = 1;
    uint64_t m_lastSignaledCopyFence = 0;
    struct CopySlot
    {
        std::unique_ptr<RHICommandList> CommandList;
        uint64_t FenceValue = 0;
    };
    CopySlot m_copySlots[kFramesInFlight];
    uint32_t m_currentCopySlot = 0;
    mutable std::mutex m_uploadMutex;
    std::vector<AsyncUploadRequest> m_pendingUploads;
    std::unique_ptr<RHISwapChain> m_swapChain;
    std::unique_ptr<RHIFence> m_fence;
    FrameResource m_frames[kFramesInFlight];
    uint32_t m_currentFrameIndex = 0;
    uint32_t m_currentBackBufferIndex = 0;
    uint64_t m_nextFenceValue = 1;
    uint32_t m_frameCounter = 0;
    FrameOverlay m_frameOverlay;
    std::unique_ptr<RHITimestampQuery> m_timestampQuery;
    float m_lastGpuFrameTimeMs = 0.0f;
    uint32_t m_lastFrameDrawCalls = 0;
    uint64_t m_lastFrameTriangles = 0;
    bool m_usingOverrideTarget = false;
    bool m_initialized = false;
};

} // namespace Aether::RHI
