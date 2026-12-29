#include "Renderer/Texture/VirtualTexture.h"

#include <algorithm>
#include <cstring>
#include <set>

#include "Core/Logging/Log.h"
#include "Renderer/Optimization/GpuResourcePool.h"
#include "Renderer/PostProcess/FullscreenPass.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHIContext.h"

namespace Aether::Renderer
{

namespace
{

constexpr uint32_t kDescriptorPageTableSRV = 0u;
constexpr uint32_t kDescriptorAtlasSRV = 1u;
constexpr uint32_t kDescriptorFallbackSRV = 2u;
constexpr uint32_t kDescriptorFeedbackRawSRV = 3u;
constexpr uint32_t kDescriptorFeedbackRawUAV = 4u;
constexpr uint32_t kDescriptorFeedbackResolvedUAV = 5u;
constexpr uint32_t kDescriptorHeapCapacity = 8u;

RHI::RHIDescriptorRangeDesc MakeRange(
    RHI::RHIDescriptorType type, uint32_t baseRegister, uint32_t count)
{
    RHI::RHIDescriptorRangeDesc range{};
    range.Type = type;
    range.BaseRegister = baseRegister;
    range.Count = count;
    range.RegisterSpace = 0u;
    return range;
}

bool WriteMappedBytes(RHI::RHIBuffer& buffer, const void* data, uint64_t byteCount)
{
    void* mapped = buffer.Map();
    if (!mapped)
    {
        return false;
    }
    std::memcpy(mapped, data, static_cast<std::size_t>(byteCount));
    buffer.Unmap();
    return true;
}

} // namespace

static_assert(sizeof(VirtualTextureConstants) == 64u,
    "VirtualTextureConstants must match the 4x16-byte HLSL cbuffer");

VirtualTextureConstants VirtualTextureConstants::MakeDefault(
    const VirtualTextureConfig& config, bool vtActive) noexcept
{
    VirtualTextureConstants c{};
    c.VTParams = {
        static_cast<float>(config.RootPageCount),
        static_cast<float>(config.MipCount),
        static_cast<float>(config.PageSize),
        vtActive ? 1.0f : 0.0f
    };
    c.FeedbackParams = {
        static_cast<float>(config.FeedbackWidth),
        static_cast<float>(config.FeedbackHeight),
        1.0f, 0.0f
    };
    c.UVParams = { 1.0f, 1.0f, 0.0f, 0.0f };
    c.Flags = { config.GetMaxMipLevel(), vtActive ? 1u : 0u, 0u, 0u };
    return c;
}

// ---------------------------------------------------------------------------
// VirtualTextureSystem (pure CPU residency)
// ---------------------------------------------------------------------------

bool VirtualTextureSystem::Initialize(const VirtualTextureConfig& config, bool optIn)
{
    Shutdown();
    if (!config.Validate())
    {
        m_fallbackReason = VirtualTextureFallbackReason::InvalidConfig;
        return false;
    }

    if (!m_pool.Initialize(config.PhysicalPageCount, config.PageSize) ||
        !m_pageTable.Initialize(config, m_pool) ||
        !m_feedback.Initialize(config.MipCount, config.RootPageCount))
    {
        Shutdown();
        m_fallbackReason = VirtualTextureFallbackReason::InvalidConfig;
        return false;
    }

    m_config = config;
    m_active = optIn;
    m_fallbackReason = optIn
        ? VirtualTextureFallbackReason::None
        : VirtualTextureFallbackReason::DisabledByConfig;
    return true;
}

void VirtualTextureSystem::Shutdown() noexcept
{
    m_pendingRequests.clear();
    m_pageTableEntries.clear();
    m_pageTable.Shutdown();
    m_pool.Shutdown();
    m_feedback.Shutdown();
    m_feedbackRawEntries = 0u;
    m_feedbackUniqueRequests = 0u;
    m_fallbackSamples = 0u;
    m_active = false;
    m_fallbackReason = VirtualTextureFallbackReason::None;
}

void VirtualTextureSystem::DisableWithFallback(
    VirtualTextureFallbackReason reason) noexcept
{
    m_active = false;
    m_fallbackReason = reason;
    m_pendingRequests.clear();
    m_pageTableEntries.clear();
}

std::vector<VirtualTextureUploadRequest> VirtualTextureSystem::UpdateFromFeedback(
    const uint32_t* raw, std::size_t count)
{
    std::vector<VirtualTextureUploadRequest> uploads;
    if (!IsActive())
    {
        return uploads;
    }

    const VirtualTextureFeedbackResult parsed = m_feedback.Parse(raw, count);
    m_feedbackRawEntries += parsed.RawEntries;
    m_feedbackUniqueRequests += parsed.UniqueEntries;

    std::vector<VirtualPageKey> candidates =
        VirtualTextureFeedback::MergeUnique(m_pendingRequests, parsed.Requests);
    m_pendingRequests.clear();

    const uint32_t loadBudget = std::max(1u, m_config.MaxLoadsPerFrame);
    uint32_t loaded = 0u;
    std::vector<VirtualPageKey> remaining;
    std::set<VirtualPageKey> evictedPages;
    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        const VirtualPageKey& key = candidates[i];
        uint32_t evictedSlot = VirtualTexturePageTable::kInvalidSlot;
        uint32_t assignedSlot = VirtualTexturePageTable::kInvalidSlot;
        VirtualPageKey evictedKey{ UINT32_MAX, 0u, 0u };
        if (m_pageTable.Map(key, &evictedSlot, &assignedSlot, &evictedKey))
        {
            if (evictedSlot != VirtualTexturePageTable::kInvalidSlot &&
                evictedKey.MipLevel != UINT32_MAX)
            {
                // A forcibly evicted page must be re-requested next frame.
                evictedPages.insert(evictedKey);
            }
            VirtualTextureUploadRequest request{};
            request.Key = key;
            request.PhysicalSlot = assignedSlot;
            request.PageTableIndex = m_pageTable.PageTableIndex(key);
            request.MipLevel = key.MipLevel;
            uploads.push_back(request);
            ++loaded;
            if (loaded >= loadBudget)
            {
                remaining.assign(candidates.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                                 candidates.end());
                break;
            }
        }
        else
        {
            m_pageTable.Touch(key);
        }
    }
    std::vector<VirtualPageKey> reRequests(evictedPages.begin(), evictedPages.end());
    m_pendingRequests = VirtualTextureFeedback::MergeUnique(remaining, reRequests);
    return uploads;
}

