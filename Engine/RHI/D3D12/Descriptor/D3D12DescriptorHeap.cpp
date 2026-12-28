#include "RHI/D3D12/Descriptor/D3D12DescriptorHeap.h"

#include <algorithm>

#include "Core/Logging/Log.h"
#include "RHI/D3D12/Buffer/D3D12Buffer.h"
#include "RHI/D3D12/D3D12Compat.h"
#include "RHI/D3D12/Texture/D3D12Texture.h"

namespace Aether::RHI
{

bool D3D12DescriptorHeap::Initialize(
    ID3D12Device* device, const RHIDescriptorHeapDesc& desc)
{
    if (!device || desc.Capacity == 0)
    {
        return false;
    }

    m_publicType = desc.Type;
    m_nativeType = D3D12Compat::ToHeapType(desc.Type);
    m_capacity = desc.Capacity;
    m_shaderVisible = desc.ShaderVisible;

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
    heapDesc.Type = m_nativeType;
    heapDesc.NumDescriptors = desc.Capacity;
    heapDesc.Flags = desc.ShaderVisible
        ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE
        : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    heapDesc.NodeMask = 0;

    if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_heap))))
    {
        AETHER_LOG_ERROR("D3D12", "CreateDescriptorHeap failed");
        return false;
    }

    m_descriptorSize = device->GetDescriptorHandleIncrementSize(m_nativeType);
    m_cpuBase = m_heap->GetCPUDescriptorHandleForHeapStart();
    m_gpuBase = m_shaderVisible
        ? m_heap->GetGPUDescriptorHandleForHeapStart()
        : D3D12_GPU_DESCRIPTOR_HANDLE{};
    return true;
}

RHIDescriptorHandle D3D12DescriptorHeap::MakeHandle(uint32_t index) const
{
    if (!m_heap || index >= m_capacity)
    {
        return {};
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    cpu.ptr = m_cpuBase.ptr + static_cast<SIZE_T>(index) * m_descriptorSize;

    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
    if (m_shaderVisible)
    {
        gpu.ptr = m_gpuBase.ptr + static_cast<UINT64>(index) * m_descriptorSize;
    }

    return D3D12Compat::ToPublicHandle(cpu, gpu, index);
}

RHIDescriptorHandle D3D12DescriptorHeap::GetCPUHandle(uint32_t index) const
{
    return MakeHandle(index);
}

RHIDescriptorHandle D3D12DescriptorHeap::GetGPUHandle(uint32_t index) const
{
    RHIDescriptorHandle handle = MakeHandle(index);
    if (!m_shaderVisible)
    {
        handle.GPUHandle = 0;
    }
    return handle;
}

RHIDescriptorHandle D3D12DescriptorHeap::CreateRenderTargetView(
    RHITexture& texture, uint32_t index, uint32_t mipLevel, uint32_t arrayIndex)
{
    const RHIDescriptorHandle handle = MakeHandle(index);
    if (!handle.Valid || mipLevel >= texture.GetMipLevels() ||
        arrayIndex >= texture.GetArraySize())
    {
        return {};
    }

    auto& native = static_cast<D3D12Texture&>(texture);
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_heap->GetDevice(IID_PPV_ARGS(&device))))
    {
        return {};
    }

    D3D12_RENDER_TARGET_VIEW_DESC viewDesc{};
    viewDesc.Format = D3D12Compat::ToDXGI(texture.GetFormat());
    // Cube faces are addressable as a 6-element Texture2DArray in D3D12.
    viewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
    viewDesc.Texture2DArray.MipSlice = mipLevel;
    viewDesc.Texture2DArray.FirstArraySlice = arrayIndex;
    viewDesc.Texture2DArray.ArraySize = 1;
    device->CreateRenderTargetView(
        native.GetNativeResource(), &viewDesc, D3D12Compat::ToCPUHandle(handle));
    return handle;
}

