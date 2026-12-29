#include "RHI/D3D12/Vrs/D3D12VrsHelper.h"

#include <array>

#include <wrl/client.h>

namespace Aether::RHI::D3D12Vrs
{

D3D12_SHADING_RATE ToNativeShadingRate(ShadingRateQuality quality) noexcept
{
    switch (quality)
    {
    case ShadingRateQuality::Medium:
        return D3D12_SHADING_RATE_1X2;
    case ShadingRateQuality::Low:
        return D3D12_SHADING_RATE_2X2;
    case ShadingRateQuality::High:
    case ShadingRateQuality::Off:
    default:
        return D3D12_SHADING_RATE_1X1;
    }
}

bool ApplyFixedShadingRate(
    ID3D12GraphicsCommandList* commandList,
    const Capabilities& caps,
    ShadingRateQuality quality) noexcept
{
    if (!commandList || !caps.SupportsVrsTier1())
    {
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList5> list5;
    if (FAILED(commandList->QueryInterface(IID_PPV_ARGS(&list5))))
    {
        return false;
    }

    const D3D12_SHADING_RATE rate =
        quality == ShadingRateQuality::Off
            ? D3D12_SHADING_RATE_1X1
            : ToNativeShadingRate(quality);
    // OVERRIDE discards per-primitive SV_ShadingRate hints so the opt-in
    // quality setting deterministically controls the pixel shading rate.
    const std::array<D3D12_SHADING_RATE_COMBINER,
                     D3D12_RS_SET_SHADING_RATE_COMBINER_COUNT> combiners = {
        D3D12_SHADING_RATE_COMBINER_OVERRIDE,
        D3D12_SHADING_RATE_COMBINER_PASSTHROUGH
    };
    list5->RSSetShadingRate(rate, combiners.data());
    return true;
}

bool ApplyShadingRateImage(
    ID3D12GraphicsCommandList* commandList,
    const Capabilities& caps,
    ID3D12Resource* shadingRateImage) noexcept
{
    if (!commandList || !shadingRateImage || !caps.SupportsVrsTier2())
    {
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList5> list5;
    if (FAILED(commandList->QueryInterface(IID_PPV_ARGS(&list5))))
    {
        return false;
    }
    list5->RSSetShadingRate(D3D12_SHADING_RATE_1X1, nullptr);
    list5->RSSetShadingRateImage(shadingRateImage);
    return true;
}

void ResetShadingRate(
    ID3D12GraphicsCommandList* commandList, const Capabilities& caps) noexcept
{
    static_cast<void>(ApplyFixedShadingRate(commandList, caps, ShadingRateQuality::Off));
}

} // namespace Aether::RHI::D3D12Vrs
