#include "RHI/D3D12/Buffer/D3D12Buffer.h"

#include "Core/Logging/Log.h"
#include "RHI/D3D12/D3D12Compat.h"

namespace Aether::RHI
{

D3D12Buffer::~D3D12Buffer()
{
    if (m_memoryTracker)
    {
        m_memoryTracker->Release(m_trackedBytes);
    }
}

bool D3D12Buffer::Initialize(
    ID3D12Device* device,
    const RHIBufferDesc& desc,
    std::shared_ptr<GpuMemoryTracker> tracker)
{
    if (!device || desc.SizeInBytes == 0)
    {
        return false;
    }

    m_desc = desc;
    const uint64_t alignedSize = (desc.SizeInBytes + 255ULL) & ~255ULL;
    const bool isReadback = HasFlag(desc.Usage, RHIBufferUsage::Readback);

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = isReadback
        ? D3D12_HEAP_TYPE_READBACK
        : (desc.CPUAccessible ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_DEFAULT);
    heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProps.CreationNodeMask = 0;
    heapProps.VisibleNodeMask = 0;

    D3D12_RESOURCE_DESC resourceDesc{};
    resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resourceDesc.Alignment = 0;
    resourceDesc.Width = alignedSize;
    resourceDesc.Height = 1;
    resourceDesc.DepthOrArraySize = 1;
    resourceDesc.MipLevels = 1;
    resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
    resourceDesc.SampleDesc.Count = 1;
    resourceDesc.SampleDesc.Quality = 0;
    resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    const bool isRayTracingAS = HasFlag(desc.Usage, RHIBufferUsage::RayTracing);
    const bool isScratch = HasFlag(desc.Usage, RHIBufferUsage::RayTracingScratch);
    const bool isUAV = !desc.CPUAccessible &&
                       (HasFlag(desc.Usage, RHIBufferUsage::Structured) ||
                        HasFlag(desc.Usage, RHIBufferUsage::UnorderedAccess) ||
                        HasFlag(desc.Usage, RHIBufferUsage::Indirect));
    resourceDesc.Flags = isRayTracingAS
        ? (D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCTURE |
           D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)
        : ((isScratch || isUAV) ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS
                                : D3D12_RESOURCE_FLAG_NONE);

    const D3D12_RESOURCE_STATES initialState = isReadback
        ? D3D12_RESOURCE_STATE_COPY_DEST
        : (isRayTracingAS ? D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE
          : (desc.CPUAccessible ? D3D12_RESOURCE_STATE_GENERIC_READ
                              : D3D12_RESOURCE_STATE_COMMON));

    const HRESULT hr = device->CreateCommittedResource(
        &heapProps,
        D3D12_HEAP_FLAG_NONE,
        &resourceDesc,
        initialState,
        nullptr,
        IID_PPV_ARGS(&m_resource));
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CreateCommittedResource (buffer) failed (hr=0x",
            std::hex, static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }

    if (desc.DebugName)
    {
        const std::wstring name = D3D12Compat::Utf8ToWide(desc.DebugName);
        m_resource->SetName(name.c_str());
    }

    m_memoryTracker = std::move(tracker);
    m_trackedBytes = alignedSize;
    if (m_memoryTracker)
    {
        m_memoryTracker->Add(m_trackedBytes);
    }
    return true;
}

void* D3D12Buffer::Map()
{
    if (!m_resource || !m_desc.CPUAccessible || m_mapped)
    {
        return nullptr;
    }

    void* mapped = nullptr;
    const HRESULT hr = m_resource->Map(0, nullptr, &mapped);
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "Buffer Map failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return nullptr;
    }

    m_mapped = true;
    return mapped;
}

void D3D12Buffer::Unmap()
{
    if (!m_resource || !m_mapped)
    {
        return;
    }

    m_resource->Unmap(0, nullptr);
    m_mapped = false;
}

} // namespace Aether::RHI
