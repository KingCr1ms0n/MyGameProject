#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "RHI/RHITimestampQuery.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHICommandList;
class RHICommandQueue;
class RHIDescriptorHeap;
class RHIFence;
class RHIPipelineState;
class RHIRootSignature;
class RHISwapChain;
class RHIBuffer;
class RHITexture;
class RHITimestampQuery;
class RHIRayTracing;

// Lifetime contract: an RHIDevice must outlive every object created from it.
// The backend can be created and destroyed independently of any renderer or
// application layer through RHICreateDevice().
class RHIDevice
{
public:
    virtual ~RHIDevice() = default;
    RHIDevice() = default;
    RHIDevice(const RHIDevice&) = delete;
    RHIDevice& operator=(const RHIDevice&) = delete;

    virtual bool Initialize() = 0;
    virtual void Shutdown() = 0;
    virtual bool IsInitialized() const = 0;

    virtual RHIBackend GetBackend() const = 0;
    virtual RHIFeatureLevel GetFeatureLevel() const = 0;
    virtual std::string GetAdapterName() const = 0;
    virtual uint64_t GetDedicatedVideoMemory() const = 0;
    // Live GPU allocation bytes committed by this device (Stage 11.4).
    virtual uint64_t GetAllocatedGpuMemoryBytes() const { return 0; }
    virtual std::unique_ptr<RHITimestampQuery> CreateTimestampQuery(
        uint32_t /*frameSlots*/, double /*timestampFrequency*/)
    {
        return nullptr;
    }
    virtual bool IsRayTracingSupported() const { return false; }
    virtual uint32_t GetRayTracingTier() const { return 0; }
    virtual std::unique_ptr<RHIRayTracing> CreateRayTracing() = 0;
    virtual bool IsDebugLayerEnabled() const = 0;

    // Cumulative count of Corruption/Error messages emitted by the debug layer.
    virtual uint32_t GetDebugErrorCount() const = 0;
    virtual uint32_t FlushDebugMessages() = 0;

    virtual std::unique_ptr<RHICommandQueue> CreateCommandQueue(
        RHICommandQueueType type) = 0;
    virtual std::unique_ptr<RHICommandList> CreateCommandList(
        RHICommandQueueType type) = 0;
    virtual std::unique_ptr<RHISwapChain> CreateSwapChain(
        RHICommandQueue& presentingQueue,
        void* nativeWindow,
        uint32_t width,
        uint32_t height,
        uint32_t bufferCount) = 0;
    virtual std::unique_ptr<RHIFence> CreateFence() = 0;
    virtual std::unique_ptr<RHIBuffer> CreateBuffer(const RHIBufferDesc& desc) = 0;
    virtual std::unique_ptr<RHITexture> CreateTexture(const RHITextureDesc& desc) = 0;
    virtual std::unique_ptr<RHIDescriptorHeap> CreateDescriptorHeap(
        const RHIDescriptorHeapDesc& desc) = 0;
    virtual std::unique_ptr<RHIRootSignature> CreateRootSignature(
        const RHIRootSignatureDesc& desc) = 0;
    virtual std::unique_ptr<RHIPipelineState> CreateGraphicsPipeline(
        const RHIGraphicsPipelineDesc& desc) = 0;
    virtual std::unique_ptr<RHIPipelineState> CreateComputePipeline(
        const RHIComputePipelineDesc& desc) = 0;
};

// Factory declared in the backend-neutral RHI interface; implemented by
// RHIFactory.cpp, which links the D3D12 backend privately.
std::unique_ptr<RHIDevice> RHICreateDevice(RHIBackend backend);

} // namespace Aether::RHI
