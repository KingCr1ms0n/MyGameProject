#pragma once

#include <cstdint>
#include <dxgi1_4.h>
#include <memory>
#include <wrl/client.h>

#include "RHI/D3D12/CommandQueue/D3D12CommandQueue.h"
#include "RHI/D3D12/Descriptor/D3D12DescriptorHeap.h"
#include "RHI/D3D12/Device/D3D12Device.h"
#include "RHI/D3D12/Texture/D3D12Texture.h"
#include "RHI/RHISwapChain.h"

namespace Aether::RHI
{

class D3D12SwapChain final : public RHISwapChain
{
public:
    static constexpr uint32_t kMaxBackBuffers = 3;

    bool Initialize(
        D3D12Device& device,
        D3D12CommandQueue& commandQueue,
        void* nativeWindow,
        uint32_t width,
        uint32_t height,
        uint32_t bufferCount);

    bool Resize(uint32_t width, uint32_t height) override;
    bool Present(uint32_t syncInterval = 1) override;

    uint32_t GetCurrentBackBufferIndex() override;
    RHITexture& GetBackBuffer(uint32_t index) override;
    RHIDescriptorHandle GetBackBufferView(uint32_t index) override;

    uint32_t GetWidth() const override { return m_width; }
    uint32_t GetHeight() const override { return m_height; }
    uint32_t GetBufferCount() const override { return m_bufferCount; }
    RHIFormat GetFormat() const override { return m_format; }

private:
    bool CreateBackBufferViews();
    void ReleaseBackBuffers();

    Microsoft::WRL::ComPtr<IDXGISwapChain3> m_swapChain;
    std::unique_ptr<D3D12DescriptorHeap> m_rtvHeap;
    std::unique_ptr<D3D12Texture> m_backBuffers[kMaxBackBuffers];
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_bufferCount = 0;
    RHIFormat m_format = RHIFormat::R8G8B8A8_UNORM;
};

} // namespace Aether::RHI
