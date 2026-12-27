#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITexture.h"
#include "Renderer/Renderer.h"

namespace Aether::Test
{

struct Pixel
{
    uint8_t R = 0;
    uint8_t G = 0;
    uint8_t B = 0;
    uint8_t A = 0;
};

class PixelImage
{
public:
    PixelImage(std::vector<uint8_t> data, uint32_t rowPitch, uint32_t width, uint32_t height)
        : m_data(std::move(data)), m_rowPitch(rowPitch), m_width(width), m_height(height) {}

    Pixel At(uint32_t x, uint32_t y) const
    {
        const std::size_t offset = static_cast<std::size_t>(y) * m_rowPitch + x * 4;
        return { m_data[offset], m_data[offset + 1], m_data[offset + 2], m_data[offset + 3] };
    }

    uint32_t Width() const { return m_width; }
    uint32_t Height() const { return m_height; }

private:
    std::vector<uint8_t> m_data;
    uint32_t m_rowPitch = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
};

// Offscreen render target + GPU readback helper used to verify actual pixels.
class RenderProbe
{
public:
    RenderProbe(
        RHI::RHIDevice& device, RHI::RHICommandQueue& queue,
        uint32_t width, uint32_t height, const float clearColor[4] = nullptr)
        : m_device(&device), m_queue(&queue), m_width(width), m_height(height)
    {
        m_rowPitch = (width * 4u + 255u) & ~255u;

        RHI::RHITextureDesc colorDesc{};
        colorDesc.Width = width;
        colorDesc.Height = height;
        colorDesc.Format = RHI::RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = RHI::RHITextureUsage::RenderTarget;
        colorDesc.InitialState = RHI::RHIResourceState::RenderTarget;
        if (clearColor)
        {
            std::array<float, 4> optimal{};
            for (uint32_t i = 0; i < 4; ++i) optimal[i] = clearColor[i];
            colorDesc.ClearColor = optimal;
        }
        m_colorTexture = device.CreateTexture(colorDesc);

        RHI::RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = RHI::RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 1;
        m_rtvHeap = device.CreateDescriptorHeap(rtvDesc);

        RHI::RHITextureDesc depthDesc{};
        depthDesc.Width = width;
        depthDesc.Height = height;
        depthDesc.Format = RHI::RHIFormat::D32_FLOAT;
        depthDesc.Usage = RHI::RHITextureUsage::DepthStencil;
        depthDesc.InitialState = RHI::RHIResourceState::DepthWrite;
        m_depthTexture = device.CreateTexture(depthDesc);

        RHI::RHIDescriptorHeapDesc dsvDesc{};
        dsvDesc.Type = RHI::RHIDescriptorHeapType::DSV;
        dsvDesc.Capacity = 1;
        m_dsvHeap = device.CreateDescriptorHeap(dsvDesc);

        RHI::RHIBufferDesc readbackDesc{};
        readbackDesc.SizeInBytes = static_cast<uint64_t>(m_rowPitch) * height;
        readbackDesc.Usage = RHI::RHIBufferUsage::CopyDest | RHI::RHIBufferUsage::Readback;
        readbackDesc.CPUAccessible = true;
        m_readbackBuffer = device.CreateBuffer(readbackDesc);
        m_uploadFence = device.CreateFence();

        m_rtv = m_rtvHeap ? m_rtvHeap->CreateRenderTargetView(*m_colorTexture, 0) : RHI::RHIDescriptorHandle{};
        m_dsv = m_dsvHeap ? m_dsvHeap->CreateDepthStencilView(*m_depthTexture, 0) : RHI::RHIDescriptorHandle{};
    }

    bool IsValid() const
    {
        return m_colorTexture && m_rtvHeap && m_depthTexture && m_dsvHeap &&
               m_readbackBuffer && m_uploadFence && m_rtv.Valid && m_dsv.Valid;
    }

    Renderer::RenderTargetDesc Target() const { return { m_rtv, m_dsv, m_width, m_height }; }

    PixelImage ReadPixels(uint64_t fenceValue)
    {
        auto commandList = m_device->CreateCommandList(RHI::RHICommandQueueType::Direct);
        if (!commandList || !commandList->Reset())
        {
            return { {}, m_rowPitch, m_width, m_height };
        }
        commandList->TransitionBarrier(
            *m_colorTexture, RHI::RHIResourceState::RenderTarget, RHI::RHIResourceState::CopySource);
        commandList->CopyTextureToBuffer(
            *m_colorTexture, *m_readbackBuffer, 0, 0, m_width, m_height);
        commandList->TransitionBarrier(
            *m_colorTexture, RHI::RHIResourceState::CopySource, RHI::RHIResourceState::RenderTarget);
        if (!commandList->Close())
        {
            m_device->FlushDebugMessages();
            return { {}, m_rowPitch, m_width, m_height };
        }

        m_queue->Execute(*commandList);
        m_queue->Signal(*m_uploadFence, fenceValue);
        m_uploadFence->Wait(fenceValue);

        void* mapped = m_readbackBuffer->Map();
        std::vector<uint8_t> pixels;
        if (mapped)
        {
            const auto* bytes = static_cast<const uint8_t*>(mapped);
            pixels.assign(bytes, bytes + static_cast<std::size_t>(m_rowPitch) * m_height);
            m_readbackBuffer->Unmap();
        }
        return { std::move(pixels), m_rowPitch, m_width, m_height };
    }

private:
    RHI::RHIDevice* m_device = nullptr;
    RHI::RHICommandQueue* m_queue = nullptr;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_rowPitch = 0;
    std::unique_ptr<RHI::RHITexture> m_colorTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_rtvHeap;
    std::unique_ptr<RHI::RHITexture> m_depthTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_dsvHeap;
    std::unique_ptr<RHI::RHIBuffer> m_readbackBuffer;
    std::unique_ptr<RHI::RHIFence> m_uploadFence;
    RHI::RHIDescriptorHandle m_rtv;
    RHI::RHIDescriptorHandle m_dsv;
};

inline uint32_t CountDifferentPixels(const PixelImage& a, const PixelImage& b)
{
    uint32_t differences = 0;
    for (uint32_t y = 0; y < a.Height(); ++y)
    {
        for (uint32_t x = 0; x < a.Width(); ++x)
        {
            const Pixel pa = a.At(x, y);
            const Pixel pb = b.At(x, y);
            if (pa.R != pb.R || pa.G != pb.G || pa.B != pb.B)
            {
                ++differences;
            }
        }
    }
    return differences;
}

} // namespace Aether::Test
