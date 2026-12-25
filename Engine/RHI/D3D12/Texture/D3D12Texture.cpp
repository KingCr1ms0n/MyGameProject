#include "RHI/D3D12/Texture/D3D12Texture.h"

#include "Core/Logging/Log.h"
#include "RHI/D3D12/D3D12Compat.h"

namespace Aether::RHI
{

namespace
{
D3D12_CLEAR_VALUE MakeClearValue(DXGI_FORMAT format)
{
    D3D12_CLEAR_VALUE clearValue{};
    clearValue.Format = format;
    if (format == DXGI_FORMAT_D32_FLOAT ||
        format == DXGI_FORMAT_D24_UNORM_S8_UINT)
    {
        clearValue.DepthStencil.Depth = 1.0f;
        clearValue.DepthStencil.Stencil = 0;
    }
    else
    {
        clearValue.Color[0] = 0.0f;
        clearValue.Color[1] = 0.0f;
        clearValue.Color[2] = 0.0f;
        clearValue.Color[3] = 1.0f;
    }
    return clearValue;
}
} // namespace

bool D3D12Texture::Initialize(ID3D12Device* device, const RHITextureDesc& desc)
{
    if (!device || desc.Width == 0 || desc.Height == 0 ||
        desc.MipLevels == 0 || desc.DepthOrArraySize == 0)
    {
        return false;
    }

    m_desc = desc;
    const DXGI_FORMAT format = D3D12Compat::ToDXGI(desc.Format);
    if (format == DXGI_FORMAT_UNKNOWN)
    {
        return false;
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

    const bool needsClearValue =
        HasFlag(desc.Usage, RHITextureUsage::RenderTarget) ||
        HasFlag(desc.Usage, RHITextureUsage::DepthStencil);
    D3D12_CLEAR_VALUE clearValue = MakeClearValue(format);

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