VirtualTextureSample VirtualTextureSystem::ResolveUV(
    float u, float v, uint32_t desiredMip) const
{
    VirtualTextureSample sample{};
    if (!IsActive())
    {
        ++m_fallbackSamples;
        return sample;
    }

    const float wrappedU = u - std::floor(u);
    const float wrappedV = v - std::floor(v);
    const uint32_t maxMip = m_config.GetMaxMipLevel();
    const uint32_t startMip = std::min(desiredMip, maxMip);

    for (uint32_t mip = startMip; mip <= maxMip; ++mip)
    {
        const uint32_t dim = m_pageTable.PagesPerRow(mip);
        if (dim == 0u)
        {
            break;
        }
        const float scaledU = wrappedU * static_cast<float>(dim);
        const float scaledV = wrappedV * static_cast<float>(dim);
        const uint32_t pageX = std::min(static_cast<uint32_t>(scaledU), dim - 1u);
        const uint32_t pageY = std::min(static_cast<uint32_t>(scaledV), dim - 1u);
        const uint32_t slot = m_pageTable.GetPhysicalSlot({ mip, pageX, pageY });
        if (slot != VirtualTexturePageTable::kInvalidSlot)
        {
            sample.Valid = true;
            sample.UsedCoarserMip = mip > startMip;
            sample.PhysicalSlot = slot;
            sample.MipLevel = mip;
            sample.LocalU = scaledU - static_cast<float>(pageX);
            sample.LocalV = scaledV - static_cast<float>(pageY);
            return sample;
        }
    }

    ++m_fallbackSamples;
    return sample;
}

uint32_t VirtualTextureSystem::BuildPageTable(std::vector<uint32_t>& outEntries) const
{
    return m_pageTable.BuildPageTableEntries(outEntries);
}

VirtualTextureStats VirtualTextureSystem::GetStats() const noexcept
{
    VirtualTextureStats stats{};
    stats.ResidentPages = m_pageTable.GetResidentCount();
    stats.PhysicalSlots = m_pool.GetSlotCount();
    stats.FreeSlots = m_pool.GetFreeCount();
    stats.FeedbackRawEntries = m_feedbackRawEntries;
    stats.FeedbackUniqueRequests = m_feedbackUniqueRequests;
    stats.Mappings = m_pageTable.GetMapCount();
    stats.Evictions = m_pool.GetEvictionCount() + m_pageTable.GetEvictionCount();
    stats.FallbackSamples = m_fallbackSamples;
    stats.FallbackReason = m_fallbackReason;
    return stats;
}

// ---------------------------------------------------------------------------
// VirtualTextureRenderer (opt-in GPU integration)
// ---------------------------------------------------------------------------

void VirtualTextureRenderer::ResetDescriptors() noexcept
{
    m_device = nullptr;
    m_vtActive = false;
    m_vrsActive = false;
    m_hardwareFeedback = false;
    m_seeded = false;
    m_feedbackCleared = false;
    m_hasFeedbackReadback = false;
    m_feedbackEntryCount = 0u;
    m_feedbackRawState = RHI::RHIResourceState::Common;
    m_feedbackResolvedState = RHI::RHIResourceState::Common;
    m_atlas.reset();
    m_fallbackTexture.reset();
    m_pageTableBuffer.reset();
    m_feedbackRaw.reset();
    m_feedbackResolved.reset();
    m_feedbackReadback.reset();
    m_graphicsCB.reset();
    m_resolveCB.reset();
    m_resourceHeap.reset();
    m_graphicsSignature.reset();
    m_fallbackSignature.reset();
    m_computeSignature.reset();
    m_samplePipeline.reset();
    m_fallbackPipeline.reset();
    m_resolvePipeline.reset();
    m_vsBytecode.clear();
    m_samplePsBytecode.clear();
    m_fallbackPsBytecode.clear();
    m_resolveCsBytecode.clear();
    m_pageTableEntries.clear();
    m_system.Shutdown();
}

