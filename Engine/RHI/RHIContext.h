#pragma once

#include <cstdint>
#include <memory>

#include "RHI/RHIDevice.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIFence.h"
#include "RHI/RHISwapChain.h"

namespace Aether::RHI
{

// Backend-neutral frame orchestration. Upper layers (Application, Renderer)
// use only this class and the RHI interfaces, never concrete backend headers.
class RHIContext
{
public:
    static constexpr uint32_t kFramesInFlight = 2;

    bool Initialize(
        RHIDevice& device,
        void* nativeWindow,
        uint32_t width,
        uint32_t height);
    void Shutdown();

    // Returns the command list for recording this frame's draw calls, or
    // nullptr if a GPU synchronization or command-list reset failed.
    RHICommandList* BeginFrame(const float clearColor[4]);
    void EndFrame();
    bool Resize(uint32_t width, uint32_t height);
    void WaitForGPU();

    RHIDevice* GetDevice() const { return m_device; }
    RHISwapChain* GetSwapChain() const { return m_swapChain.get(); }
    RHICommandQueue* GetQueue() const { return m_commandQueue.get(); }
    uint32_t GetWidth() const { return m_swapChain ? m_swapChain->GetWidth() : 0; }
    uint32_t GetHeight() const { return m_swapChain ? m_swapChain->GetHeight() : 0; }
    uint32_t GetFrameCount() const { return m_frameCounter; }
    uint32_t GetDebugErrorCount() const { return m_device ? m_device->GetDebugErrorCount() : 0; }
    bool IsInitialized() const { return m_initialized; }

private:
    struct FrameResource
    {
        std::unique_ptr<RHICommandList> CommandList;
        uint64_t FenceValue = 0;
    };

    void WaitForFence(uint64_t fenceValue);

    RHIDevice* m_device = nullptr;
    std::unique_ptr<RHICommandQueue> m_commandQueue;
    std::unique_ptr<RHISwapChain> m_swapChain;
    std::unique_ptr<RHIFence> m_fence;
    FrameResource m_frames[kFramesInFlight];
    uint32_t m_currentFrameIndex = 0;
    uint32_t m_currentBackBufferIndex = 0;
    uint64_t m_nextFenceValue = 1;
    uint32_t m_frameCounter = 0;
    bool m_initialized = false;
};

} // namespace Aether::RHI
