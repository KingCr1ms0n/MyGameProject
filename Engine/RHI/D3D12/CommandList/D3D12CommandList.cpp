#include "RHI/D3D12/CommandList/D3D12CommandList.h"

#include "Core/Logging/Log.h"
#include "RHI/D3D12/Buffer/D3D12Buffer.h"
#include "RHI/D3D12/D3D12Compat.h"
#include "RHI/D3D12/D3D12ResourceAdapter.h"
#include "RHI/D3D12/Descriptor/D3D12DescriptorHeap.h"
#include "RHI/D3D12/Pipeline/D3D12Pipeline.h"
#include "RHI/D3D12/Texture/D3D12Texture.h"

namespace Aether::RHI
{

namespace
{

uint32_t GetBytesPerPixel(RHIFormat format)
{
    switch (format)
    {
    case RHIFormat::R8G8B8A8_UNORM:
    case RHIFormat::R8G8B8A8_UNORM_SRGB:
    case RHIFormat::R32_UINT:
    case RHIFormat::D32_FLOAT:
        return 4u;
    case RHIFormat::R16G16B16A16_FLOAT:
    case RHIFormat::R32G32_FLOAT:
        return 8u;
    case RHIFormat::R32G32B32_FLOAT:
        return 12u;
    case RHIFormat::R32G32B32A32_FLOAT:
        return 16u;
    case RHIFormat::R16_UINT:
        return 2u;
    default:
        return 0u;
    }
}

} // namespace

bool D3D12CommandList::Initialize(ID3D12Device* device, RHICommandQueueType type)
{
    if (!device)
    {
        return false;
    }

    m_type = type;
    const D3D12_COMMAND_LIST_TYPE nativeType = D3D12Compat::ToCommandListType(type);

    if (FAILED(device->CreateCommandAllocator(
            nativeType, IID_PPV_ARGS(&m_allocator))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create command allocator");
        return false;
    }

    if (FAILED(device->CreateCommandList(
            0, nativeType, m_allocator.Get(), nullptr, IID_PPV_ARGS(&m_list))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create command list");
        return false;
    }

    m_list.As(&m_list4);

    D3D12_COMMAND_SIGNATURE_DESC signatureDesc{};
    signatureDesc.ByteStride = sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);
    signatureDesc.NumArgumentDescs = 1;
    D3D12_INDIRECT_ARGUMENT_DESC argDesc{};
    argDesc.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
    signatureDesc.pArgumentDescs = &argDesc;
    if (FAILED(device->CreateCommandSignature(
            &signatureDesc, nullptr, IID_PPV_ARGS(&m_indirectDrawSignature))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create DrawIndexed command signature");
        return false;
    }

    // A newly created command list starts open; close it so Reset() works.
    if (FAILED(m_list->Close()))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to close initial command list");
        return false;
    }
    return true;
}

bool D3D12CommandList::Reset()
{
    if (FAILED(m_allocator->Reset()))
    {
        AETHER_LOG_ERROR("D3D12", "CommandAllocator::Reset failed");
        return false;
    }

    if (FAILED(m_list->Reset(m_allocator.Get(), nullptr)))
    {
        AETHER_LOG_ERROR("D3D12", "CommandList::Reset failed");
        return false;
    }
    return true;
}

bool D3D12CommandList::Close()
{
    const HRESULT hr = m_list->Close();
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CommandList::Close failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }
    return true;
}

void D3D12CommandList::TransitionBarrier(
    RHIResource& resource, RHIResourceState before, RHIResourceState after)
{
    auto* adapter = dynamic_cast<D3D12ResourceAdapter*>(&resource);
    if (!adapter)
    {
        AETHER_LOG_ERROR("D3D12", "TransitionBarrier received a non-D3D12 resource");
        return;
    }

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = adapter->GetNativeResource();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12Compat::ToResourceState(before);
    barrier.Transition.StateAfter = D3D12Compat::ToResourceState(after);
    m_list->ResourceBarrier(1, &barrier);
}

void D3D12CommandList::UavBarrier(RHIResource* resource)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    if (resource)
    {
        auto* adapter = dynamic_cast<D3D12ResourceAdapter*>(resource);
        if (adapter)
        {
            barrier.UAV.pResource = adapter->GetNativeResource();
        }
    }
    m_list->ResourceBarrier(1, &barrier);
}

void D3D12CommandList::ClearRenderTarget(RHIDescriptorHandle rtv, const float color[4])
{
    m_list->ClearRenderTargetView(D3D12Compat::ToCPUHandle(rtv), color, 0, nullptr);
}

void D3D12CommandList::ClearDepthStencil(
    RHIDescriptorHandle dsv, float depth, uint8_t stencil)
{
    m_list->ClearDepthStencilView(
        D3D12Compat::ToCPUHandle(dsv), D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL,
        depth, stencil, 0, nullptr);
}

