#pragma once

#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/RHIFence.h"

namespace Aether::RHI
{

class D3D12Fence final : public RHIFence
{
public:
    ~D3D12Fence() override;

    bool Initialize(ID3D12Device* device);
    uint64_t GetCompletedValue() const override;
    bool Wait(uint64_t value) override;

    ID3D12Fence* GetNativeFence() const { return m_fence.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D12Fence> m_fence;
    HANDLE m_fenceEvent = nullptr;
};

} // namespace Aether::RHI
