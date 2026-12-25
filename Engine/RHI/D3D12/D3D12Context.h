#pragma once

#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

#include "Platform/Windows/Win32Window.h"
#include "RHI/D3D12/Device/D3D12Device.h"
#include "RHI/D3D12/SwapChain/D3D12SwapChain.h"

namespace Aether::RHI
{

class D3D12Context
{
public:
    static constexpr uint32_t kFramesInFlight = 2;

    bool Initialize(const Win32Window& window);
    void Shutdown();

    void BeginFrame(const float clearColor[4]);
    void EndFrame();
    bool Resize(uint32_t width, uint32_t height);
    void WaitForGPU();

    uint32_t GetWidth() const { return m_swapChain.GetWidth(); }
    uint32_t GetHeight() const { return m_swapChain.GetHeight(); }
    uint32_t GetFrameCount() const { return m_frameCounter; }
    uint32_t GetDebugErrorCount() const { return m_debugErrorCount; }
    const D3D12Device& GetDevice() const { return m_device; }
    bool IsInitialized() const { return m_initialized; }

private:
    struct FrameResource
    {
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> CommandAllocator;
        uint64_t FenceValue = 0;
    };

    void WaitForFence(uint64_t fenceValue);

    D3D12Device m_device;
    D3D12SwapChain m_swapChain;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_commandQueue;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_commandList;
    Microsoft::WRL::ComPtr<ID3D12Fence> m_fence;
    HANDLE m_fenceEvent = nullptr;
    FrameResource m_frames[kFramesInFlight];
    uint32_t m_currentFrameIndex = 0;
    uint64_t m_nextFenceValue = 1;
    uint32_t m_frameCounter = 0;
    uint32_t m_debugErrorCount = 0;
    bool m_initialized = false;
};

} // namespace Aether::RHI
