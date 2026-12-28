#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Renderer/Instancing/InstanceTypes.h"
#include "Renderer/Optimization/MemoryBudgetManager.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

struct IndirectDrawBinding
{
    const Mesh* Geometry = nullptr;
    uint32_t ArgByteOffset = 0;
    uint32_t CountByteOffset = 0;
    uint32_t MaxCommandCount = 1;
    // When true, the GPU count buffer determines how many commands execute;
    // when false, MaxCommandCount commands are always executed.
    bool UseCountBuffer = false;
};

// OW-012: generic ExecuteIndirectDrawIndexed path. Owns the 20-byte command
// buffer, per-group GPU count buffer and their upload/zero staging resources.
// Resource bindings (pipeline, root signature, instance SRV) are supplied by
// the caller through bindResources so any instanced consumer can reuse it.
class IndirectInstanceDrawer
{
public:
    bool Initialize(RHI::RHIDevice& device,
        uint32_t maxGroups = 64u,
        uint32_t maxInstancesPerGroup = 256u,
        MemoryBudgetManager* budget = nullptr,
        std::string budgetId = "Instancing.IndirectArgs");
    void Shutdown();
    bool IsInitialized() const noexcept { return m_commandBuffer != nullptr; }

    bool UploadCommands(const std::vector<IndirectDrawCommand>& commands);
    void BeginFrame(RHI::RHICommandList& list);
    void Execute(RHI::RHICommandList& list,
        const std::vector<IndirectDrawBinding>& bindings,
        const std::function<void(RHI::RHICommandList&, uint32_t)>& bindResources);
    void EndFrame(RHI::RHICommandList& list);

    uint32_t GetCommandCount() const noexcept { return m_commandCount; }
    uint64_t GetGpuBytes() const noexcept { return m_gpuBytes; }

private:
    void UpdateBudget();

    RHI::RHIDevice* m_device = nullptr;
    MemoryBudgetManager* m_budget = nullptr;
    std::string m_budgetId;
    uint32_t m_maxGroups = 0;
    uint32_t m_maxInstancesPerGroup = 0;
    uint32_t m_commandCount = 0;
    uint64_t m_gpuBytes = 0;

    std::unique_ptr<RHI::RHIBuffer> m_commandBuffer;
    std::unique_ptr<RHI::RHIBuffer> m_countBuffer;
    std::unique_ptr<RHI::RHIBuffer> m_stagingCommands;
    std::unique_ptr<RHI::RHIBuffer> m_zeroBuffer;
    RHI::RHIResourceState m_commandState = RHI::RHIResourceState::Common;
    RHI::RHIResourceState m_countState = RHI::RHIResourceState::Common;
    bool m_hasPendingCommands = false;
};

} // namespace Aether::Renderer
