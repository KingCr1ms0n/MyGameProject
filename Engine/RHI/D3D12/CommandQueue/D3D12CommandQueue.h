#pragma once

#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/RHICommandQueue.h"

namespace Aether::RHI
{

class D3D12CommandQueue final : public RHICommandQueue
{
public:
    bool Initialize(ID3D12Device* device, RHICommandQueueType type);

    void Execute(RHICommandList& commandList) override;
    void Signal(RHIFence& fence, uint64_t value) override;
    void Wait(RHIFence& fence, uint64_t value) override;
    RHICommandQueueType GetType() const override { return m_type; }
    double GetGpuTimestampFrequency() const override { return m_timestampFrequency; }

    ID3D12CommandQueue* GetNativeQueue() const { return m_queue.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_queue;
    RHICommandQueueType m_type = RHICommandQueueType::Direct;
    double m_timestampFrequency = 0.0;
};

} // namespace Aether::RHI
