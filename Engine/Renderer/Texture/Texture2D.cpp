#include "Renderer/Texture/Texture2D.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "Core/Logging/Log.h"
#include "Renderer/Optimization/GpuResourcePool.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIContext.h"

namespace Aether::Renderer
{

namespace
{

struct MipSlice
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint64_t OffsetInBytes = 0;
    uint64_t RowPitch = 0;
};

float SrgbToLinear(uint8_t value) noexcept
{
    const float c = static_cast<float>(value) / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

uint8_t LinearToSrgb(float linear) noexcept
{
    const float c = std::clamp(linear, 0.0f, 1.0f);
    const float s = c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::clamp(s * 255.0f + 0.5f, 0.0f, 255.0f));
}

// Builds a complete box-filtered mip chain in a single upload buffer. sRGB maps
// are downsampled in linear light so mip levels do not darken with distance;
// linear data maps (normal / metallic-roughness / AO) are filtered directly.
std::vector<MipSlice> BuildMipChain(
    uint32_t width, uint32_t height, const uint8_t* rgbaPixels,
    std::vector<uint8_t>& uploadBytes, bool srgb)
{
    std::vector<MipSlice> slices;
    uint32_t w = width;
    uint32_t h = height;
    std::vector<uint8_t> previous(
        rgbaPixels, rgbaPixels + static_cast<std::size_t>(w) * h * 4);
    uploadBytes.clear();

    while (true)
    {
        const uint64_t rowPitch = (static_cast<uint64_t>(w) * 4u + 255u) & ~255u;
        const uint64_t sliceBytes = rowPitch * h;
        MipSlice slice{ w, h, uploadBytes.size(), rowPitch };
        uploadBytes.resize(static_cast<std::size_t>(uploadBytes.size() + sliceBytes), 0);
        for (uint32_t row = 0; row < h; ++row)
        {
            std::memcpy(uploadBytes.data() + slice.OffsetInBytes +
                            static_cast<uint64_t>(row) * rowPitch,
                        previous.data() + static_cast<std::size_t>(row) * w * 4,
                        static_cast<std::size_t>(w) * 4);
        }
        slices.push_back(slice);
        if (w == 1 && h == 1)
        {
            break;
        }
        const uint32_t nextW = std::max(1u, w / 2u);
        const uint32_t nextH = std::max(1u, h / 2u);
        std::vector<uint8_t> next(static_cast<std::size_t>(nextW) * nextH * 4, 0);
        for (uint32_t y = 0; y < nextH; ++y)
        {
            for (uint32_t x = 0; x < nextW; ++x)
            {
                for (uint32_t c = 0; c < 4; ++c)
                {
                    float sum = 0.0f;
                    for (uint32_t dy = 0; dy < 2; ++dy)
                    {
                        const uint32_t sy = std::min(y * 2u + dy, h - 1u);
                        for (uint32_t dx = 0; dx < 2; ++dx)
                        {
                            const uint32_t sx = std::min(x * 2u + dx, w - 1u);
                            const uint8_t v = previous[(
                                static_cast<std::size_t>(sy) * w + sx) * 4 + c];
                            sum += srgb && c < 3 ? SrgbToLinear(v) : static_cast<float>(v);
                        }
                    }
                    const float avg = sum * 0.25f;
                    const uint8_t out = srgb && c < 3
                        ? LinearToSrgb(avg)
                        : static_cast<uint8_t>(std::clamp(avg + 0.5f, 0.0f, 255.0f));
                    next[(static_cast<std::size_t>(y) * nextW + x) * 4 + c] = out;
                }
            }
        }
        previous = std::move(next);
        w = nextW;
        h = nextH;
    }
    return slices;
}

} // namespace