void VirtualTextureRenderer::Shutdown() noexcept
{
    ResetDescriptors();
}

bool VirtualTextureRenderer::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const VirtualTextureRenderConfig& config,
    const VirtualTextureDeviceCaps& caps,
    bool virtualTextureOptIn,
    bool vrsOptIn,
    const std::string& fullscreenVSPath,
    const std::string& sampleShaderPath,
    const std::string& feedbackShaderPath)
{
    Shutdown();
    m_device = &device;
    m_caps = caps;
    m_config = config.Residency;
    m_vrsActive = vrsOptIn && caps.SupportsVrsTier1();
    m_hardwareFeedback = virtualTextureOptIn && caps.SupportsSamplerFeedback() &&
                         !config.ForceSoftwareFeedback;
    m_vtActive = virtualTextureOptIn && config.Residency.Validate();
    m_feedbackEntryCount = config.Residency.FeedbackWidth *
                           config.Residency.FeedbackHeight;

    // CPU-side page table must exist before GPU page-table buffer sizing.
    m_system.Initialize(m_config, m_vtActive);
    if (!m_vtActive && virtualTextureOptIn)
    {
        m_system.DisableWithFallback(
            m_config.Validate()
                ? VirtualTextureFallbackReason::UnsupportedDevice
                : VirtualTextureFallbackReason::InvalidConfig);
    }

    if (!CreateFallbackResources(device, compiler, fullscreenVSPath, sampleShaderPath))
    {
        Shutdown();
        return false;
    }

    if (m_vtActive && !CreateVirtualTextureResources(
            device, compiler, sampleShaderPath, feedbackShaderPath))
    {
        // Silent fallback on unsupported or resource-constrained devices.
        m_vtActive = false;
        m_system.DisableWithFallback(VirtualTextureFallbackReason::ResourceAllocationFailed);
    }
    return true;
}