void D3D12CommandList::SetRenderTarget(
    RHIDescriptorHandle rtv, RHIDescriptorHandle dsv)
{
    SetRenderTargets(rtv.Valid ? std::vector<RHIDescriptorHandle>{ rtv }
                               : std::vector<RHIDescriptorHandle>{}, dsv);
}

void D3D12CommandList::SetRenderTargets(
    const std::vector<RHIDescriptorHandle>& rtvs, RHIDescriptorHandle dsv)
{
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> rtvHandles;
    rtvHandles.reserve(rtvs.size());
    for (const RHIDescriptorHandle& rtv : rtvs)
    {
        if (rtv.Valid)
        {
            rtvHandles.push_back(D3D12Compat::ToCPUHandle(rtv));
        }
    }
    const D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = dsv.Valid
        ? D3D12Compat::ToCPUHandle(dsv)
        : D3D12_CPU_DESCRIPTOR_HANDLE{};
    m_list->OMSetRenderTargets(
        static_cast<UINT>(rtvHandles.size()),
        rtvHandles.empty() ? nullptr : rtvHandles.data(),
        FALSE, dsv.Valid ? &dsvHandle : nullptr);
}

void D3D12CommandList::SetViewport(
    float x, float y, float width, float height, float minDepth, float maxDepth)
{
    D3D12_VIEWPORT viewport{};
    viewport.TopLeftX = x;
    viewport.TopLeftY = y;
    viewport.Width = width;
    viewport.Height = height;
    viewport.MinDepth = minDepth;
    viewport.MaxDepth = maxDepth;
    m_list->RSSetViewports(1, &viewport);
}

void D3D12CommandList::SetScissorRect(
    int32_t left, int32_t top, int32_t right, int32_t bottom)
{
    D3D12_RECT rect{};
    rect.left = left;
    rect.top = top;
    rect.right = right;
    rect.bottom = bottom;
    m_list->RSSetScissorRects(1, &rect);
}

void D3D12CommandList::SetPipelineState(RHIPipelineState& pipelineState)
{
    auto& native = static_cast<D3D12PipelineState&>(pipelineState);
    m_list->SetPipelineState(native.GetNativePipelineState());
    m_list->IASetPrimitiveTopology(D3D12Compat::ToPrimitiveTopology(native.GetTopology()));
    RecordTopology(native.GetTopology());
    m_vertexStrideInBytes = native.GetVertexStrideInBytes();
}

void D3D12CommandList::SetRootSignature(RHIRootSignature& rootSignature)
{
    auto& native = static_cast<D3D12RootSignature&>(rootSignature);
    m_list->SetGraphicsRootSignature(native.GetNativeRootSignature());
}

void D3D12CommandList::SetDescriptorHeap(RHIDescriptorHeap& heap, uint32_t slot)
{
    auto& native = static_cast<D3D12DescriptorHeap&>(heap);
    ID3D12DescriptorHeap* heaps[] = { native.GetNativeHeap() };
    if (slot == 0 && native.GetNativeType() == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)
    {
        m_list->SetDescriptorHeaps(1, heaps);
    }
    else if (slot == 1 && native.GetNativeType() == D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)
    {
        m_list->SetDescriptorHeaps(1, heaps);
    }
    else
    {
        AETHER_LOG_ERROR("D3D12", "Unsupported descriptor heap slot/type combination");
    }
}

void D3D12CommandList::SetVertexBuffer(uint32_t slot, RHIBuffer& buffer, uint64_t offset)
{
    auto& native = static_cast<D3D12Buffer&>(buffer);
    D3D12_VERTEX_BUFFER_VIEW view{};
    view.BufferLocation = native.GetNativeResource()->GetGPUVirtualAddress() + offset;
    view.SizeInBytes = static_cast<UINT>(native.GetSizeInBytes() - offset);
    view.StrideInBytes = m_vertexStrideInBytes;
    m_list->IASetVertexBuffers(slot, 1, &view);
}

void D3D12CommandList::SetIndexBuffer(
    RHIBuffer& buffer, uint64_t offset, RHIFormat indexFormat)
{
    auto& native = static_cast<D3D12Buffer&>(buffer);
    D3D12_INDEX_BUFFER_VIEW view{};
    view.BufferLocation = native.GetNativeResource()->GetGPUVirtualAddress() + offset;
    view.SizeInBytes = static_cast<UINT>(native.GetSizeInBytes() - offset);
    view.Format = indexFormat == RHIFormat::R16_UINT
        ? DXGI_FORMAT_R16_UINT
        : DXGI_FORMAT_R32_UINT;
    m_list->IASetIndexBuffer(&view);
}

