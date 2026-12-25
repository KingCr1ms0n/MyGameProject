#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITexture.h"

namespace Aether::RHI { class RHICommandQueue; class RHIFence; }

namespace Aether::Renderer
{

class ShaderCompiler;

// GPU-precomputed split-sum environment BRDF lookup table (Karis / UE4).
// A 256x256 R16G16B16A16_FLOAT texture where R = scale (A) and G = bias (B),
// indexed by (NoV, roughness). Runtime specular response is F0 * A + B.
// The table is environment-independent, so it is generated once at startup.
class BRDFLUT
{
public:
    static constexpr uint32_t kSize = 256;
    static constexpr uint32_t kSampleCount = 128;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath);
    bool Generate(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence);
    void Shutdown();

    bool IsInitialized() const { return m_initialized; }
    bool HasGenerated() const { return m_generated; }
    RHI::RHITexture& GetTexture() const { return *m_texture; }
    RHI::RHIDescriptorHeap& GetSRVHeap() const { return *m_srvHeap; }
    const RHI::RHIDescriptorHandle& GetSRV() const { return m_srv; }

private:
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::unique_ptr<RHI::RHITexture> m_texture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_rtvHeap;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_srvHeap;
    RHI::RHIDescriptorHandle m_srv;
    std::vector<uint8_t> m_vertexShader;
    std::vector<uint8_t> m_pixelShader;
    bool m_generated = false;
    bool m_initialized = false;
};

} // namespace Aether::Renderer