bool VirtualTextureRenderer::CreateFallbackResources(
    RHI::RHIDevice& device, ShaderCompiler& compiler,
    const std::string& fullscreenVSPath, const std::string& sampleShaderPath)
{
    const ShaderCompileResult vs =
        compiler.CompileFile(fullscreenVSPath, "VSMain", "vs_6_0");
    const ShaderCompileResult fallbackPs =
        compiler.CompileFile(sampleShaderPath, "VTDirectPS", "ps_6_0");
    if (!vs.Success || !fallbackPs.Success)
    {
        AETHER_LOG_ERROR("VirtualTexture", "Fullscreen VS or VTDirectPS compile failed: ",
            vs.Success ? fallbackPs.Diagnostics : vs.Diagnostics);
        return false;
    }
    m_vsBytecode = std::move(vs.Bytecode);
    m_fallbackPsBytecode = std::move(fallbackPs.Bytecode);

    RHI::RHIBufferDesc cbDesc{};
    cbDesc.SizeInBytes = sizeof(VirtualTextureConstants);
    cbDesc.Usage = RHI::RHIBufferUsage::Constant;
    cbDesc.CPUAccessible = true;
    cbDesc.DebugName = "VirtualTextureGraphicsCB";
    m_graphicsCB = device.CreateBuffer(cbDesc);
    if (!m_graphicsCB)
    {
        return false;
    }
    const VirtualTextureConstants initial =
        VirtualTextureConstants::MakeDefault(m_config, false);
    if (!WriteMappedBytes(*m_graphicsCB, &initial, sizeof(initial)))
    {
        return false;
    }

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    heapDesc.Capacity = kDescriptorHeapCapacity;
    heapDesc.ShaderVisible = true;
    m_resourceHeap = device.CreateDescriptorHeap(heapDesc);
    if (!m_resourceHeap)
    {
        return false;
    }

    RHI::RHITextureDesc fallbackDesc{};
    fallbackDesc.Width = 4u;
    fallbackDesc.Height = 4u;
    fallbackDesc.Format = RHI::RHIFormat::R8G8B8A8_UNORM;
    fallbackDesc.Usage = RHI::RHITextureUsage::ShaderResource |
                         RHI::RHITextureUsage::CopyDest;
    fallbackDesc.InitialState = RHI::RHIResourceState::ShaderResource;
    fallbackDesc.DebugName = "VirtualTextureFallbackTile";
    m_fallbackTexture = device.CreateTexture(fallbackDesc);
    if (!m_fallbackTexture ||
        !m_resourceHeap->CreateShaderResourceView(
            *m_fallbackTexture, kDescriptorFallbackSRV).Valid)
    {
        return false;
    }

    // 4x4 neutral checker fallback tile.
    std::array<uint8_t, 4u * 4u * 4u> checker{};
    for (uint32_t y = 0; y < 4u; ++y)
    {
        for (uint32_t x = 0; x < 4u; ++x)
        {
            const uint8_t shade = ((x + y) & 1u) != 0u ? 176u : 96u;
            const std::size_t offset = (static_cast<std::size_t>(y) * 4u + x) * 4u;
            checker[offset + 0u] = shade;
            checker[offset + 1u] = shade;
            checker[offset + 2u] = shade;
            checker[offset + 3u] = 255u;
        }
    }
    constexpr uint32_t kRowPitch = 256u;
    auto upload = GlobalUploadBufferPool().Acquire(device, kRowPitch * 4u);
    auto uploadList = device.CreateCommandList(RHI::RHICommandQueueType::Direct);
    auto uploadQueue = device.CreateCommandQueue(RHI::RHICommandQueueType::Direct);
    auto uploadFence = device.CreateFence();
    if (!upload || !uploadList || !uploadQueue || !uploadFence)
    {
        return false;
    }
    uint8_t* mapped = static_cast<uint8_t*>(upload->Map());
    if (!mapped)
    {
        return false;
    }
    for (uint32_t row = 0; row < 4u; ++row)
    {
        std::memcpy(mapped + static_cast<std::size_t>(row) * kRowPitch,
                    checker.data() + static_cast<std::size_t>(row) * 16u, 16u);
    }
    upload->Unmap();
    if (!uploadList->Reset())
    {
        return false;
    }
    uploadList->TransitionBarrier(*m_fallbackTexture,
        RHI::RHIResourceState::ShaderResource, RHI::RHIResourceState::CopyDest);
    uploadList->CopyBufferToTexture(
        *upload, *m_fallbackTexture, 4u, 4u, 0u, 0u, RHI::RHIFormat::R8G8B8A8_UNORM);
    uploadList->TransitionBarrier(*m_fallbackTexture,
        RHI::RHIResourceState::CopyDest, RHI::RHIResourceState::ShaderResource);
    if (!uploadList->Close())
    {
        return false;
    }
    const uint64_t fenceValue = uploadFence->GetCompletedValue() + 1u;
    uploadQueue->Execute(*uploadList);
    uploadQueue->Signal(*uploadFence, fenceValue);
    if (!uploadFence->Wait(fenceValue))
    {
        return false;
    }

    RHI::RHIRootSignatureDesc signatureDesc{};
    signatureDesc.RootConstantBufferCount = 1u;
    RHI::RHIDescriptorTableDesc table{};
    table.Visibility = RHI::RHIShaderVisibility::Pixel;
    table.Ranges.push_back(MakeRange(RHI::RHIDescriptorType::SRV, 2u, 1u));
    signatureDesc.Tables.push_back(table);
    signatureDesc.StaticSamplers.push_back(
        FullscreenPass::MakeSampler(0u, false, false, true));
    m_fallbackSignature = device.CreateRootSignature(signatureDesc);

    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = m_fallbackSignature.get();
    pipelineDesc.VertexShader = {
        m_vsBytecode.data(), static_cast<uint32_t>(m_vsBytecode.size()) };
    pipelineDesc.PixelShader = {
        m_fallbackPsBytecode.data(), static_cast<uint32_t>(m_fallbackPsBytecode.size()) };
    pipelineDesc.ColorTargetFormats = { RHI::RHIFormat::R8G8B8A8_UNORM };
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    pipelineDesc.DepthTestEnabled = false;
    pipelineDesc.DepthWriteEnabled = false;
    m_fallbackPipeline = device.CreateGraphicsPipeline(pipelineDesc);
    return m_fallbackSignature && m_fallbackPipeline;
}

