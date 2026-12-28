#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Renderer/Instancing/InstanceTypes.h"
#include "Renderer/Optimization/MemoryBudgetManager.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

// OW-012: GPU structured buffer for generic instanced draws. Uses the same
// 176-byte stride as GpuCullingInstanceData and registers its allocation with
// MemoryBudgetManager so 100k-instance scenes are explicitly accounted for.
class InstanceBuffer
{
public:
    bool Initialize(RHI::RHIDevice& device,
        MemoryBudgetManager* budget = nullptr,
        std::string budgetId = "Instancing.InstanceBuffer");
    void Shutdown();

    bool IsInitialized() const noexcept { return m_buffer != nullptr; }
    bool Upload(const std::vector<InstanceBufferData>& data, uint32_t offset = 0);
    bool EnsureCapacity(uint32_t instanceCount);

    uint32_t GetCapacity() const noexcept { return m_capacity; }
    uint32_t GetInstanceCount() const noexcept { return m_instanceCount; }
    uint64_t GetGpuBytes() const noexcept
    {
        return static_cast<uint64_t>(m_capacity) * sizeof(InstanceBufferData);
    }
    RHI::RHIBuffer& GetBuffer() { return *m_buffer; }
    const RHI::RHIBuffer& GetBuffer() const { return *m_buffer; }

private:
    void UpdateBudget();

    RHI::RHIDevice* m_device = nullptr;
    MemoryBudgetManager* m_budget = nullptr;
    std::string m_budgetId;
    std::unique_ptr<RHI::RHIBuffer> m_buffer;
    uint32_t m_capacity = 0;
    uint32_t m_instanceCount = 0;
};

} // namespace Aether::Renderer
