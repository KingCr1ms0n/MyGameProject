#pragma once

#include <cstdint>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <memory>
#include <string>
#include <wrl/client.h>

#include "RHI/D3D12/Device/GpuMemoryTracker.h"
#include "RHI/RHIDevice.h"

namespace Aether::RHI
{

class D3D12Device final : public RHIDevice
{
public:
    bool Initialize() override;
    void Shutdown() override;
    bool IsInitialized() const override { return m_initialized; }

    RHIBackend GetBackend() const override { return RHIBackend::D3D12; }
    RHIFeatureLevel GetFeatureLevel() const override { return m_featureLevel; }
    std::string GetAdapterName() const override { return m_adapterName; }
    uint64_t GetDedicatedVideoMemory() const override { return m_dedicatedVideoMemory; }
    uint64_t GetAllocatedGpuMemoryBytes() const override
    {
        return m_memoryTracker ? m_memoryTracker->Get() : 0;
    }
    std::unique_ptr<RHITimestampQuery> CreateTimestampQuery(
        uint32_t frameSlots, double timestampFrequency) override;
    bool IsRayTracingSupported() const override
    {
        return m_rayTracingTier >= D3D12_RAYTRACING_TIER_1_0 && m_device5 != nullptr;
    }
    uint32_t GetRayTracingTier() const override { return m_rayTracingTier; }
    std::unique_ptr<RHIRayTracing> CreateRayTracing() override;
    bool IsDebugLayerEnabled() const override { return m_debugLayerEnabled; }
    uint32_t GetDebugErrorCount() const override { return m_totalDebugErrors; }
    uint32_t FlushDebugMessages() override;

    std::unique_ptr<RHICommandQueue> CreateCommandQueue(RHICommandQueueType type) override;
    std::unique_ptr<RHICommandList> CreateCommandList(RHICommandQueueType type) override;
    std::unique_ptr<RHISwapChain> CreateSwapChain(
        RHICommandQueue& presentingQueue,
        void* nativeWindow,
        uint32_t width,
        uint32_t height,
        uint32_t bufferCount) override;
    std::unique_ptr<RHIFence> CreateFence() override;
    std::unique_ptr<RHIBuffer> CreateBuffer(const RHIBufferDesc& desc) override;
    std::unique_ptr<RHITexture> CreateTexture(const RHITextureDesc& desc) override;
    std::unique_ptr<RHIDescriptorHeap> CreateDescriptorHeap(
        const RHIDescriptorHeapDesc& desc) override;
    std::unique_ptr<RHIRootSignature> CreateRootSignature(
        const RHIRootSignatureDesc& desc) override;
    std::unique_ptr<RHIPipelineState> CreateGraphicsPipeline(
        const RHIGraphicsPipelineDesc& desc) override;
    std::unique_ptr<RHIPipelineState> CreateComputePipeline(
        const RHIComputePipelineDesc& desc) override;

    // Backend-internal accessors used by D3D12 resource implementations.
    ID3D12Device* GetNativeDevice() const { return m_device.Get(); }
    ID3D12Device5* GetNativeDevice5() const { return m_device5.Get(); }
    IDXGIFactory2* GetNativeFactory() const { return m_factory.Get(); }
    std::shared_ptr<GpuMemoryTracker> GetMemoryTracker() const { return m_memoryTracker; }
    bool IsGpuBasedValidationEnabled() const { return m_gpuBasedValidation; }

private:
    bool EnableDebugLayer();
    bool SelectAdapter();

    Microsoft::WRL::ComPtr<ID3D12Debug> m_debugController;
    Microsoft::WRL::ComPtr<ID3D12Debug1> m_debugController1;
    Microsoft::WRL::ComPtr<IDXGIDebug1> m_dxgiDebug;
    Microsoft::WRL::ComPtr<IDXGIFactory6> m_factory;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> m_adapter;
    Microsoft::WRL::ComPtr<ID3D12Device> m_device;
    Microsoft::WRL::ComPtr<ID3D12Device5> m_device5;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> m_infoQueue;
    std::shared_ptr<GpuMemoryTracker> m_memoryTracker;

    RHIFeatureLevel m_featureLevel = RHIFeatureLevel::Level11_0;
    std::string m_adapterName;
    uint64_t m_dedicatedVideoMemory = 0;
    uint32_t m_totalDebugErrors = 0;
    uint32_t m_rayTracingTier = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
    bool m_debugLayerEnabled = false;
    bool m_gpuBasedValidation = false;
    bool m_initialized = false;
};

} // namespace Aether::RHI