void D3D12CommandList::SetGraphicsRootConstantBuffer(
    uint32_t parameterIndex, RHIBuffer& buffer, uint64_t offset)
{
    auto& native = static_cast<D3D12Buffer&>(buffer);
    m_list->SetGraphicsRootConstantBufferView(
        parameterIndex,
        native.GetNativeResource()->GetGPUVirtualAddress() + offset);
}

void D3D12CommandList::SetGraphicsRootDescriptorTable(
    uint32_t parameterIndex, RHIDescriptorHeap& heap, uint32_t descriptorOffset)
{
    auto& native = static_cast<D3D12DescriptorHeap&>(heap);
    const RHIDescriptorHandle handle = native.GetGPUHandle(descriptorOffset);
    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle{};
    gpuHandle.ptr = handle.GPUHandle;
    m_list->SetGraphicsRootDescriptorTable(parameterIndex, gpuHandle);
}

void D3D12CommandList::SetComputePipelineState(RHIPipelineState& pipelineState)
{
    auto& native = static_cast<D3D12PipelineState&>(pipelineState);
    m_list->SetPipelineState(native.GetNativePipelineState());
}

void D3D12CommandList::SetComputeRootSignature(RHIRootSignature& rootSignature)
{
    auto& native = static_cast<D3D12RootSignature&>(rootSignature);
    m_list->SetComputeRootSignature(native.GetNativeRootSignature());
}

void D3D12CommandList::SetComputeRootConstantBuffer(
    uint32_t parameterIndex, RHIBuffer& buffer, uint64_t offset)
{
    auto& native = static_cast<D3D12Buffer&>(buffer);
    m_list->SetComputeRootConstantBufferView(
        parameterIndex,
        native.GetNativeResource()->GetGPUVirtualAddress() + offset);
}

void D3D12CommandList::SetComputeRootDescriptorTable(
    uint32_t parameterIndex, RHIDescriptorHeap& heap, uint32_t descriptorOffset)
{
    auto& native = static_cast<D3D12DescriptorHeap&>(heap);
    const RHIDescriptorHandle handle = native.GetGPUHandle(descriptorOffset);
    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle{};
    gpuHandle.ptr = handle.GPUHandle;
    m_list->SetComputeRootDescriptorTable(parameterIndex, gpuHandle);
}

void D3D12CommandList::DispatchCompute(
    uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ)
{
    m_list->Dispatch(groupsX, groupsY, groupsZ);
}

void D3D12CommandList::ExecuteIndirectDrawIndexed(
    RHIBuffer& commandBuffer, uint64_t commandOffset,
    uint32_t maxCommandCount, RHIBuffer* countBuffer, uint64_t countOffset)
{
    auto& commands = static_cast<D3D12Buffer&>(commandBuffer);
    ID3D12Resource* nativeCount = countBuffer
        ? static_cast<D3D12Buffer&>(*countBuffer).GetNativeResource()
        : nullptr;
    m_list->ExecuteIndirect(
        m_indirectDrawSignature.Get(), maxCommandCount,
        commands.GetNativeResource(), commandOffset,
        nativeCount, countOffset);
}

void D3D12CommandList::Draw(
    uint32_t vertexCount, uint32_t instanceCount,
    uint32_t firstVertex, uint32_t firstInstance)
{
    m_list->DrawInstanced(vertexCount, instanceCount, firstVertex, firstInstance);
    RecordDraw(vertexCount, instanceCount);
}

void D3D12CommandList::DrawIndexed(
    uint32_t indexCount, uint32_t instanceCount,
    uint32_t firstIndex, int32_t baseVertex, uint32_t firstInstance)
{
    m_list->DrawIndexedInstanced(
        indexCount, instanceCount, firstIndex, baseVertex, firstInstance);
    RecordDraw(indexCount, instanceCount);
}

void D3D12CommandList::CopyBuffer(
    RHIBuffer& destination, uint64_t destinationOffset,
    const RHIBuffer& source, uint64_t sourceOffset,
    uint64_t sizeInBytes)
{
    auto& dst = static_cast<D3D12Buffer&>(destination);
    auto& src = static_cast<const D3D12Buffer&>(source);
    m_list->CopyBufferRegion(
        dst.GetNativeResource(), destinationOffset,
        src.GetNativeResource(), sourceOffset, sizeInBytes);
}