bool VirtualTextureRenderer::CreateVirtualTextureResources(
    RHI::RHIDevice& device, ShaderCompiler& compiler,
    const std::string& sampleShaderPath, const std::string& feedbackShaderPath)
{
    const ShaderCompileResult samplePs =
        compiler.CompileFile(sampleShaderPath, "VTSamplePS", "ps_6_0");
    const ShaderCompileResult resolveCs =
        compiler.CompileFile(feedbackShaderPath, "FeedbackResolveCS", "cs_6_0");
    if (!samplePs.Success || !resolveCs.Success)
    {
        AETHER_LOG_WARNING("VirtualTexture",
            "Virtual Texture shaders unavailable, using ordinary sampling: ",
            samplePs.Success ? resolveCs.Diagnostics : samplePs.Diagnostics);
        return false;
    }
    m_samplePsBytecode = std::move(samplePs.Bytecode);
    m_resolveCsBytecode = std::move(resolveCs.Bytecode);

    RHI::RHITextureDesc atlasDesc{};
    atlasDesc.Width = m_config.PageSize;
    atlasDesc.Height = m_config.PageSize;
    atlasDesc.DepthOrArraySize = static_cast<uint16_t>(m_config.PhysicalPageCount);
    atlasDesc.MipLevels = 1u;
    atlasDesc.Format = RHI::RHIFormat::R8G8B8A8_UNORM;
    atlasDesc.Usage = RHI::RHITextureUsage::ShaderResource |
                      RHI::RHITextureUsage::CopyDest;
    atlasDesc.InitialState = RHI::RHIResourceState::ShaderResource;
    atlasDesc.DebugName = "VirtualTexturePhysicalAtlas";
    m_atlas = device.CreateTexture(atlasDesc);

    const uint32_t pageTableEntries = m_system.GetPageTable().GetTotalEntryCount();
    RHI::RHIBufferDesc pageTableDesc{};
    pageTableDesc.SizeInBytes = static_cast<uint64_t>(pageTableEntries) * 4u;
    pageTableDesc.Usage = RHI::RHIBufferUsage::Structured |
                          RHI::RHIBufferUsage::CopyDest;
    pageTableDesc.StructureByteStride = 4u;
    pageTableDesc.CPUAccessible = true;
    pageTableDesc.DebugName = "VirtualTexturePageTable";
    m_pageTableBuffer = device.CreateBuffer(pageTableDesc);

    const uint64_t feedbackBytes = static_cast<uint64_t>(m_feedbackEntryCount) * 4u;
    RHI::RHIBufferDesc rawDesc{};
    rawDesc.SizeInBytes = feedbackBytes;
    rawDesc.Usage = RHI::RHIBufferUsage::Structured |
                    RHI::RHIBufferUsage::UnorderedAccess |
                    RHI::RHIBufferUsage::CopyDest;
    rawDesc.StructureByteStride = 4u;
    rawDesc.DebugName = "VirtualTextureFeedbackRaw";
    m_feedbackRaw = device.CreateBuffer(rawDesc);

    RHI::RHIBufferDesc resolvedDesc{};
    resolvedDesc.SizeInBytes = feedbackBytes;
    resolvedDesc.Usage = RHI::RHIBufferUsage::Structured |
                         RHI::RHIBufferUsage::UnorderedAccess |
                         RHI::RHIBufferUsage::CopySource |
                         RHI::RHIBufferUsage::CopyDest;
    resolvedDesc.StructureByteStride = 4u;
    resolvedDesc.DebugName = "VirtualTextureFeedbackResolved";
    m_feedbackResolved = device.CreateBuffer(resolvedDesc);

    RHI::RHIBufferDesc readbackDesc{};
    readbackDesc.SizeInBytes = feedbackBytes;
    readbackDesc.Usage = RHI::RHIBufferUsage::Readback |
                         RHI::RHIBufferUsage::CopyDest;
    readbackDesc.CPUAccessible = true;
    readbackDesc.DebugName = "VirtualTextureFeedbackReadback";
    m_feedbackReadback = device.CreateBuffer(readbackDesc);

    RHI::RHIBufferDesc resolveCbDesc{};
    resolveCbDesc.SizeInBytes = 16u;
    resolveCbDesc.Usage = RHI::RHIBufferUsage::Constant;
    resolveCbDesc.CPUAccessible = true;
    resolveCbDesc.DebugName = "VirtualTextureFeedbackResolveCB";
    m_resolveCB = device.CreateBuffer(resolveCbDesc);

    if (!m_atlas || !m_pageTableBuffer || !m_feedbackRaw ||
        !m_feedbackResolved || !m_feedbackReadback || !m_resolveCB)
    {
        return false;
    }

    if (!m_resourceHeap->CreateStructuredBufferSRV(
            *m_pageTableBuffer, kDescriptorPageTableSRV).Valid ||
        !m_resourceHeap->CreateShaderResourceView(*m_atlas, kDescriptorAtlasSRV).Valid ||
        !m_resourceHeap->CreateStructuredBufferSRV(
            *m_feedbackRaw, kDescriptorFeedbackRawSRV).Valid ||
        !m_resourceHeap->CreateRawBufferUAV(
            *m_feedbackRaw, kDescriptorFeedbackRawUAV).Valid ||
        !m_resourceHeap->CreateStructuredBufferUAV(
            *m_feedbackResolved, kDescriptorFeedbackResolvedUAV).Valid)
    {
        return false;
    }

    RHI::RHIRootSignatureDesc graphicsDesc{};
    graphicsDesc.RootConstantBufferCount = 1u;
    RHI::RHIDescriptorTableDesc srvTable{};
    srvTable.Visibility = RHI::RHIShaderVisibility::Pixel;
    srvTable.Ranges.push_back(MakeRange(RHI::RHIDescriptorType::SRV, 0u, 3u));
    graphicsDesc.Tables.push_back(srvTable);
    RHI::RHIDescriptorTableDesc uavTable{};
    uavTable.Visibility = RHI::RHIShaderVisibility::Pixel;
    uavTable.Ranges.push_back(MakeRange(RHI::RHIDescriptorType::UAV, 0u, 1u));
    graphicsDesc.Tables.push_back(uavTable);
    graphicsDesc.StaticSamplers.push_back(
        FullscreenPass::MakeSampler(0u, false, false, true));
    m_graphicsSignature = device.CreateRootSignature(graphicsDesc);

    RHI::RHIGraphicsPipelineDesc sampleDesc{};
    sampleDesc.RootSignature = m_graphicsSignature.get();
    sampleDesc.VertexShader = {
        m_vsBytecode.data(), static_cast<uint32_t>(m_vsBytecode.size()) };
    sampleDesc.PixelShader = {
        m_samplePsBytecode.data(), static_cast<uint32_t>(m_samplePsBytecode.size()) };
    sampleDesc.ColorTargetFormats = { RHI::RHIFormat::R8G8B8A8_UNORM };
    sampleDesc.CullMode = RHI::RHICullMode::None;
    sampleDesc.DepthTestEnabled = false;
    sampleDesc.DepthWriteEnabled = false;
    m_samplePipeline = device.CreateGraphicsPipeline(sampleDesc);

    RHI::RHIRootSignatureDesc computeDesc{};
    computeDesc.RootConstantBufferCount = 1u;
    RHI::RHIDescriptorTableDesc computeSrvTable{};
    computeSrvTable.Visibility = RHI::RHIShaderVisibility::Compute;
    computeSrvTable.Ranges.push_back(MakeRange(RHI::RHIDescriptorType::SRV, 0u, 1u));
    computeDesc.Tables.push_back(computeSrvTable);
    RHI::RHIDescriptorTableDesc computeUavTable{};
    computeUavTable.Visibility = RHI::RHIShaderVisibility::Compute;
    computeUavTable.Ranges.push_back(MakeRange(RHI::RHIDescriptorType::UAV, 0u, 1u));
    computeDesc.Tables.push_back(computeUavTable);
    m_computeSignature = device.CreateRootSignature(computeDesc);

    RHI::RHIComputePipelineDesc resolveDesc{};
    resolveDesc.RootSignature = m_computeSignature.get();
    resolveDesc.ComputeShader = {
        m_resolveCsBytecode.data(), static_cast<uint32_t>(m_resolveCsBytecode.size()) };
    m_resolvePipeline = device.CreateComputePipeline(resolveDesc);

    if (!m_graphicsSignature || !m_samplePipeline ||
        !m_computeSignature || !m_resolvePipeline)
    {
        return false;
    }

    const std::array<uint32_t, 4> resolveParams = {
        m_feedbackEntryCount, m_config.MipCount, m_config.RootPageCount, 0u };
    if (!WriteMappedBytes(*m_resolveCB, resolveParams.data(), sizeof(resolveParams)))
    {
        return false;
    }

    m_pageTableEntries.assign(pageTableEntries, 0u);
    m_feedbackRawState = RHI::RHIResourceState::Common;
    m_feedbackResolvedState = RHI::RHIResourceState::Common;
    return UploadPageTable();
}