bool Texture2D::Initialize(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    uint32_t width,
    uint32_t height,
    const uint8_t* rgbaPixels,
    uint64_t pixelByteCount,
    const char* debugName,
    RHI::RHIContext* context,
    bool srgb)
{
    Shutdown();
    const bool asyncUpload = context != nullptr && context->IsAsyncUploadEnabled();
    if (width == 0 || height == 0 || !rgbaPixels ||
        pixelByteCount < static_cast<uint64_t>(width) * height * 4)
    {
        return false;
    }

    std::vector<uint8_t> uploadBytes;
    const std::vector<MipSlice> mips =
        BuildMipChain(width, height, rgbaPixels, uploadBytes, srgb);

    RHI::RHITextureDesc textureDesc{};
    textureDesc.Width = width;
    textureDesc.Height = height;
    textureDesc.MipLevels = static_cast<uint16_t>(mips.size());
    textureDesc.Format = srgb
        ? RHI::RHIFormat::R8G8B8A8_UNORM_SRGB
        : RHI::RHIFormat::R8G8B8A8_UNORM;
    textureDesc.Usage = RHI::RHITextureUsage::ShaderResource |
                        RHI::RHITextureUsage::CopyDest;
    // Cross-queue copy requires COMMON layout on the Copy queue; the Direct
    // queue transitions the texture to ShaderResource after the copy fence.
    textureDesc.InitialState = asyncUpload
        ? RHI::RHIResourceState::Common
        : RHI::RHIResourceState::ShaderResource;
    textureDesc.DebugName = debugName;
    m_texture = device.CreateTexture(textureDesc);

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    heapDesc.Capacity = 1;
    heapDesc.ShaderVisible = true;
    m_srvHeap = device.CreateDescriptorHeap(heapDesc);

    if (!m_texture || !m_srvHeap)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to allocate texture resources");
        Shutdown();
        return false;
    }
    m_srv = m_srvHeap->CreateShaderResourceView(*m_texture, 0);
    if (!m_srv.Valid)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create texture SRV");
        Shutdown();
        return false;
    }

    auto upload = GlobalUploadBufferPool().Acquire(device, uploadBytes.size());
    auto uploadList = device.CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!upload || !uploadList)
    {
        Shutdown();
        return false;
    }

    void* mapped = upload->Map();
    if (!mapped)
    {
        Shutdown();
        return false;
    }
    std::memcpy(mapped, uploadBytes.data(), uploadBytes.size());
    upload->Unmap();

    if (asyncUpload)
    {
        RHI::RHIContext::AsyncUploadRequest request;
        request.RecordCopy = [this, upload, mips](RHI::RHICommandList& copyList)
        {
            for (uint32_t i = 0; i < static_cast<uint32_t>(mips.size()); ++i)
            {
                copyList.CopyBufferToTexture(
                    *upload, *m_texture, mips[i].Width, mips[i].Height,
                    i, mips[i].OffsetInBytes);
            }
        };
        request.RecordDirectTransition = [this](RHI::RHICommandList& directList)
        {
            directList.TransitionBarrier(
                *m_texture,
                RHI::RHIResourceState::Common,
                RHI::RHIResourceState::ShaderResource);
        };
        request.KeepAlive.push_back(upload);
        context->AsyncUpload(std::move(request));
        return true;
    }

    if (!uploadList->Reset())
    {
        Shutdown();
        return false;
    }
    uploadList->TransitionBarrier(
        *m_texture,
        RHI::RHIResourceState::ShaderResource,
        RHI::RHIResourceState::CopyDest);
    for (uint32_t i = 0; i < static_cast<uint32_t>(mips.size()); ++i)
    {
        uploadList->CopyBufferToTexture(
            *upload, *m_texture, mips[i].Width, mips[i].Height,
            i, mips[i].OffsetInBytes);
    }
    uploadList->TransitionBarrier(
        *m_texture,
        RHI::RHIResourceState::CopyDest,
        RHI::RHIResourceState::ShaderResource);
    if (!uploadList->Close())
    {
        Shutdown();
        return false;
    }

    const uint64_t fenceValue = fence.GetCompletedValue() + 1;
    queue.Execute(*uploadList);
    queue.Signal(fence, fenceValue);
    if (!fence.Wait(fenceValue))
    {
        AETHER_LOG_ERROR("Renderer", "Texture upload fence wait failed");
        Shutdown();
        return false;
    }
    return true;
}

void Texture2D::Shutdown()
{
    m_srv = {};
    m_srvHeap.reset();
    m_texture.reset();
}

} // namespace Aether::Renderer
