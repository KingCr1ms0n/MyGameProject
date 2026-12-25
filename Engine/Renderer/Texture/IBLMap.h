#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Vector4.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITexture.h"

namespace Aether::RHI { class RHICommandQueue; class RHIFence; }

namespace Aether::Renderer
{

class EnvironmentMap;
class ShaderCompiler;

// Must match ConvolutionConstants in IBLConvolve.hlsl (b0).
struct ConvolutionConstants
{
    Math::Vector4 Params;     // x=face, y=mip, z=roughness, w=mode (0=irradiance, 1=prefilter)
    Math::Vector4 Dimensions; // x=targetFaceSize, y=sampleCount, z=maxMipLevel, w=unused
};
static_assert(sizeof(ConvolutionConstants) == 32, "ConvolutionConstants layout mismatch");

// GPU-generated split-sum IBL maps from an HDR EnvironmentMap:
//  - diffuse irradiance cube (32x32 x 6 faces, cosine-weighted convolution)
//  - specular prefiltered cube (128x128 x 6 faces, 5 GGX roughness mips)
// Generation is synchronous; the source texture is only read during generation.
class IBLMap
{
public:
    static constexpr uint32_t kIrradianceFaceSize = 32;
    static constexpr uint32_t kPrefilterBaseSize = 128;
    static constexpr uint32_t kPrefilterMipLevels = 5;
    static constexpr uint32_t kDiffuseSamples = 256;
    static constexpr uint32_t kSpecularSamples = 256;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath);
    void Shutdown();
    bool IsInitialized() const { return m_initialized; }

    // Rec convolves `source` into both cube maps. Safe to call repeatedly.
    bool Generate(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence,
        const EnvironmentMap& source);

    RHI::RHITexture& GetIrradianceTexture() const { return *m_irradiance; }
    RHI::RHITexture& GetPrefilteredTexture() const { return *m_prefiltered; }
    RHI::RHIDescriptorHeap& GetIrradianceSRVHeap() const { return *m_irradianceSRVHeap; }
    RHI::RHIDescriptorHeap& GetPrefilteredSRVHeap() const { return *m_prefilteredSRVHeap; }
    const RHI::RHIDescriptorHandle& GetIrradianceSRV() const { return m_irradianceSRV; }
    const RHI::RHIDescriptorHandle& GetPrefilteredSRV() const { return m_prefilteredSRV; }
    uint32_t GetMaxPrefilterMip() const { return kPrefilterMipLevels - 1; }
    bool HasGenerated() const { return m_convolved; }

private:
    static constexpr uint32_t kConstantSlotSize = 256;
    static constexpr uint32_t kTotalDraws = 6u + 6u * kPrefilterMipLevels;

    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::unique_ptr<RHI::RHIBuffer> m_constantsBuffer;
    std::unique_ptr<RHI::RHITexture> m_irradiance;
    std::unique_ptr<RHI::RHITexture> m_prefiltered;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_irradianceRTVHeap;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_prefilteredRTVHeap;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_irradianceSRVHeap;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_prefilteredSRVHeap;
    RHI::RHIDescriptorHandle m_irradianceSRV;
    RHI::RHIDescriptorHandle m_prefilteredSRV;
    std::vector<uint8_t> m_vertexShader;
    std::vector<uint8_t> m_pixelShader;
    bool m_convolved = false;
    bool m_initialized = false;
};

} // namespace Aether::Renderer