bool VirtualTextureRenderer::SetConstants(const VirtualTextureConstants& constants)
{
    if (!m_graphicsCB)
    {
        return false;
    }
    return WriteMappedBytes(*m_graphicsCB, &constants, sizeof(constants));
}

bool VirtualTextureRenderer::UploadPhysicalPage(
    RHI::RHICommandQueue& queue, RHI::RHIFence& fence,
    uint32_t physicalSlot, const uint8_t* rgbaPixels, uint64_t byteCount)
{
    if (!m_vtActive || !m_device || !m_atlas ||
        physicalSlot >= m_config.PhysicalPageCount || !rgbaPixels)
    {
        return false;
    }
    const uint64_t required =
        static_cast<uint64_t>(m_config.PageSize) * m_config.PageSize * 4u;
    if (byteCount < required)
    {
        return false;
    }

    const uint32_t rowPitch = (m_config.PageSize * 4u + 255u) & ~255u;
    auto upload = GlobalUploadBufferPool().Acquire(
        *m_device, static_cast<uint64_t>(rowPitch) * m_config.PageSize);
    auto list = m_device->CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!upload || !list)
    {
        return false;
    }
    uint8_t* mapped = static_cast<uint8_t*>(upload->Map());
    if (!mapped)
    {
        return false;
    }
    for (uint32_t row = 0; row < m_config.PageSize; ++row)
    {
        std::memcpy(mapped + static_cast<uint64_t>(row) * rowPitch,
                    rgbaPixels + static_cast<uint64_t>(row) * m_config.PageSize * 4u,
                    static_cast<std::size_t>(m_config.PageSize) * 4u);
    }
    upload->Unmap();

    if (!list->Reset())
    {
        return false;
    }
    list->TransitionBarrier(*m_atlas,
        RHI::RHIResourceState::ShaderResource, RHI::RHIResourceState::CopyDest);
    list->CopyBufferToTexture(*upload, *m_atlas,
        m_config.PageSize, m_config.PageSize, physicalSlot, 0u,
        RHI::RHIFormat::R8G8B8A8_UNORM);
    list->TransitionBarrier(*m_atlas,
        RHI::RHIResourceState::CopyDest, RHI::RHIResourceState::ShaderResource);
    if (!list->Close())
    {
        return false;
    }
    const uint64_t fenceValue = fence.GetCompletedValue() + 1u;
    queue.Execute(*list);
    queue.Signal(fence, fenceValue);
    return fence.Wait(fenceValue);
}

