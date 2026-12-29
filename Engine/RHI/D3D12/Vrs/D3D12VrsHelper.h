#pragma once

#include <cstdint>
#include <d3d12.h>

#include "RHI/D3D12/Vrs/D3D12VrsCapabilities.h"

namespace Aether::RHI::D3D12Vrs
{

enum class ShadingRateQuality : uint32_t
{
    Off = 0u,    // 1x1 (full rate)
    High = 1u,   // 1x1
    Medium = 2u, // 1x2
    Low = 3u     // 2x2
};

D3D12_SHADING_RATE ToNativeShadingRate(ShadingRateQuality quality) noexcept;

// Tier 1 / Tier 2 fixed-rate API. Returns false silently when VRS is absent or
// quality is Off; Off resets the pipeline to D3D12_SHADING_RATE_1X1.
bool ApplyFixedShadingRate(
    ID3D12GraphicsCommandList* commandList,
    const Capabilities& caps,
    ShadingRateQuality quality) noexcept;

// Tier 2 shading-rate image API. The image must be in
// D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE and sized to the render target
// divided by caps.ShadingRateImageTileSize. Returns false silently on Tier 1.
bool ApplyShadingRateImage(
    ID3D12GraphicsCommandList* commandList,
    const Capabilities& caps,
    ID3D12Resource* shadingRateImage) noexcept;

void ResetShadingRate(
    ID3D12GraphicsCommandList* commandList, const Capabilities& caps) noexcept;

} // namespace Aether::RHI::D3D12Vrs
