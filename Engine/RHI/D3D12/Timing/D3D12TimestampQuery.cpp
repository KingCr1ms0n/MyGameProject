#include "RHI/D3D12/Timing/D3D12TimestampQuery.h"

#include "Core/Logging/Log.h"
#include "RHI/D3D12/CommandList/D3D12CommandList.h"
#include "RHI/D3D12/D3D12Compat.h"
#include "RHI/D3D12/Device/GpuMemoryTracker.h"

namespace Aether::RHI
{

D3D12TimestampQuery::~D3D12TimestampQuery()
{
    if (m_memoryTracker)
    {
        m_memoryTracker->Release(m_readbackBytes);
    }
}

bool D3D12TimestampQuery::Initialize(
    ID3D12Device* device,
    double timestampFrequency,
    uint32_t frameSlots,
    std::shared_ptr<GpuMemoryTracker> memoryTracker)
{
    if (!device || timestampFrequency <= 0.0 || frameSlots == 0)
    {
        return false;
    }

    m_frequency = timestampFrequency;
    m_frameSlots = frameSlots;
    m_memoryTracker = std::move(memoryTracker);

    D3D12_QUERY_HEAP_DESC heapDesc{};
    heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    heapDesc.Count = frameSlots * 2;
    heapDesc.NodeMask = 0;
    if (FAILED(device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&m_queryHeap))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create timestamp query heap");
        return false;
    }
    m_queryHeap->SetName(L"AetherTimestampQueryHeap");

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_READBACK;
    heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProps.CreationNodeMask = 0;
    heapProps.VisibleNodeMask = 0;

    D3D12_RESOURCE_DESC resourceDesc{};
    resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resourceDesc.Width = 2 * sizeof(uint64_t);
    resourceDesc.Height = 1;
    resourceDesc.DepthOrArraySize = 1;
    resourceDesc.MipLevels = 1;
    resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
    resourceDesc.SampleDesc.Count = 1;
    resourceDesc.SampleDesc.Quality = 0;
    resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    resourceDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

    m_readbacks.resize(frameSlots);
    m_resolved.assign(frameSlots, false);
    for (uint32_t i = 0; i < frameSlots; ++i)
    {
        if (FAILED(device->CreateCommittedResource(
                &heapProps, D3D12_HEAP_FLAG_NONE, &resourceDesc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                IID_PPV_ARGS(&m_readbacks[i]))))
        {
            AETHER_LOG_ERROR("D3D12", "Failed to create timestamp readback buffer ", i);
            return false;
        }
        m_readbacks[i]->SetName(L"AetherTimestampReadback");
    }

    m_readbackBytes = static_cast<uint64_t>(frameSlots) * resourceDesc.Width;
    if (m_memoryTracker)
    {
        m_memoryTracker->Add(m_readbackBytes);
    }
    return true;
}

// D3D12 timestamp queries are single-value queries: EndQuery writes one
// timestamp into the given heap slot (BeginQuery is invalid for TIMESTAMP).
// Two consecutive slots bracket the GPU work of one frame.
void D3D12TimestampQuery::Begin(RHICommandList& commandList, uint32_t slot)
{
    if (slot >= m_frameSlots || !m_queryHeap)
    {
        return;
    }
    static_cast<D3D12CommandList&>(commandList).GetNativeList()->EndQuery(
        m_queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2);
}

void D3D12TimestampQuery::End(RHICommandList& commandList, uint32_t slot)
{
    if (slot >= m_frameSlots || !m_queryHeap)
    {
        return;
    }
    static_cast<D3D12CommandList&>(commandList).GetNativeList()->EndQuery(
        m_queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2 + 1);
}

void D3D12TimestampQuery::Resolve(RHICommandList& commandList, uint32_t slot)
{
    if (slot >= m_frameSlots || !m_queryHeap || !m_readbacks[slot])
    {
        return;
    }
    static_cast<D3D12CommandList&>(commandList).GetNativeList()->ResolveQueryData(
        m_queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
        slot * 2, 2, m_readbacks[slot].Get(), 0);
    m_resolved[slot] = true;
}

bool D3D12TimestampQuery::TryRead(uint32_t slot, double& outMilliseconds)
{
    if (slot >= m_frameSlots || !m_resolved[slot] || !m_readbacks[slot])
    {
        return false;
    }

    void* mapped = nullptr;
    if (FAILED(m_readbacks[slot]->Map(0, nullptr, &mapped)) || !mapped)
    {
        return false;
    }
    const auto* timestamps = static_cast<const uint64_t*>(mapped);
    const uint64_t startTick = timestamps[0];
    const uint64_t endTick = timestamps[1];
    m_readbacks[slot]->Unmap(0, nullptr);
    m_resolved[slot] = false;

    if (endTick <= startTick || m_frequency <= 0.0)
    {
        return false;
    }
    outMilliseconds = static_cast<double>(endTick - startTick) * 1000.0 / m_frequency;
    return true;
}

} // namespace Aether::RHI
