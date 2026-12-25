#pragma once

#include <cstdint>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include "RHI/D3D12/Device/D3D12Device.h"

namespace Aether::RHI
{

class D3D12SwapChain
{
public:
    static constexpr uint32_t kMaxBackBuffers = 3;

    bool Initialize(
        D3D12Device& device,
        ID3D12CommandQueue* commandQueue,
        HWND hwnd,
        uint32_t width,
        uint32_t height,
        uint32_t bufferCount);
    void Shutdown();
    bool Resize(uint32_t width, uint32_t height);
    bool Present(uint32_t syncInterval = 1);

    ID3D12Resource* GetBackBuffer(uint32_t index) const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetBackBufferView(uint32_t index) const;
    uint32_t GetCurrentBackBufferIndex() const;

    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    DXGI_FORMAT GetFormat() const { return m_format; }
    uint32_t GetBufferCount() const { return m_bufferCount; }

private:
    bool CreateRenderTargetViews();
    void ReleaseRenderTargets();

    Microsoft::WRL::ComPtr<IDXGISwapChain3> m_swapChain;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_backBuffers[kMaxBackBuffers];
    D3D12_CPU_DESCRIPTOR_HANDLE m_rtvHandles[kMaxBackBuffers]{};
    uint32_t m_rtvDescriptorSize = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_bufferCount = 0;
    DXGI_FORMAT m_format = DXGI_FORMAT_R8G8B8A8_UNORM;
};

} // namespace Aether::RHI
