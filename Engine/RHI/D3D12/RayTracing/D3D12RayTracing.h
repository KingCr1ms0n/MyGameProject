#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/D3D12/Buffer/D3D12Buffer.h"
#include "RHI/D3D12/Device/GpuMemoryTracker.h"
#include "RHI/RHIRayTracing.h"

namespace Aether::RHI
{

// Device-level BLAS cache keyed by immutable geometry buffers and layout.
// Static meshes are built once and reused across scene rebuilds.
struct D3D12BlasCacheKey
{
    const void* VertexBuffer = nullptr;
    const void* IndexBuffer = nullptr;
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    uint32_t VertexStrideInBytes = 0;
    uint32_t VertexFormat = 0;
    uint32_t IndexFormat = 0;

    auto operator<=>(const D3D12BlasCacheKey&) const = default;
};

class D3D12BlasCache
{
public:
    struct Entry
    {
        std::shared_ptr<D3D12Buffer> Blas;
        std::shared_ptr<D3D12Buffer> Scratch;
    };

    const Entry* Find(const D3D12BlasCacheKey& key) const;
    void Insert(const D3D12BlasCacheKey& key, Entry entry);
    void Clear() noexcept;
    std::size_t GetSize() const noexcept;

private:
    mutable std::mutex m_mutex;
    std::map<D3D12BlasCacheKey, Entry> m_entries;
};

class D3D12RayTracingScene final : public RHIRayTracingScene
{
public:
    bool Initialize(
        ID3D12Device5* device5,
        const RHIRayTracingSceneDesc& desc,
        RHICommandQueue& queue,
        std::shared_ptr<GpuMemoryTracker> tracker,
        std::shared_ptr<D3D12BlasCache> blasCache);

    uint32_t GetGeometryCount() const override
    {
        return static_cast<uint32_t>(m_geometries.size());
    }
    uint32_t GetInstanceCount() const override
    {
        return static_cast<uint32_t>(m_instances.size());
    }
    bool UpdateInstances(const std::vector<RHIRayTracingInstanceDesc>& instances) override;
    RHIRayTracingSceneStats GetStats() const override { return m_stats; }

    void BuildTLAS(ID3D12GraphicsCommandList4* list, uint32_t frameSlot);
    D3D12_GPU_VIRTUAL_ADDRESS GetTLASAddress(uint32_t frameSlot) const
    {
        return m_frames[frameSlot % kFrameSlots].Tlas
            ? m_frames[frameSlot % kFrameSlots].Tlas->GetNativeResource()
                  ->GetGPUVirtualAddress()
            : 0;
    }

    D3D12Buffer* GetInstanceUpload(uint32_t frameSlot) const
    {
        return m_frames[frameSlot % kFrameSlots].InstanceUpload.get();
    }

    D3D12Buffer* GetTLASBuffer(uint32_t frameSlot) const
    {
        return m_frames[frameSlot % kFrameSlots].Tlas.get();
    }

    D3D12Buffer* GetScratchBuffer(uint32_t frameSlot) const
    {
        return m_frames[frameSlot % kFrameSlots].Scratch.get();
    }

    D3D12Buffer* GetBLAS(uint32_t geometryIndex) const
    {
        return geometryIndex < m_blases.size() ? m_blases[geometryIndex].get() : nullptr;
    }

    static constexpr uint32_t kFrameSlots = 2u;

private:
    struct FrameResources
    {
        std::unique_ptr<D3D12Buffer> Tlas;
        std::unique_ptr<D3D12Buffer> Scratch;
        std::unique_ptr<D3D12Buffer> InstanceUpload;
    };

    ID3D12Device5* m_device5 = nullptr;
    std::shared_ptr<GpuMemoryTracker> m_memoryTracker;
    std::vector<RHIRayTracingGeometryDesc> m_geometries;
    std::vector<RHIRayTracingInstanceDesc> m_instances;
    std::vector<std::shared_ptr<D3D12Buffer>> m_blases;
    // BLAS build scratch buffers must stay alive until the build command list
    // has finished executing on the GPU.
    std::vector<std::shared_ptr<D3D12Buffer>> m_blasScratch;
    std::array<FrameResources, kFrameSlots> m_frames;
    RHIRayTracingSceneStats m_stats;
};

class D3D12RayTracingPipeline final : public RHIRayTracingPipeline
{
public:
    bool Initialize(
        ID3D12Device5* device5,
        const RHIRayTracingPipelineDesc& desc,
        std::shared_ptr<GpuMemoryTracker> tracker);

    bool IsValid() const override { return m_valid; }
    ID3D12RootSignature* GetRootSignature() const { return m_rootSignature.Get(); }
    ID3D12StateObject* GetStateObject() const { return m_stateObject.Get(); }
    D3D12_GPU_VIRTUAL_ADDRESS GetShaderTableAddress() const
    {
        return m_shaderTable
            ? m_shaderTable->GetNativeResource()->GetGPUVirtualAddress() : 0;
    }

private:
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
    Microsoft::WRL::ComPtr<ID3D12StateObject> m_stateObject;
    Microsoft::WRL::ComPtr<ID3D12StateObjectProperties> m_properties;
    std::unique_ptr<D3D12Buffer> m_shaderTable;
    bool m_valid = false;
};

class D3D12RayTracing final : public RHIRayTracing
{
public:
    D3D12RayTracing(
        ID3D12Device5* device5,
        std::shared_ptr<GpuMemoryTracker> tracker,
        uint32_t tier)
        : m_device5(device5), m_memoryTracker(std::move(tracker)), m_tier(tier),
          m_blasCache(std::make_shared<D3D12BlasCache>())
    {
    }

    bool IsSupported() const override
    {
        return m_device5 != nullptr && m_tier >= D3D12_RAYTRACING_TIER_1_0;
    }
    uint32_t GetTier() const override { return m_tier; }

    std::unique_ptr<RHIRayTracingScene> CreateScene(
        const RHIRayTracingSceneDesc& desc,
        RHICommandQueue& queue) override;
    std::unique_ptr<RHIRayTracingPipeline> CreatePipeline(
        const RHIRayTracingPipelineDesc& desc) override;
    bool Dispatch(
        RHICommandList& commandList,
        const RHIRayTracingDispatchDesc& desc) override;
    std::shared_ptr<D3D12BlasCache> GetBlasCache() const { return m_blasCache; }

private:
    ID3D12Device5* m_device5 = nullptr;
    std::shared_ptr<GpuMemoryTracker> m_memoryTracker;
    uint32_t m_tier = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
    std::shared_ptr<D3D12BlasCache> m_blasCache;
};

} // namespace Aether::RHI
