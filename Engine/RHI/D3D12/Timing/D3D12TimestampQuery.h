#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/RHITimestampQuery.h"

namespace Aether::RHI
{

struct GpuMemoryTracker;
class D3D12TimestampQuery final : public RHITimestampQuery
{
public:
    ~D3D12TimestampQuery() override;

    bool Initialize(
        ID3D12Device* device,
        double timestampFrequency,
        uint32_t frameSlots,
        std::shared_ptr<GpuMemoryTracker> memoryTracker);

    void Begin(RHICommandList& commandList, uint32_t slot) override;
    void End(RHICommandList& commandList, uint32_t slot) override;
    void Resolve(RHICommandList& commandList, uint32_t slot) override;
    bool TryRead(uint32_t slot, double& outMilliseconds) override;

    double GetFrequency() const noexcept { return m_frequency; }

private:
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_queryHeap;
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_readbacks;
    std::vector<bool> m_resolved;
    std::shared_ptr<GpuMemoryTracker> m_memoryTracker;
    uint64_t m_readbackBytes = 0;
    double m_frequency = 0.0;
    uint32_t m_frameSlots = 0;
};

} // namespace Aether::RHI