bool VirtualTextureRenderer::UploadPageTable()
{
    if (!m_vtActive || !m_pageTableBuffer ||
        m_system.BuildPageTable(m_pageTableEntries) == 0u)
    {
        return false;
    }
    return WriteMappedBytes(*m_pageTableBuffer, m_pageTableEntries.data(),
                            static_cast<uint64_t>(m_pageTableEntries.size()) * 4u);
}

void VirtualTextureRenderer::RecordSamplePass(RHI::RHICommandList& commandList) const
{
    if (!m_fallbackSignature || !m_fallbackPipeline || !m_resourceHeap)
    {
        return;
    }
    commandList.SetDescriptorHeap(*m_resourceHeap);
    if (m_vtActive && m_graphicsSignature && m_samplePipeline)
    {
        commandList.SetRootSignature(*m_graphicsSignature);
        commandList.SetPipelineState(*m_samplePipeline);
        commandList.SetGraphicsRootConstantBuffer(0u, *m_graphicsCB);
        commandList.SetGraphicsRootDescriptorTable(1u, *m_resourceHeap,
            kDescriptorPageTableSRV);
        commandList.SetGraphicsRootDescriptorTable(2u, *m_resourceHeap,
            kDescriptorFeedbackRawUAV);
    }
    else
    {
        commandList.SetRootSignature(*m_fallbackSignature);
        commandList.SetPipelineState(*m_fallbackPipeline);
        commandList.SetGraphicsRootConstantBuffer(0u, *m_graphicsCB);
        commandList.SetGraphicsRootDescriptorTable(1u, *m_resourceHeap,
            kDescriptorFallbackSRV);
    }
    commandList.Draw(3u);
}

void VirtualTextureRenderer::RecordFeedbackResolve(
    RHI::RHICommandList& commandList) const
{
    if (!m_vtActive || !m_computeSignature || !m_resolvePipeline ||
        !m_resourceHeap || !m_resolveCB)
    {
        return;
    }
    commandList.SetDescriptorHeap(*m_resourceHeap);
    commandList.SetComputeRootSignature(*m_computeSignature);
    commandList.SetComputePipelineState(*m_resolvePipeline);
    commandList.SetComputeRootConstantBuffer(0u, *m_resolveCB);
    commandList.SetComputeRootDescriptorTable(1u, *m_resourceHeap,
        kDescriptorFeedbackRawSRV);
    commandList.SetComputeRootDescriptorTable(2u, *m_resourceHeap,
        kDescriptorFeedbackResolvedUAV);
    commandList.DispatchCompute((m_feedbackEntryCount + 63u) / 64u);
}

bool VirtualTextureRenderer::SeedRootPages(
    RHI::RHICommandQueue& queue, RHI::RHIFence& fence,
    const TileProvider& tileProvider)
{
    const uint32_t maxMip = m_config.GetMaxMipLevel();
    const uint32_t dim = m_config.RootPageCount;
    std::vector<uint32_t> seed;
    seed.reserve(static_cast<std::size_t>(dim) * dim);
    for (uint32_t y = 0; y < dim; ++y)
    {
        for (uint32_t x = 0; x < dim; ++x)
        {
            seed.push_back(VirtualTextureFeedback::Encode(
                x, y, maxMip, VirtualTextureFeedbackStatus::Request));
        }
    }
    const auto uploads = m_system.UpdateFromFeedback(seed.data(), seed.size());
    for (const auto& request : uploads)
    {
        if (!tileProvider)
        {
            continue;
        }
        std::vector<uint8_t> tile;
        if (tileProvider(request, tile) &&
            !UploadPhysicalPage(queue, fence, request.PhysicalSlot,
                tile.data(), tile.size()))
        {
            return false;
        }
    }
    m_seeded = true;
    return m_system.GetStats().ResidentPages > 0u;
}

bool VirtualTextureRenderer::ConsumePendingFeedback(
    RHI::RHICommandQueue& queue, RHI::RHIFence& fence,
    const TileProvider& tileProvider)
{
    const void* mapped = m_feedbackReadback->Map();
    if (!mapped)
    {
        return false;
    }
    const std::size_t entryBytes = static_cast<std::size_t>(m_feedbackEntryCount) * 4u;
    std::vector<uint32_t> raw(m_feedbackEntryCount, 0u);
    std::memcpy(raw.data(), mapped, entryBytes);
    m_feedbackReadback->Unmap();
    m_hasFeedbackReadback = false;

    const auto uploads = m_system.UpdateFromFeedback(raw.data(), raw.size());
    for (const auto& request : uploads)
    {
        if (!tileProvider)
        {
            continue;
        }
        std::vector<uint8_t> tile;
        if (tileProvider(request, tile) &&
            !UploadPhysicalPage(queue, fence, request.PhysicalSlot,
                tile.data(), tile.size()))
        {
            return false;
        }
    }
    return true;
}

