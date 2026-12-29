#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Renderer/Texture/VirtualTextureFeedback.h"
#include "Renderer/Texture/VirtualTexturePageTable.h"
#include "Renderer/Texture/VirtualTexturePhysicalPool.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::Renderer
{

class ShaderCompiler;

// Capability summary supplied by the host application after querying the
// native device (D3D12_FEATURE_DATA_D3D12_OPTIONS6 / OPTIONS7). Keeping this
// backend-neutral lets the renderer and integration tests stay free of D3D12
// headers while still gating VRS Tier 1/2 and Sampler Feedback.
struct VirtualTextureDeviceCaps
{
    uint32_t VrsTier = 0u;
    uint32_t SamplerFeedbackTier = 0u;
    bool HardwareSamplerFeedbackAvailable = false;

    bool SupportsVrsTier1() const noexcept { return VrsTier >= 1u; }
    bool SupportsVrsTier2() const noexcept { return VrsTier >= 2u; }
    bool SupportsSamplerFeedback() const noexcept
    {
        return SamplerFeedbackTier >= 90u && HardwareSamplerFeedbackAvailable;
    }
};

struct VirtualTextureRenderConfig
{
    VirtualTextureConfig Residency;
    // Force the portable software feedback buffer even when hardware Sampler
    // Feedback is present. Useful for deterministic validation.
    bool ForceSoftwareFeedback = false;
};

enum class VirtualTextureFallbackReason : uint32_t
{
    None = 0u,
    DisabledByConfig,
    UnsupportedDevice,
    InvalidConfig,
    ResourceAllocationFailed
};

struct VirtualTextureUploadRequest
{
    VirtualPageKey Key;
    uint32_t PhysicalSlot = VirtualTexturePageTable::kInvalidSlot;
    uint32_t PageTableIndex = 0u;
    uint32_t MipLevel = 0u;
};

struct VirtualTextureSample
{
    bool Valid = false;
    bool UsedCoarserMip = false;
    uint32_t PhysicalSlot = VirtualTexturePageTable::kInvalidSlot;
    uint32_t MipLevel = 0u;
    float LocalU = 0.0f;
    float LocalV = 0.0f;
};

struct VirtualTextureStats
{
    uint32_t ResidentPages = 0u;
    uint32_t PhysicalSlots = 0u;
    uint32_t FreeSlots = 0u;
    uint64_t FeedbackRawEntries = 0u;
    uint64_t FeedbackUniqueRequests = 0u;
    uint64_t Mappings = 0u;
    uint64_t Evictions = 0u;
    uint64_t FallbackSamples = 0u;
    VirtualTextureFallbackReason FallbackReason = VirtualTextureFallbackReason::None;
};

struct VirtualTextureConstants
{
    // x = rootPageCount, y = mipCount, z = pageSize, w = vtActive (0/1)
    std::array<float, 4> VTParams{};
    // x = feedbackWidth, y = feedbackHeight, z = downsampleScale, w = pad
    std::array<float, 4> FeedbackParams{};
    // x = uvScaleU, y = uvScaleV, z = uvOffsetU, w = uvOffsetV
    std::array<float, 4> UVParams{ 1.0f, 1.0f, 0.0f, 0.0f };
    // x = maxMipLevel, y = feedbackWriteMask, z = debugFlags, w = pad
    std::array<uint32_t, 4> Flags{};

    static VirtualTextureConstants MakeDefault(
        const VirtualTextureConfig& config, bool vtActive) noexcept;
};

// Pure-CPU residency manager: virtual page table, physical page pool, feedback
// parsing/dedup and per-frame upload scheduling. Fully unit-testable without a
// GPU or D3D12 device.
class VirtualTextureSystem
{
public:
    bool Initialize(const VirtualTextureConfig& config, bool optIn);
    void Shutdown() noexcept;
    bool IsActive() const noexcept
    {
        return m_active && m_fallbackReason == VirtualTextureFallbackReason::None;
    }
    // Silent fallback (spec 2.3): never logs an error or throws on unsupported
    // hardware; the caller simply keeps using ordinary texture sampling.
    void DisableWithFallback(VirtualTextureFallbackReason reason) noexcept;
    VirtualTextureFallbackReason GetFallbackReason() const noexcept { return m_fallbackReason; }

    std::vector<VirtualTextureUploadRequest> UpdateFromFeedback(
        const uint32_t* raw, std::size_t count);
    VirtualTextureSample ResolveUV(float u, float v, uint32_t desiredMip) const;
    uint32_t BuildPageTable(std::vector<uint32_t>& outEntries) const;
    const VirtualTexturePageTable& GetPageTable() const noexcept { return m_pageTable; }
    VirtualTextureStats GetStats() const noexcept;

private:
    VirtualTextureConfig m_config{};
    VirtualTexturePhysicalPool m_pool;
    VirtualTexturePageTable m_pageTable;
    VirtualTextureFeedback m_feedback;
    std::vector<VirtualPageKey> m_pendingRequests;
    std::vector<uint32_t> m_pageTableEntries;
    VirtualTextureFallbackReason m_fallbackReason = VirtualTextureFallbackReason::None;
    uint64_t m_feedbackRawEntries = 0u;
    uint64_t m_feedbackUniqueRequests = 0u;
    mutable uint64_t m_fallbackSamples = 0u;
    bool m_active = false;
};

// Opt-in GPU integration: physical page Texture2DArray, page-table structured
// buffer, software feedback UAV + compute resolve pass, and VRS Tier 1/2 gate.
// Owns no D3D12 headers; capability bits are supplied by the host.
class VirtualTextureRenderer
{
public:
    using TileProvider = std::function<bool(
        const VirtualTextureUploadRequest&, std::vector<uint8_t>&)>;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const VirtualTextureRenderConfig& config,
        const VirtualTextureDeviceCaps& caps,
        bool virtualTextureOptIn,
        bool vrsOptIn,
        const std::string& fullscreenVSPath,
        const std::string& sampleShaderPath,
        const std::string& feedbackShaderPath);
    void Shutdown() noexcept;

    bool IsActive() const noexcept { return m_vtActive; }
    bool IsVrsActive() const noexcept { return m_vrsActive; }
    bool UsesHardwareSamplerFeedback() const noexcept { return m_hardwareFeedback; }
    const VirtualTextureConfig& GetConfig() const noexcept { return m_system.GetPageTable().GetConfig(); }
    VirtualTextureSystem& GetSystem() noexcept { return m_system; }
    const VirtualTextureSystem& GetSystem() const noexcept { return m_system; }

    bool SetConstants(const VirtualTextureConstants& constants);
    // Uploads one PageSize x PageSize RGBA8 tile into physical atlas slice.
    bool UploadPhysicalPage(
        RHI::RHICommandQueue& queue, RHI::RHIFence& fence,
        uint32_t physicalSlot, const uint8_t* rgbaPixels, uint64_t byteCount);
    // Uploads current CPU page table into the GPU structured buffer.
    bool UploadPageTable();

    // Records the VT sampling pass (or ordinary fallback sampling when VT is
    // inactive) into the caller's command list; caller binds the RT/viewport.
    void RecordSamplePass(RHI::RHICommandList& commandList) const;
    // Records the compute pass that filters invalid software feedback entries.
    void RecordFeedbackResolve(RHI::RHICommandList& commandList) const;

    // Complete frame helper: resolves previous frame's GPU feedback, performs
    // CPU residency/LRU and tile uploads, then renders one fullscreen pass and
    // copies resolved feedback to a CPU readback buffer for the next frame.
    bool RenderFrame(
        RHI::RHICommandQueue& queue, RHI::RHIFence& fence,
        RHI::RHIDescriptorHandle rtv, uint32_t width, uint32_t height,
        const VirtualTextureConstants& constants,
        const TileProvider& tileProvider);

private:
    bool CreateFallbackResources(RHI::RHIDevice& device, ShaderCompiler& compiler,
        const std::string& fullscreenVSPath, const std::string& sampleShaderPath);
    bool CreateVirtualTextureResources(RHI::RHIDevice& device, ShaderCompiler& compiler,
        const std::string& sampleShaderPath, const std::string& feedbackShaderPath);
    bool ConsumePendingFeedback(RHI::RHICommandQueue& queue, RHI::RHIFence& fence,
        const TileProvider& tileProvider);
    bool SeedRootPages(RHI::RHICommandQueue& queue, RHI::RHIFence& fence,
        const TileProvider& tileProvider);
    bool ClearFeedbackBuffers(RHI::RHICommandQueue& queue, RHI::RHIFence& fence);
    void ResetDescriptors() noexcept;

    RHI::RHIDevice* m_device = nullptr;
    VirtualTextureSystem m_system;
    VirtualTextureDeviceCaps m_caps{};
    VirtualTextureConfig m_config{};
    bool m_vtActive = false;
    bool m_vrsActive = false;
    bool m_hardwareFeedback = false;
    bool m_seeded = false;
    bool m_feedbackCleared = false;
    bool m_hasFeedbackReadback = false;

    std::unique_ptr<RHI::RHITexture> m_atlas;
    std::unique_ptr<RHI::RHITexture> m_fallbackTexture;
    std::unique_ptr<RHI::RHIBuffer> m_pageTableBuffer;
    std::unique_ptr<RHI::RHIBuffer> m_feedbackRaw;
    std::unique_ptr<RHI::RHIBuffer> m_feedbackResolved;
    std::unique_ptr<RHI::RHIBuffer> m_feedbackReadback;
    std::unique_ptr<RHI::RHIBuffer> m_graphicsCB;
    std::unique_ptr<RHI::RHIBuffer> m_resolveCB;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_resourceHeap;
    std::unique_ptr<RHI::RHIRootSignature> m_graphicsSignature;
    std::unique_ptr<RHI::RHIRootSignature> m_fallbackSignature;
    std::unique_ptr<RHI::RHIRootSignature> m_computeSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_samplePipeline;
    std::unique_ptr<RHI::RHIPipelineState> m_fallbackPipeline;
    std::unique_ptr<RHI::RHIPipelineState> m_resolvePipeline;

    std::vector<uint8_t> m_vsBytecode;
    std::vector<uint8_t> m_samplePsBytecode;
    std::vector<uint8_t> m_fallbackPsBytecode;
    std::vector<uint8_t> m_resolveCsBytecode;
    std::vector<uint32_t> m_pageTableEntries;
    RHI::RHIResourceState m_feedbackRawState = RHI::RHIResourceState::Common;
    RHI::RHIResourceState m_feedbackResolvedState = RHI::RHIResourceState::Common;
    uint32_t m_feedbackEntryCount = 0u;
};

} // namespace Aether::Renderer