RHIDescriptorHandle D3D12DescriptorHeap::CreateDepthStencilView(
    RHITexture& texture, uint32_t index, uint32_t arrayIndex)
{
    const RHIDescriptorHandle handle = MakeHandle(index);
    if (!handle.Valid || arrayIndex >= texture.GetArraySize())
    {
        return {};
    }

    auto& native = static_cast<D3D12Texture&>(texture);
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_heap->GetDevice(IID_PPV_ARGS(&device))))
    {
        return {};
    }

    D3D12_DEPTH_STENCIL_VIEW_DESC viewDesc{};
    viewDesc.Format = D3D12Compat::ToDXGI(texture.GetFormat());
    if (texture.GetArraySize() > 1)
    {
        viewDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        viewDesc.Texture2DArray.MipSlice = 0;
        viewDesc.Texture2DArray.FirstArraySlice = arrayIndex;
        viewDesc.Texture2DArray.ArraySize = 1;
    }
    else
    {
        viewDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        viewDesc.Texture2D.MipSlice = 0;
    }
    device->CreateDepthStencilView(
        native.GetNativeResource(), &viewDesc, D3D12Compat::ToCPUHandle(handle));
    return handle;
}

RHIDescriptorHandle D3D12DescriptorHeap::CreateShaderResourceView(
    RHITexture& texture, uint32_t index,
    uint32_t mostDetailedMip, uint32_t mipLevels)
{
    const RHIDescriptorHandle handle = MakeHandle(index);
    if (!handle.Valid || mostDetailedMip >= texture.GetMipLevels())
    {
        return {};
    }
    const uint32_t remainingMips = texture.GetMipLevels() - mostDetailedMip;
    const uint32_t effectiveMips = mipLevels == 0 ? remainingMips : mipLevels;
    if (effectiveMips > remainingMips)
    {
        return {};
    }

    auto& native = static_cast<D3D12Texture&>(texture);
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_heap->GetDevice(IID_PPV_ARGS(&device))))
    {
        return {};
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc{};
    viewDesc.Format = D3D12Compat::ToShaderResourceFormat(texture.GetFormat());
    viewDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    if (texture.GetDimension() == RHITextureDimension::TextureCube)
    {
        viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        viewDesc.TextureCube.MostDetailedMip = mostDetailedMip;
        viewDesc.TextureCube.MipLevels = effectiveMips;
    }
    else if (texture.GetDimension() == RHITextureDimension::TextureCubeArray)
    {
        viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        viewDesc.TextureCubeArray.MostDetailedMip = mostDetailedMip;
        viewDesc.TextureCubeArray.MipLevels = effectiveMips;
        viewDesc.TextureCubeArray.First2DArrayFace = 0;
        viewDesc.TextureCubeArray.NumCubes =
            std::max<uint32_t>(1u, texture.GetArraySize() / 6u);
    }
    else if (texture.GetArraySize() > 1)
    {
        viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        viewDesc.Texture2DArray.MostDetailedMip = mostDetailedMip;
        viewDesc.Texture2DArray.MipLevels = effectiveMips;
        viewDesc.Texture2DArray.FirstArraySlice = 0;
        viewDesc.Texture2DArray.ArraySize = texture.GetArraySize();
    }
    else
    {
        viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        viewDesc.Texture2D.MostDetailedMip = mostDetailedMip;
        viewDesc.Texture2D.MipLevels = effectiveMips;
    }
    device->CreateShaderResourceView(
        native.GetNativeResource(), &viewDesc, D3D12Compat::ToCPUHandle(handle));
    return handle;
}

RHIDescriptorHandle D3D12DescriptorHeap::CreateConstantBufferView(
    RHIBuffer& buffer, uint32_t index,
    uint64_t offsetInBytes, uint64_t sizeInBytes)
{
    const RHIDescriptorHandle handle = MakeHandle(index);
    if (!handle.Valid || !buffer.IsCPUAccessible())
    {
        return {};
    }

    auto& native = static_cast<D3D12Buffer&>(buffer);
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_heap->GetDevice(IID_PPV_ARGS(&device))))
    {
        return {};
    }

    const uint64_t available = buffer.GetSizeInBytes() > offsetInBytes
        ? buffer.GetSizeInBytes() - offsetInBytes
        : 0;
    if (available == 0)
    {
        return {};
    }

    const uint64_t viewSize = sizeInBytes > 0 ? sizeInBytes : available;
    D3D12_CONSTANT_BUFFER_VIEW_DESC viewDesc{};
    viewDesc.BufferLocation = native.GetNativeResource()->GetGPUVirtualAddress() + offsetInBytes;
    viewDesc.SizeInBytes = static_cast<UINT>((viewSize + 255ULL) & ~255ULL);

    device->CreateConstantBufferView(&viewDesc, D3D12Compat::ToCPUHandle(handle));
    return handle;
}