void D3D12CommandList::CopyBufferToTexture(
    const RHIBuffer& source, RHITexture& destination,
    uint32_t width, uint32_t height,
    uint32_t subresourceIndex,
    uint64_t sourceOffset,
    RHIFormat sourceFormat)
{
    auto& src = static_cast<const D3D12Buffer&>(source);
    auto& dst = static_cast<D3D12Texture&>(destination);

    const DXGI_FORMAT format = D3D12Compat::ToDXGI(sourceFormat);
    const uint32_t bytesPerPixel = sourceFormat == RHIFormat::R16G16B16A16_FLOAT
        ? 8u : (sourceFormat == RHIFormat::R8G8B8A8_UNORM ||
                sourceFormat == RHIFormat::R8G8B8A8_UNORM_SRGB ? 4u : 0u);
    if (format == DXGI_FORMAT_UNKNOWN || bytesPerPixel == 0 ||
        width == 0 || height == 0 ||
        width > dst.GetWidth() || height > dst.GetHeight() ||
        subresourceIndex >=
            static_cast<uint32_t>(dst.GetArraySize()) * static_cast<uint32_t>(dst.GetMipLevels()))
    {
        AETHER_LOG_ERROR("D3D12", "CopyBufferToTexture received an invalid region");
        return;
    }

    const UINT rowPitch = (width * bytesPerPixel + 255u) & ~255u;
    const uint64_t requiredBytes = static_cast<uint64_t>(rowPitch) * height;
    if (sourceOffset > src.GetSizeInBytes() ||
        src.GetSizeInBytes() - sourceOffset < requiredBytes)
    {
        AETHER_LOG_ERROR("D3D12", "CopyBufferToTexture source buffer is too small");
        return;
    }

    D3D12_TEXTURE_COPY_LOCATION sourceLocation{};
    sourceLocation.pResource = src.GetNativeResource();
    sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    sourceLocation.PlacedFootprint.Offset = sourceOffset;
    sourceLocation.PlacedFootprint.Footprint.Format = format;
    sourceLocation.PlacedFootprint.Footprint.Width = width;
    sourceLocation.PlacedFootprint.Footprint.Height = height;
    sourceLocation.PlacedFootprint.Footprint.Depth = 1;
    sourceLocation.PlacedFootprint.Footprint.RowPitch = rowPitch;

    D3D12_TEXTURE_COPY_LOCATION destinationLocation{};
    destinationLocation.pResource = dst.GetNativeResource();
    destinationLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    destinationLocation.SubresourceIndex = subresourceIndex;

    m_list->CopyTextureRegion(&destinationLocation, 0, 0, 0, &sourceLocation, nullptr);
}

void D3D12CommandList::CopyTextureToBuffer(
    RHITexture& texture, RHIBuffer& destination,
    uint32_t sourceX, uint32_t sourceY,
    uint32_t width, uint32_t height,
    uint32_t subresourceIndex)
{
    auto& src = static_cast<D3D12Texture&>(texture);
    auto& dst = static_cast<D3D12Buffer&>(destination);

    const uint32_t subresourceCount =
        static_cast<uint32_t>(src.GetArraySize()) *
        static_cast<uint32_t>(src.GetMipLevels());
    if (width == 0 || height == 0 ||
        sourceX + width > src.GetWidth() ||
        sourceY + height > src.GetHeight() ||
        subresourceIndex >= subresourceCount)
    {
        AETHER_LOG_ERROR("D3D12", "CopyTextureToBuffer received an invalid region");
        return;
    }

    const DXGI_FORMAT format = D3D12Compat::ToDXGI(src.GetFormat());
    const uint32_t bytesPerPixel = GetBytesPerPixel(src.GetFormat());
    if (format == DXGI_FORMAT_UNKNOWN || bytesPerPixel == 0u)
    {
        AETHER_LOG_ERROR("D3D12", "CopyTextureToBuffer unsupported texture format");
        return;
    }

    const UINT rowPitch = (width * bytesPerPixel + 255u) & ~255u;
    if (dst.GetSizeInBytes() < static_cast<uint64_t>(rowPitch) * height)
    {
        AETHER_LOG_ERROR("D3D12", "CopyTextureToBuffer destination buffer is too small");
        return;
    }

    D3D12_TEXTURE_COPY_LOCATION sourceLocation{};
    sourceLocation.pResource = src.GetNativeResource();
    sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    sourceLocation.SubresourceIndex = subresourceIndex;

    D3D12_TEXTURE_COPY_LOCATION destinationLocation{};
    destinationLocation.pResource = dst.GetNativeResource();
    destinationLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destinationLocation.PlacedFootprint.Offset = 0;
    destinationLocation.PlacedFootprint.Footprint.Format = format;
    destinationLocation.PlacedFootprint.Footprint.Width = width;
    destinationLocation.PlacedFootprint.Footprint.Height = height;
    destinationLocation.PlacedFootprint.Footprint.Depth = 1;
    destinationLocation.PlacedFootprint.Footprint.RowPitch = rowPitch;

    D3D12_BOX box{};
    box.left = sourceX;
    box.top = sourceY;
    box.front = 0;
    box.right = sourceX + width;
    box.bottom = sourceY + height;
    box.back = 1;

    m_list->CopyTextureRegion(&destinationLocation, 0, 0, 0, &sourceLocation, &box);
}

} // namespace Aether::RHI
