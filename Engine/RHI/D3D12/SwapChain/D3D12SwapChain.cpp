#include "RHI/D3D12/SwapChain/D3D12SwapChain.h"

#include <dxgi1_6.h>

#include "Core/Logging/Log.h"

namespace Aether::RHI
{

bool D3D12SwapChain::Initialize(
    D3D12Device& device,
    ID3D12CommandQueue* commandQueue,
    HWND hwnd,
    uint32_t width,
    uint32_t height,
    uint32_t bufferCount)
{
    if (!commandQueue || !hwnd || width == 0 || height == 0 ||
        bufferCount == 0 || bufferCount > kMaxBackBuffers)
    {
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = m_format;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = bufferCount;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    desc.Flags = 0;

    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain1;
    // D3D12 requires the presenting CommandQueue, not the ID3D12Device.
    const HRESULT hr = device.GetFactory()->CreateSwapChainForHwnd(
        commandQueue, hwnd, &desc, nullptr, nullptr, &swapChain1);
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CreateSwapChainForHwnd failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }

    if (FAILED(swapChain1.As(&m_swapChain)))
    {
        AETHER_LOG_ERROR("D3D12", "IDXGISwapChain3 is unavailable");
        return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heapDesc.NumDescriptors = bufferCount;
    heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    heapDesc.NodeMask = 0;

    if (FAILED(device.GetDevice()->CreateDescriptorHeap(
            &heapDesc, IID_PPV_ARGS(&m_rtvHeap))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create RTV descriptor heap");
        return false;
    }

    m_rtvDescriptorSize = device.GetDevice()->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    m_width = width;
    m_height = height;
    m_bufferCount = bufferCount;

    if (!CreateRenderTargetViews())
    {
        return false;
    }

    AETHER_LOG_INFO("D3D12", "SwapChain created: ", width, "x", height,
        ", buffers = ", bufferCount);
    return true;
}

bool D3D12SwapChain::CreateRenderTargetViews()
{
    if (!m_swapChain || !m_rtvHeap)
    {
        return false;
    }

    ID3D12Device* device = nullptr;
    m_swapChain->GetDevice(IID_PPV_ARGS(&device));
    if (!device)
    {
        return false;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < m_bufferCount; ++i)
    {
        if (FAILED(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_backBuffers[i]))))
        {
            AETHER_LOG_ERROR("D3D12", "Failed to get swap chain buffer ", i);
            device->Release();
            return false;
        }

        m_rtvHandles[i] = handle;
        device->CreateRenderTargetView(m_backBuffers[i].Get(), nullptr, m_rtvHandles[i]);
        handle.ptr += m_rtvDescriptorSize;
    }

    device->Release();
    return true;
}

void D3D12SwapChain::ReleaseRenderTargets()
{
    for (uint32_t i = 0; i < kMaxBackBuffers; ++i)
    {
        m_backBuffers[i].Reset();
        m_rtvHandles[i] = {};
    }
}

bool D3D12SwapChain::Resize(uint32_t width, uint32_t height)
{
    if (!m_swapChain || width == 0 || height == 0)
    {
        return false;
    }

    if (width == m_width && height == m_height)
    {
        return true;
    }

    // Caller must wait for the GPU before resizing buffers.
    ReleaseRenderTargets();

    const HRESULT hr = m_swapChain->ResizeBuffers(
        m_bufferCount, width, height, m_format, 0);
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "ResizeBuffers failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }

    m_width = width;
    m_height = height;

    if (!CreateRenderTargetViews())
    {
        return false;
    }

    AETHER_LOG_INFO("D3D12", "SwapChain resized: ", width, "x", height);
    return true;
}

bool D3D12SwapChain::Present(uint32_t syncInterval)
{
    const HRESULT hr = m_swapChain->Present(syncInterval, 0);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING)
    {
        return true;
    }
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "Present failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }
    return true;
}

ID3D12Resource* D3D12SwapChain::GetBackBuffer(uint32_t index) const
{
    return index < m_bufferCount ? m_backBuffers[index].Get() : nullptr;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12SwapChain::GetBackBufferView(uint32_t index) const
{
    return index < m_bufferCount ? m_rtvHandles[index] : D3D12_CPU_DESCRIPTOR_HANDLE{};
}

uint32_t D3D12SwapChain::GetCurrentBackBufferIndex() const
{
    return m_swapChain ? m_swapChain->GetCurrentBackBufferIndex() : 0;
}

void D3D12SwapChain::Shutdown()
{
    ReleaseRenderTargets();
    m_rtvHeap.Reset();
    m_swapChain.Reset();
    m_width = 0;
    m_height = 0;
    m_bufferCount = 0;
}

} // namespace Aether::RHI
