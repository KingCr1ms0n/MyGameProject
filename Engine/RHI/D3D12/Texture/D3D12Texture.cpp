#include "RHI/D3D12/Texture/D3D12Texture.h"

#include "Core/Logging/Log.h"
#include "RHI/D3D12/D3D12Compat.h"

namespace Aether::RHI
{

namespace
{
D3D12_CLEAR_VALUE MakeClearValue(
    DXGI_FORMAT format, const std::array<float, 4>& clearColor)
{
    D3D12_CLEAR_VALUE clearValue{};
    clearValue.Format = format;
    for (uint32_t i = 0; i < 4; ++i)
    {
        clearValue.Color[i] = clearColor[i];
    }
    return clearValue;
}
} // namespace

D3D12Texture::~D3D12Texture()
{
    if (m_memoryTracker)
    {
        m_memoryTracker->Release(m_trackedBytes);
    }
}

bool D3D12Texture::Initialize(
    ID3D12Device* device,
    const RHITextureDesc& desc,
    std::shared_ptr<GpuMemoryTracker> tracker)
{
    if (!device || desc.Width == 0 || desc.Height == 0 ||
        desc.MipLevels == 0 || desc.DepthOrArraySize == 0)
    {
        return false;
    }

    m_desc = desc;
    DXGI_FORMAT format = D3D12Compat::ToDXGI(desc.Format);
    if (format == DXGI_FORMAT_UNKNOWN)
    {
        return false;
    }
    if (desc.Typeless && desc.Format == RHIFormat::D32_FLOAT)
    {
        format = DXGI_FORMAT_R32_TYPELESS;
    }

    D3D12_RESOURCE_DESC resourceDesc{};
    resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    resourceDesc.Width = desc.Width;
    resourceDesc.Height = desc.Height;
    resourceDesc.DepthOrArraySize = desc.Dimension == RHITextureDimension::TextureCube
        ? 6
        : (desc.Dimension == RHITextureDimension::TextureCubeArray
            ? static_cast<uint16_t>(6u * desc.DepthOrArraySize)
            : desc.DepthOrArraySize);
    resourceDesc.MipLevels = desc.MipLevels;
    resourceDesc.Format = format;
    resourceDesc.SampleDesc.Count = 1;
    resourceDesc.SampleDesc.Quality = 0;
    resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    resourceDesc.Flags = D3D12Compat::ToTextureFlags(desc.Usage);

    const bool depthTarget = HasFlag(desc.Usage, RHITextureUsage::DepthStencil);
    const bool needsClearValue = depthTarget || desc.ClearColor.has_value();
    D3D12_CLEAR_VALUE clearValue{};
    if (depthTarget)
    {
        clearValue.Format = D3D12Compat::ToDXGI(desc.Format);
        clearValue.DepthStencil.Depth = 1.0f;
        clearValue.DepthStencil.Stencil = 0;
    }
    else if (desc.ClearColor)
    {
        clearValue = MakeClearValue(
            D3D12Compat::ToDXGI(desc.Format), *desc.ClearColor);
    }

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;

    const HRESULT hr = device->CreateCommittedResource(
        &heapProps,
        D3D12_HEAP_FLAG_NONE,
        &resourceDesc,
        D3D12Compat::ToResourceState(desc.InitialState),
        needsClearValue ? &clearValue : nullptr,
        IID_PPV_ARGS(&m_resource));
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CreateCommittedResource (texture) failed (hr=0x",
            std::hex, static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }

    if (desc.DebugName)
    {
        const std::wstring name = D3D12Compat::Utf8ToWide(desc.DebugName);
        m_resource->SetName(name.c_str());
    }

    const D3D12_RESOURCE_ALLOCATION_INFO allocationInfo =
        device->GetResourceAllocationInfo(0, 1, &resourceDesc);
    m_memoryTracker = std::move(tracker);
    m_trackedBytes = allocationInfo.SizeInBytes > 0
        ? allocationInfo.SizeInBytes
        : static_cast<uint64_t>(desc.Width) * desc.Height * 4u;
    if (m_memoryTracker)
    {
        m_memoryTracker->Add(m_trackedBytes);
    }
    return true;
}

bool D3D12Texture::InitializeFromResource(
    Microsoft::WRL::ComPtr<ID3D12Resource> resource, const RHITextureDesc& desc)
{
    if (!resource)
    {
        return false;
    }

    m_resource = std::move(resource);
    m_desc = desc;
    return true;
}

} // namespace Aether::RHI
