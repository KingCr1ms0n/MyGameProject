#pragma once

#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/D3D12/D3D12ResourceAdapter.h"
#include "RHI/RHITexture.h"

namespace Aether::RHI
{

class D3D12Texture final : public RHITexture, public D3D12ResourceAdapter
{
public:
    bool Initialize(ID3D12Device* device, const RHITextureDesc& desc);
    bool InitializeFromResource(
        Microsoft::WRL::ComPtr<ID3D12Resource> resource, const RHITextureDesc& desc);

    uint32_t GetWidth() const override { return m_desc.Width; }
    uint32_t GetHeight() const override { return m_desc.Height; }
    uint16_t GetArraySize() const override
    {
        return m_desc.Dimension == RHITextureDimension::TextureCube
            ? 6
            : (m_desc.Dimension == RHITextureDimension::TextureCubeArray
                ? static_cast<uint16_t>(6u * m_desc.DepthOrArraySize)
                : m_desc.DepthOrArraySize);
    }
    uint16_t GetMipLevels() const override { return m_desc.MipLevels; }
    RHITextureDimension GetDimension() const override { return m_desc.Dimension; }
    RHIFormat GetFormat() const override { return m_desc.Format; }
    RHITextureUsage GetUsage() const override { return m_desc.Usage; }
    RHIResourceState GetInitialState() const override { return m_desc.InitialState; }

    ID3D12Resource* GetNativeResource() const { return m_resource.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D12Resource> m_resource;
    RHITextureDesc m_desc{};
};

} // namespace Aether::RHI
