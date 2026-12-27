#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI { class RHIBuffer; class RHIDevice; }

namespace Aether::Renderer
{

class ShaderCompiler;

// Must match the cbuffer layout in Skybox.hlsl (b0).
struct SkyboxConstants
{
    Math::Matrix4x4 ViewProjection;
    Math::Vector4 ExposureTint; // x = exposure, rgb = linear tint
};
static_assert(sizeof(SkyboxConstants) == 80, "SkyboxConstants layout mismatch");

// Root signature: b0 = SkyboxConstants, t0 = EnvironmentMap cube SRV,
// s0 = linear wrap static sampler.
class SkyboxMaterial
{
public:
    static constexpr uint32_t kConstantsParameter = 0;
    static constexpr uint32_t kEnvironmentTextureParameter = 1;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath,
        RHI::RHIFormat colorTargetFormat,
        RHI::RHIFormat depthStencilFormat = RHI::RHIFormat::D32_FLOAT);
    void Shutdown();
    bool IsInitialized() const
    {
        return m_rootSignature != nullptr && m_pipeline != nullptr &&
               m_constantBuffer != nullptr;
    }

    bool SetParameters(const SkyboxConstants& constants);

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }
    RHI::RHIBuffer& GetConstantsBuffer() const { return *m_constantBuffer; }
    std::unique_ptr<RHI::RHIPipelineState> CreatePipelineForFormat(
        RHI::RHIDevice& device, RHI::RHIFormat colorFormat,
        RHI::RHIFormat depthFormat) const;

private:
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::unique_ptr<RHI::RHIBuffer> m_constantBuffer;
    std::vector<uint8_t> m_vertexShader;
    std::vector<uint8_t> m_pixelShader;
};

} // namespace Aether::Renderer