bool VirtualTextureRenderer::ClearFeedbackBuffers(
    RHI::RHICommandQueue& queue, RHI::RHIFence& fence)
{
    const uint64_t bytes = static_cast<uint64_t>(m_feedbackEntryCount) * 4u;
    if (bytes == 0u)
    {
        return false;
    }
    auto upload = GlobalUploadBufferPool().Acquire(*m_device, bytes);
    auto list = m_device->CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!upload || !list)
    {
        return false;
    }
    uint8_t* mapped = static_cast<uint8_t*>(upload->Map());
    if (!mapped)
    {
        return false;
    }
    std::memset(mapped, 0, static_cast<std::size_t>(bytes));
    upload->Unmap();
    if (!list->Reset())
    {
        return false;
    }
    list->TransitionBarrier(*m_feedbackRaw, m_feedbackRawState,
        RHI::RHIResourceState::CopyDest);
    list->CopyBuffer(*m_feedbackRaw, 0u, *upload, 0u, bytes);
    list->TransitionBarrier(*m_feedbackRaw, RHI::RHIResourceState::CopyDest,
        RHI::RHIResourceState::Common);
    list->TransitionBarrier(*m_feedbackResolved, m_feedbackResolvedState,
        RHI::RHIResourceState::CopyDest);
    list->CopyBuffer(*m_feedbackResolved, 0u, *upload, 0u, bytes);
    list->TransitionBarrier(*m_feedbackResolved, RHI::RHIResourceState::CopyDest,
        RHI::RHIResourceState::Common);
    if (!list->Close())
    {
        return false;
    }
    const uint64_t fenceValue = fence.GetCompletedValue() + 1u;
    queue.Execute(*list);
    queue.Signal(fence, fenceValue);
    if (!fence.Wait(fenceValue))
    {
        return false;
    }
    m_feedbackRawState = RHI::RHIResourceState::Common;
    m_feedbackResolvedState = RHI::RHIResourceState::Common;
    m_feedbackCleared = true;
    return true;
}

bool VirtualTextureRenderer::RenderFrame(
    RHI::RHICommandQueue& queue, RHI::RHIFence& fence,
    RHI::RHIDescriptorHandle rtv, uint32_t width, uint32_t height,
    const VirtualTextureConstants& constants,
    const TileProvider& tileProvider)
{
    if (!m_device || !m_fallbackPipeline || !SetConstants(constants))
    {
        return false;
    }

    if (m_vtActive)
    {
        if (!m_feedbackCleared && !ClearFeedbackBuffers(queue, fence))
        {
            return false;
        }
        if (!m_hasFeedbackReadback)
        {
            if (!SeedRootPages(queue, fence, tileProvider))
            {
                return false;
            }
        }
        else if (!ConsumePendingFeedback(queue, fence, tileProvider))
        {
            return false;
        }
        if (!UploadPageTable())
        {
            return false;
        }
    }

    auto list = m_device->CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!list || !list->Reset())
    {
        return false;
    }
    list->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    list->SetScissorRect(0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height));
    list->SetRenderTarget(rtv);

    if (m_vtActive)
    {
        list->TransitionBarrier(*m_feedbackRaw,
            m_feedbackRawState, RHI::RHIResourceState::UnorderedAccess);
        RecordSamplePass(*list);
        list->UavBarrier(m_feedbackRaw.get());
        list->TransitionBarrier(*m_feedbackRaw,
            RHI::RHIResourceState::UnorderedAccess, RHI::RHIResourceState::ShaderResource);
        list->TransitionBarrier(*m_feedbackResolved,
            m_feedbackResolvedState, RHI::RHIResourceState::UnorderedAccess);
        RecordFeedbackResolve(*list);
        list->TransitionBarrier(*m_feedbackResolved,
            RHI::RHIResourceState::UnorderedAccess, RHI::RHIResourceState::CopySource);
        list->CopyBuffer(*m_feedbackReadback, 0u, *m_feedbackResolved, 0u,
                         static_cast<uint64_t>(m_feedbackEntryCount) * 4u);
        list->TransitionBarrier(*m_feedbackResolved,
            RHI::RHIResourceState::CopySource, RHI::RHIResourceState::Common);
        m_feedbackRawState = RHI::RHIResourceState::ShaderResource;
        m_feedbackResolvedState = RHI::RHIResourceState::Common;
        m_hasFeedbackReadback = true;
    }
    else
    {
        RecordSamplePass(*list);
    }

    if (!list->Close())
    {
        return false;
    }
    const uint64_t fenceValue = fence.GetCompletedValue() + 1u;
    queue.Execute(*list);
    queue.Signal(fence, fenceValue);
    return fence.Wait(fenceValue);
}

} // namespace Aether::Renderer
