#pragma once

#include <cstdint>
#include <d3d12.h>

namespace Aether::RHI::D3D12Vrs
{

// Snapshot of D3D12_FEATURE_DATA_D3D12_OPTIONS6 (VRS) and OPTIONS7
// (Sampler Feedback). All-zero when the device or query is unavailable so the
// caller silently falls back to fixed 1x1 shading and ordinary sampling.
struct Capabilities
{
    uint32_t ShadingRateTier = 0u;          // D3D12_VARIABLE_SHADING_RATE_TIER
    uint32_t SamplerFeedbackTier = 0u;      // D3D12_SAMPLER_FEEDBACK_TIER
    uint32_t ShadingRateImageTileSize = 0u;
    bool AdditionalShadingRatesSupported = false;
    bool PerPrimitiveShadingRateWithViewportIndexing = false;

    bool SupportsVrsTier1() const noexcept
    {
        return ShadingRateTier >= D3D12_VARIABLE_SHADING_RATE_TIER_1;
    }
    bool SupportsVrsTier2() const noexcept
    {
        return ShadingRateTier >= D3D12_VARIABLE_SHADING_RATE_TIER_2 &&
               ShadingRateImageTileSize > 0u;
    }
    bool SupportsSamplerFeedback() const noexcept
    {
        return SamplerFeedbackTier >= D3D12_SAMPLER_FEEDBACK_TIER_0_9;
    }
};

Capabilities QueryCapabilities(ID3D12Device* device) noexcept;

} // namespace Aether::RHI::D3D12Vrs
