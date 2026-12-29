#include "RHI/D3D12/Vrs/D3D12VrsCapabilities.h"

namespace Aether::RHI::D3D12Vrs
{

Capabilities QueryCapabilities(ID3D12Device* device) noexcept
{
    Capabilities caps{};
    if (!device)
    {
        return caps;
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS6 options6{};
    if (SUCCEEDED(device->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS6, &options6, sizeof(options6))))
    {
        caps.ShadingRateTier = static_cast<uint32_t>(options6.VariableShadingRateTier);
        caps.ShadingRateImageTileSize = options6.ShadingRateImageTileSize;
        caps.AdditionalShadingRatesSupported =
            options6.AdditionalShadingRatesSupported != FALSE;
        caps.PerPrimitiveShadingRateWithViewportIndexing =
            options6.PerPrimitiveShadingRateSupportedWithViewportIndexing != FALSE;
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7{};
    if (SUCCEEDED(device->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))))
    {
        caps.SamplerFeedbackTier = static_cast<uint32_t>(options7.SamplerFeedbackTier);
    }
    return caps;
}

} // namespace Aether::RHI::D3D12Vrs
