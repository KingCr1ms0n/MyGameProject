#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Vector4.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI { class RHIBuffer; class RHIDevice; }

namespace Aether::Renderer
{

class ShaderCompiler;

// Must match the cbuffer layout in PBR.hlsl (b2).
struct PBRMaterialConstants
{
    Math::Vector4 BaseColorFactor;
    Math::Vector4 Params;        // x=Metallic, y=Roughness, z=AO, w=EmissiveIntensity
    Math::Vector4 EmissiveColor; // rgb emissive, linear
};
static_assert(sizeof(PBRMaterialConstants) == 48, "PBRMaterialConstants layout mismatch");

// Linear-space metallic-roughness parameters. Textures (albedo / normal / ORM)
// are introduced with the texture importer and normal mapping tasks.
struct PBRMaterialParams
{
    Math::Vector4 BaseColor = Math::Vector4::One();
    float Metallic = 0.0f;
    float Roughness = 0.5f;
    float AmbientOcclusion = 1.0f;
    float EmissiveIntensity = 0.0f;
    Math::Vector4 EmissiveColor = Math::Vector4::Zero();
};

struct PBRMaterialDesc
{
    RHI::RHIFormat ColorTargetFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
    RHI::RHIFormat DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    RHI::RHICullMode CullMode = RHI::RHICullMode::Back;
    bool DepthTestEnabled = true;
    bool DepthWriteEnabled = true;
    bool AlphaBlendEnabled = false;
};

// A PBR material instance owns its root signature, pipeline state and a
// CPU-writable constant buffer for its metallic-roughness parameters.
class PBRMaterial
{
public:
    static constexpr uint32_t kFrameConstantsParameter = 0;
    static constexpr uint32_t kObjectConstantsParameter = 1;
    static constexpr uint32_t kMaterialConstantsParameter = 2;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath,
        const PBRMaterialDesc& desc,
        const PBRMaterialParams& params = {});
    void Shutdown();
    bool IsInitialized() const
    {
        return m_rootSignature != nullptr && m_pipeline != nullptr && m_constantBuffer != nullptr;
    }

    // Updates the material constant buffer. The caller must ensure the GPU is
    // idle with respect to this material (e.g. during initialization or after
    // WaitForGPU); per-frame parameter animation will use per-frame upload buffers.
    bool SetParameters(const PBRMaterialParams& params);
    const PBRMaterialParams& GetParameters() const { return m_params; }

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }
    RHI::RHIBuffer& GetMaterialConstantsBuffer() const { return *m_constantBuffer; }

private:
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::unique_ptr<RHI::RHIBuffer> m_constantBuffer;
    std::vector<uint8_t> m_vertexShader;
    std::vector<uint8_t> m_pixelShader;
    PBRMaterialParams m_params;
};

} // namespace Aether::Renderer