RHIDescriptorHandle D3D12DescriptorHeap::CreateStructuredBufferSRV(
    RHIBuffer& buffer, uint32_t index, uint32_t firstElement, uint32_t elementCount)
{
    const RHIDescriptorHandle handle = MakeHandle(index);
    if (!handle.Valid)
    {
        return {};
    }
    auto& native = static_cast<D3D12Buffer&>(buffer);
    const uint32_t stride = buffer.GetStructureByteStride();
    if (stride == 0)
    {
        return {};
    }
    const uint32_t totalElements = static_cast<uint32_t>(native.GetSizeInBytes() / stride);
    if (firstElement >= totalElements)
    {
        return {};
    }
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_heap->GetDevice(IID_PPV_ARGS(&device))))
    {
        return {};
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc{};
    viewDesc.Format = DXGI_FORMAT_UNKNOWN;
    viewDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    viewDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    viewDesc.Buffer.FirstElement = firstElement;
    viewDesc.Buffer.NumElements = elementCount > 0
        ? std::min(elementCount, totalElements - firstElement)
        : (totalElements - firstElement);
    viewDesc.Buffer.StructureByteStride = stride;
    viewDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
    device->CreateShaderResourceView(
        native.GetNativeResource(), &viewDesc, D3D12Compat::ToCPUHandle(handle));
    return handle;
}

RHIDescriptorHandle D3D12DescriptorHeap::CreateStructuredBufferUAV(
    RHIBuffer& buffer, uint32_t index, uint32_t firstElement, uint32_t elementCount)
{
    const RHIDescriptorHandle handle = MakeHandle(index);
    if (!handle.Valid)
    {
        return {};
    }
    auto& native = static_cast<D3D12Buffer&>(buffer);
    const uint32_t stride = buffer.GetStructureByteStride();
    if (stride == 0)
    {
        return {};
    }
    const uint32_t totalElements = static_cast<uint32_t>(native.GetSizeInBytes() / stride);
    if (firstElement >= totalElements)
    {
        return {};
    }
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_heap->GetDevice(IID_PPV_ARGS(&device))))
    {
        return {};
    }
    D3D12_UNORDERED_ACCESS_VIEW_DESC viewDesc{};
    viewDesc.Format = DXGI_FORMAT_UNKNOWN;
    viewDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    viewDesc.Buffer.FirstElement = firstElement;
    viewDesc.Buffer.NumElements = elementCount > 0
        ? std::min(elementCount, totalElements - firstElement)
        : (totalElements - firstElement);
    viewDesc.Buffer.StructureByteStride = stride;
    viewDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
    device->CreateUnorderedAccessView(
        native.GetNativeResource(), nullptr, &viewDesc, D3D12Compat::ToCPUHandle(handle));
    return handle;
}

RHIDescriptorHandle D3D12DescriptorHeap::CreateRawBufferUAV(
    RHIBuffer& buffer, uint32_t index)
{
    const RHIDescriptorHandle handle = MakeHandle(index);
    if (!handle.Valid)
    {
        return {};
    }
    auto& native = static_cast<D3D12Buffer&>(buffer);
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_heap->GetDevice(IID_PPV_ARGS(&device))))
    {
        return {};
    }
    D3D12_UNORDERED_ACCESS_VIEW_DESC viewDesc{};
    viewDesc.Format = DXGI_FORMAT_R32_TYPELESS;
    viewDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    viewDesc.Buffer.FirstElement = 0;
    viewDesc.Buffer.NumElements = static_cast<UINT>(native.GetSizeInBytes() / 4u);
    viewDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    device->CreateUnorderedAccessView(
        native.GetNativeResource(), nullptr, &viewDesc, D3D12Compat::ToCPUHandle(handle));
    return handle;
}

} // namespace Aether::RHI
