#include "RHI/D3D12/SwapChain/D3D12SwapChain.h"

#include <dxgi1_6.h>

#include "Core/Logging/Log.h"
#include "RHI/D3D12/D3D12Compat.h"

namespace Aether::RHI
{

bool D3D12SwapChain::Initialize(
    D3D12Device& device,
    D3D12CommandQueue& commandQueue,
    void* nativeWindow,
    uint32_t width,
    uint32_t height,
    uint32_t bufferCount)
{
    const HWND hwnd = static_cast<HWND>(nativeWindow);
    if (!hwnd || width == 0 || height == 0 ||
        bufferCount == 0 || bufferCount > kMaxBackBuffers)
    {
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = D3D12Compat::ToDXGI(m_format);
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = bufferCount;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    desc.Flags = 0;

    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain1;
    // D3D12 requires the presenting CommandQueue, not the ID3D12Device.
    const HRESULT hr = device.GetNativeFactory()->CreateSwapChainForHwnd(
        commandQueue.GetNativeQueue(), hwnd, &desc, nullptr, nullptr, &swapChain1);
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

    m_rtvHeap = std::make_unique<D3D12DescriptorHeap>();
    RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHIDescriptorHeapType::RTV;
    heapDesc.Capacity = bufferCount;
    heapDesc.ShaderVisible = false;
    if (!m_rtvHeap->Initialize(device.GetNativeDevice(), heapDesc))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create RTV descriptor heap");
        return false;
    }

    m_width = width;
    m_height = height;
    m_bufferCount = bufferCount;

    if (!CreateBackBufferViews())
    {
        return false;
    }

    AETHER_LOG_INFO("D3D12", "SwapChain created: ", width, "x", height,
        ", buffers = ", bufferCount);
    return true;
}

bool D3D12SwapChain::CreateBackBufferViews()
{
    if (!m_swapChain || !m_rtvHeap)
    {
        return false;
    }

    for (uint32_t i = 0; i < m_bufferCount; ++i)
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
        if (FAILED(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&buffer))))
        {
            AETHER_LOG_ERROR("D3D12", "Failed to get swap chain buffer ", i);
            ReleaseBackBuffers();
            return false;
        }

        RHITextureDesc textureDesc{};
        textureDesc.Width = m_width;
        textureDesc.Height = m_height;
        textureDesc.Format = m_format;
        textureDesc.Usage = RHITextureUsage::RenderTarget;
        textureDesc.InitialState = RHIResourceState::Present;

        auto texture = std::make_unique<D3D12Texture>();
        if (!texture->InitializeFromResource(buffer, textureDesc))
        {
            ReleaseBackBuffers();
            return false;
        }

        if (!m_rtvHeap->CreateRenderTargetView(*texture, i).Valid)
        {
            ReleaseBackBuffers();
            return false;
        }
        m_backBuffers[i] = std::move(texture);
    }
    return true;
}

void D3D12SwapChain::ReleaseBackBuffers()
{
    for (uint32_t i = 0; i < kMaxBackBuffers; ++i)
    {
        m_backBuffers[i].reset();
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
    ReleaseBackBuffers();

    const HRESULT hr = m_swapChain->ResizeBuffers(
        m_bufferCount, width, height, D3D12Compat::ToDXGI(m_format), 0);
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "ResizeBuffers failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }

    m_width = width;
    m_height = height;

    if (!CreateBackBufferViews())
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

uint32_t D3D12SwapChain::GetCurrentBackBufferIndex()
{
    return m_swapChain ? m_swapChain->GetCurrentBackBufferIndex() : 0;
}

RHITexture& D3D12SwapChain::GetBackBuffer(uint32_t index)
{
    static D3D12Texture nullTexture;
    return index < m_bufferCount && m_backBuffers[index]
        ? *m_backBuffers[index]
        : nullTexture;
}

RHIDescriptorHandle D3D12SwapChain::GetBackBufferView(uint32_t index)
{
    return index < m_bufferCount && m_rtvHeap
        ? m_rtvHeap->GetCPUHandle(index)
        : RHIDescriptorHandle{};
}

} // namespace Aether::RHI
