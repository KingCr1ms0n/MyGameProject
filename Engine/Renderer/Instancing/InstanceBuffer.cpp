#include "Renderer/Instancing/InstanceBuffer.h"

#include <algorithm>
#include <cstring>

#include "Renderer/Culling/GpuCulling.h"

namespace Aether::Renderer
{

static_assert(sizeof(InstanceBufferData) == sizeof(GpuCullingInstanceData),
    "Generic InstanceBufferData must stay layout-compatible with GpuCullingInstanceData");

bool InstanceBuffer::Initialize(RHI::RHIDevice& device,
    MemoryBudgetManager* budget, std::string budgetId)
{
    Shutdown();
    m_device = &device;
    m_budget = budget;
    m_budgetId = std::move(budgetId);
    return EnsureCapacity(256u);
}

void InstanceBuffer::Shutdown()
{
    if (m_budget && !m_budgetId.empty())
    {
        m_budget->Unregister(m_budgetId);
    }
    m_buffer.reset();
    m_device = nullptr;
    m_budget = nullptr;
    m_budgetId.clear();
    m_capacity = 0;
    m_instanceCount = 0;
}

bool InstanceBuffer::EnsureCapacity(uint32_t instanceCount)
{
    if (!m_device || instanceCount <= m_capacity)
    {
        return m_device != nullptr;
    }
    const uint32_t capacity = std::max(256u, instanceCount);
    RHI::RHIBufferDesc desc{};
    desc.SizeInBytes = static_cast<uint64_t>(capacity) * sizeof(InstanceBufferData);
    desc.Usage = RHI::RHIBufferUsage::Structured;
    desc.StructureByteStride = sizeof(InstanceBufferData);
    desc.CPUAccessible = true;
    desc.DebugName = "OW012InstanceBuffer";
    auto next = m_device->CreateBuffer(desc);
    if (!next)
    {
        return false;
    }
    m_buffer = std::move(next);
    m_capacity = capacity;
    UpdateBudget();
    return true;
}

bool InstanceBuffer::Upload(const std::vector<InstanceBufferData>& data, uint32_t offset)
{
    if (!m_buffer || offset > m_capacity ||
        static_cast<uint64_t>(offset) + data.size() > m_capacity)
    {
        return false;
    }
    if (!data.empty())
    {
        void* mapped = m_buffer->Map();
        if (!mapped)
        {
            return false;
        }
        std::memcpy(static_cast<uint8_t*>(mapped) +
            static_cast<std::size_t>(offset) * sizeof(InstanceBufferData),
            data.data(), data.size() * sizeof(InstanceBufferData));
        m_buffer->Unmap();
    }
    m_instanceCount = std::max(m_instanceCount, offset + static_cast<uint32_t>(data.size()));
    return true;
}

void InstanceBuffer::UpdateBudget()
{
    if (m_budget && !m_budgetId.empty())
    {
        m_budget->Register(m_budgetId, GetGpuBytes());
    }
}

} // namespace Aether::Renderer
