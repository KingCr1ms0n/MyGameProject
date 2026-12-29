#include "Renderer/Texture/Texture2D.h"

#include <cstring>
#include <vector>

#include "Core/Logging/Log.h"
#include "Renderer/Optimization/GpuResourcePool.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIContext.h"

namespace Aether::Renderer
{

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

    RHI::RHITextureDesc textureDesc{};
    textureDesc.Width = width;
    textureDesc.Height = height;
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

    const uint32_t rowPitch = (width * 4u + 255u) & ~255u;
    const uint64_t uploadBytes = static_cast<uint64_t>(rowPitch) * height;
    auto upload = GlobalUploadBufferPool().Acquire(device, uploadBytes);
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
    auto* dstBytes = static_cast<uint8_t*>(mapped);
    const uint32_t rowBytes = width * 4u;
    for (uint32_t row = 0; row < height; ++row)
    {
        std::memcpy(dstBytes + static_cast<uint64_t>(row) * rowPitch,
                    rgbaPixels + static_cast<uint64_t>(row) * rowBytes,
                    rowBytes);
    }
    upload->Unmap();

    if (asyncUpload)
    {
        RHI::RHIContext::AsyncUploadRequest request;
        request.RecordCopy = [this, upload, width, height](RHI::RHICommandList& copyList)
        {
            copyList.CopyBufferToTexture(*upload, *m_texture, width, height);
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
    uploadList->CopyBufferToTexture(*upload, *m_texture, width, height);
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
