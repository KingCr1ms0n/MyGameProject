#pragma once

#include <cstdint>
#include <memory>
#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/D3D12/Device/GpuMemoryTracker.h"
#include "RHI/D3D12/D3D12ResourceAdapter.h"
#include "RHI/RHIBuffer.h"

namespace Aether::RHI
{

class D3D12Buffer final : public RHIBuffer, public D3D12ResourceAdapter
{
public:
    ~D3D12Buffer() override;

    bool Initialize(
        ID3D12Device* device,
        const RHIBufferDesc& desc,
        std::shared_ptr<GpuMemoryTracker> tracker = nullptr);

    void* Map() override;
    void Unmap() override;

    uint64_t GetSizeInBytes() const override { return m_desc.SizeInBytes; }
    uint32_t GetStructureByteStride() const override { return m_desc.StructureByteStride; }
    RHIBufferUsage GetUsage() const override { return m_desc.Usage; }
    bool IsCPUAccessible() const override { return m_desc.CPUAccessible; }

    ID3D12Resource* GetNativeResource() const { return m_resource.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D12Resource> m_resource;
    RHIBufferDesc m_desc{};
    std::shared_ptr<GpuMemoryTracker> m_memoryTracker;
    uint64_t m_trackedBytes = 0;
    bool m_mapped = false;
};

} // namespace Aether::RHI
