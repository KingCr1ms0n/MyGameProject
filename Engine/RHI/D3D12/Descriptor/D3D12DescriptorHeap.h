#pragma once

#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/RHIDescriptor.h"

namespace Aether::RHI
{

class D3D12DescriptorHeap final : public RHIDescriptorHeap
{
public:
    bool Initialize(ID3D12Device* device, const RHIDescriptorHeapDesc& desc);

    RHIDescriptorHeapType GetType() const override { return m_publicType; }
    uint32_t GetCapacity() const override { return m_capacity; }
    uint32_t GetDescriptorSize() const override { return m_descriptorSize; }

    RHIDescriptorHandle GetCPUHandle(uint32_t index) const override;
    RHIDescriptorHandle GetGPUHandle(uint32_t index) const override;

    RHIDescriptorHandle CreateRenderTargetView(
        RHITexture& texture, uint32_t index, uint32_t mipLevel = 0,
        uint32_t arrayIndex = 0) override;
    RHIDescriptorHandle CreateDepthStencilView(
        RHITexture& texture, uint32_t index, uint32_t arrayIndex = 0) override;
    RHIDescriptorHandle CreateShaderResourceView(
        RHITexture& texture, uint32_t index,
        uint32_t mostDetailedMip = 0, uint32_t mipLevels = 0) override;
    RHIDescriptorHandle CreateConstantBufferView(
        RHIBuffer& buffer, uint32_t index,
        uint64_t offsetInBytes = 0, uint64_t sizeInBytes = 0) override;
    RHIDescriptorHandle CreateStructuredBufferSRV(
        RHIBuffer& buffer, uint32_t index,
        uint32_t firstElement = 0, uint32_t elementCount = 0) override;
    RHIDescriptorHandle CreateStructuredBufferUAV(
        RHIBuffer& buffer, uint32_t index,
        uint32_t firstElement = 0, uint32_t elementCount = 0) override;
    RHIDescriptorHandle CreateRawBufferUAV(
        RHIBuffer& buffer, uint32_t index) override;

    ID3D12DescriptorHeap* GetNativeHeap() const { return m_heap.Get(); }
    D3D12_DESCRIPTOR_HEAP_TYPE GetNativeType() const { return m_nativeType; }

private:
    RHIDescriptorHandle MakeHandle(uint32_t index) const;

    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_heap;
    D3D12_CPU_DESCRIPTOR_HANDLE m_cpuBase{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_gpuBase{};
    D3D12_DESCRIPTOR_HEAP_TYPE m_nativeType = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    RHIDescriptorHeapType m_publicType = RHIDescriptorHeapType::CBV_SRV_UAV;
    uint32_t m_descriptorSize = 0;
    uint32_t m_capacity = 0;
    bool m_shaderVisible = false;
};

} // namespace Aether::RHI
