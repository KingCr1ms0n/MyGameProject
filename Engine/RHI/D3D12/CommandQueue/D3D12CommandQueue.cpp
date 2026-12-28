#include "RHI/D3D12/CommandQueue/D3D12CommandQueue.h"

#include "Core/Logging/Log.h"
#include "RHI/D3D12/CommandList/D3D12CommandList.h"
#include "RHI/D3D12/D3D12Compat.h"
#include "RHI/D3D12/Fence/D3D12Fence.h"

namespace Aether::RHI
{

bool D3D12CommandQueue::Initialize(ID3D12Device* device, RHICommandQueueType type)
{
    if (!device)
    {
        return false;
    }

    m_type = type;
    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = D3D12Compat::ToCommandListType(type);
    desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    desc.NodeMask = 0;

    if (FAILED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&m_queue))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create command queue");
        return false;
    }

    UINT64 frequency = 0;
    if (SUCCEEDED(m_queue->GetTimestampFrequency(&frequency)) && frequency > 0)
    {
        m_timestampFrequency = static_cast<double>(frequency);
    }
    return true;
}

void D3D12CommandQueue::Execute(RHICommandList& commandList)
{
    auto& nativeList = static_cast<D3D12CommandList&>(commandList);
    ID3D12CommandList* lists[] = { nativeList.GetNativeList() };
    m_queue->ExecuteCommandLists(1, lists);
}

void D3D12CommandQueue::Signal(RHIFence& fence, uint64_t value)
{
    auto& nativeFence = static_cast<D3D12Fence&>(fence);
    const HRESULT hr = m_queue->Signal(nativeFence.GetNativeFence(), value);
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CommandQueue::Signal failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
    }
}

void D3D12CommandQueue::Wait(RHIFence& fence, uint64_t value)
{
    auto& nativeFence = static_cast<D3D12Fence&>(fence);
    const HRESULT hr = m_queue->Wait(nativeFence.GetNativeFence(), value);
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CommandQueue::Wait failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
    }
}

} // namespace Aether::RHI
