#include "Renderer/Instancing/IndirectInstanceDrawer.h"

#include <algorithm>
#include <cstring>

#include "Renderer/Geometry/Mesh.h"
#include "RHI/RHIBuffer.h"

namespace Aether::Renderer
{

bool IndirectInstanceDrawer::Initialize(RHI::RHIDevice& device,
    uint32_t maxGroups, uint32_t maxInstancesPerGroup,
    MemoryBudgetManager* budget, std::string budgetId)
{
    Shutdown();
    m_device = &device;
    m_budget = budget;
    m_budgetId = std::move(budgetId);
    m_maxGroups = std::max(1u, maxGroups);
    m_maxInstancesPerGroup = std::max(1u, maxInstancesPerGroup);

    const uint32_t maxCommands = m_maxGroups * m_maxInstancesPerGroup;
    const uint64_t commandBytes = static_cast<uint64_t>(maxCommands) * sizeof(IndirectDrawCommand);
    const uint64_t countBytes = static_cast<uint64_t>(m_maxGroups) * sizeof(uint32_t);

    RHI::RHIBufferDesc commandDesc{};
    commandDesc.SizeInBytes = commandBytes;
    commandDesc.Usage = RHI::RHIBufferUsage::UnorderedAccess | RHI::RHIBufferUsage::Indirect;
    commandDesc.DebugName = "OW012IndirectCommands";
    m_commandBuffer = device.CreateBuffer(commandDesc);

    RHI::RHIBufferDesc countDesc{};
    countDesc.SizeInBytes = countBytes;
    countDesc.Usage = RHI::RHIBufferUsage::UnorderedAccess | RHI::RHIBufferUsage::Indirect;
    countDesc.DebugName = "OW012IndirectCounts";
    m_countBuffer = device.CreateBuffer(countDesc);

    RHI::RHIBufferDesc stagingDesc{};
    stagingDesc.SizeInBytes = commandBytes;
    stagingDesc.Usage = RHI::RHIBufferUsage::CopySource;
    stagingDesc.CPUAccessible = true;
    stagingDesc.DebugName = "OW012IndirectCommandStaging";
    m_stagingCommands = device.CreateBuffer(stagingDesc);

    RHI::RHIBufferDesc zeroDesc{};
    zeroDesc.SizeInBytes = countBytes;
    zeroDesc.Usage = RHI::RHIBufferUsage::CopySource;
    zeroDesc.CPUAccessible = true;
    zeroDesc.DebugName = "OW012IndirectZero";
    m_zeroBuffer = device.CreateBuffer(zeroDesc);

    if (!m_commandBuffer || !m_countBuffer || !m_stagingCommands || !m_zeroBuffer)
    {
        Shutdown();
        return false;
    }
    if (void* mapped = m_zeroBuffer->Map())
    {
        std::memset(mapped, 0, static_cast<std::size_t>(zeroDesc.SizeInBytes));
        m_zeroBuffer->Unmap();
    }
    else
    {
        Shutdown();
        return false;
    }
    m_gpuBytes = commandBytes + countBytes +
        m_stagingCommands->GetSizeInBytes() + m_zeroBuffer->GetSizeInBytes();
    UpdateBudget();
    return true;
}

void IndirectInstanceDrawer::Shutdown()
{
    if (m_budget && !m_budgetId.empty())
    {
        m_budget->Unregister(m_budgetId);
    }
    m_zeroBuffer.reset();
    m_stagingCommands.reset();
    m_countBuffer.reset();
    m_commandBuffer.reset();
    m_device = nullptr;
    m_budget = nullptr;
    m_budgetId.clear();
    m_maxGroups = 0;
    m_maxInstancesPerGroup = 0;
    m_commandCount = 0;
    m_gpuBytes = 0;
    m_commandState = RHI::RHIResourceState::Common;
    m_countState = RHI::RHIResourceState::Common;
    m_hasPendingCommands = false;
}

bool IndirectInstanceDrawer::UploadCommands(const std::vector<IndirectDrawCommand>& commands)
{
    if (!m_stagingCommands ||
        commands.size() > m_maxGroups * m_maxInstancesPerGroup)
    {
        return false;
    }
    if (!commands.empty())
    {
        void* mapped = m_stagingCommands->Map();
        if (!mapped)
        {
            return false;
        }
        std::memcpy(mapped, commands.data(), commands.size() * sizeof(IndirectDrawCommand));
        m_stagingCommands->Unmap();
    }
    m_commandCount = static_cast<uint32_t>(commands.size());
    m_hasPendingCommands = true;
    return true;
}

void IndirectInstanceDrawer::BeginFrame(RHI::RHICommandList& list)
{
    if (!IsInitialized())
    {
        return;
    }
    const RHI::RHIResourceState copyDest = RHI::RHIResourceState::CopyDest;
    const RHI::RHIResourceState indirect = RHI::RHIResourceState::IndirectArgument;
    list.TransitionBarrier(*m_commandBuffer, m_commandState, copyDest);
    list.TransitionBarrier(*m_countBuffer, m_countState, copyDest);
    if (m_hasPendingCommands && m_commandCount > 0u)
    {
        list.CopyBuffer(*m_commandBuffer, 0, *m_stagingCommands, 0,
            static_cast<uint64_t>(m_commandCount) * sizeof(IndirectDrawCommand));
        m_hasPendingCommands = false;
    }
    list.CopyBuffer(*m_countBuffer, 0, *m_zeroBuffer, 0,
        static_cast<uint64_t>(m_maxGroups) * sizeof(uint32_t));
    list.TransitionBarrier(*m_commandBuffer, copyDest, indirect);
    list.TransitionBarrier(*m_countBuffer, copyDest, indirect);
    m_commandState = indirect;
    m_countState = indirect;
}

void IndirectInstanceDrawer::Execute(RHI::RHICommandList& list,
    const std::vector<IndirectDrawBinding>& bindings,
    const std::function<void(RHI::RHICommandList&, uint32_t)>& bindResources)
{
    if (!IsInitialized())
    {
        return;
    }
    for (uint32_t i = 0; i < bindings.size(); ++i)
    {
        const IndirectDrawBinding& binding = bindings[i];
        if (binding.ArgByteOffset + sizeof(IndirectDrawCommand) >
            m_commandBuffer->GetSizeInBytes() ||
            binding.CountByteOffset + sizeof(uint32_t) > m_countBuffer->GetSizeInBytes())
        {
            continue;
        }
        if (binding.Geometry && binding.Geometry->IsInitialized())
        {
            list.SetVertexBuffer(0, binding.Geometry->GetVertexBuffer());
            list.SetIndexBuffer(binding.Geometry->GetIndexBuffer(), 0,
                RHI::RHIFormat::R32_UINT);
        }
        if (bindResources)
        {
            bindResources(list, i);
        }
        list.ExecuteIndirectDrawIndexed(
            *m_commandBuffer, binding.ArgByteOffset,
            binding.MaxCommandCount,
            binding.UseCountBuffer ? m_countBuffer.get() : nullptr,
            binding.CountByteOffset);
    }
}

void IndirectInstanceDrawer::EndFrame(RHI::RHICommandList& list)
{
    if (!IsInitialized())
    {
        return;
    }
    const RHI::RHIResourceState common = RHI::RHIResourceState::Common;
    list.TransitionBarrier(*m_commandBuffer, m_commandState, common);
    list.TransitionBarrier(*m_countBuffer, m_countState, common);
    m_commandState = common;
    m_countState = common;
}

void IndirectInstanceDrawer::UpdateBudget()
{
    if (m_budget && !m_budgetId.empty())
    {
        m_budget->Register(m_budgetId, m_gpuBytes);
    }
}

} // namespace Aether::Renderer
