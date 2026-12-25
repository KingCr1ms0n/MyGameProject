#include "RHI/D3D12/Fence/D3D12Fence.h"

#include "Core/Logging/Log.h"

namespace Aether::RHI
{

D3D12Fence::~D3D12Fence()
{
    if (m_fenceEvent)
    {
        CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }
    m_fence.Reset();
}

bool D3D12Fence::Initialize(ID3D12Device* device)
{
    if (!device)
    {
        return false;
    }

    if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create GPU fence");
        return false;
    }

    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_fenceEvent)
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create fence event");
        return false;
    }
    return true;
}

uint64_t D3D12Fence::GetCompletedValue() const
{
    return m_fence ? m_fence->GetCompletedValue() : 0;
}

bool D3D12Fence::Wait(uint64_t value)
{
    if (!m_fence || !m_fenceEvent)
    {
        return false;
    }

    if (m_fence->GetCompletedValue() >= value)
    {
        return true;
    }

    if (FAILED(m_fence->SetEventOnCompletion(value, m_fenceEvent)))
    {
        AETHER_LOG_ERROR("D3D12", "SetEventOnCompletion failed");
        return false;
    }

    WaitForSingleObject(m_fenceEvent, INFINITE);
    return true;
}

} // namespace Aether::RHI
