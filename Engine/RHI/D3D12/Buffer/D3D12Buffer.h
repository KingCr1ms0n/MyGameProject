#pragma once

#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/D3D12/D3D12ResourceAdapter.h"
#include "RHI/RHIBuffer.h"

namespace Aether::RHI
{

class D3D12Buffer final : public RHIBuffer, public D3D12ResourceAdapter
{
public:
    bool Initialize(ID3D12Device* device, const RHIBufferDesc& desc);

    void* Map() override;
    void Unmap() override;

    uint64_t GetSizeInBytes() const override { return m_desc.SizeInBytes; }
    RHIBufferUsage GetUsage() const override { return m_desc.Usage; }
    bool IsCPUAccessible() const override { return m_desc.CPUAccessible; }

    ID3D12Resource* GetNativeResource() const { return m_resource.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D12Resource> m_resource;
    RHIBufferDesc m_desc{};
    bool m_mapped = false;
};

} // namespace Aether::RHI
