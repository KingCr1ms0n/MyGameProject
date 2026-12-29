#pragma once

#include <cstdint>
#include <d3d12.h>

#include "RHI/D3D12/Vrs/D3D12VrsCapabilities.h"

namespace Aether::RHI::D3D12Vrs
{

// Hardware Sampler Feedback helpers for Tier 0.9 / 1.0 devices. All functions
// return false silently when the capability is absent so callers fall back to
// the portable software feedback buffer without emitting errors.

// Creates the DXGI_FORMAT_R8G8_UINT feedback texture paired with a 2D texture
// (one 8-bit min-mip + residency entry per 32x32 texel tile).
bool CreateFeedbackTexture(
    ID3D12Device* device,
    const Capabilities& caps,
    uint32_t pairedWidth,
    uint32_t pairedHeight,
    ID3D12Resource** outTexture) noexcept;

// Writes a sampler-feedback UAV into a shader-visible descriptor at
// destDescriptor using ID3D12Device8::CreateSamplerFeedbackUnorderedAccessView.
bool CreateSamplerFeedbackUAV(
    ID3D12Device* device,
    const Capabilities& caps,
    ID3D12Resource* pairedTexture,
    ID3D12Resource* feedbackTexture,
    D3D12_CPU_DESCRIPTOR_HANDLE destDescriptor) noexcept;

} // namespace Aether::RHI::D3D12Vrs
