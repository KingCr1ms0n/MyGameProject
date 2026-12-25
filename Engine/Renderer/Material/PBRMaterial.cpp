#include "Renderer/Material/PBRMaterial.h"

#include <cstring>
#include <vector>

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Texture/Texture2D.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

bool PBRMaterial::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& shaderFilePath,
    const PBRMaterialDesc& desc,
    const PBRMaterialParams& params)
{
    Shutdown();

    const ShaderCompileResult vs = compiler.CompileFile(shaderFilePath, "VSMain", "vs_6_0");
    if (!vs.Success)
    {
        AETHER_LOG_ERROR("Renderer", "PBR vertex shader compilation failed: ", vs.Diagnostics);
        return false;
    }
    const ShaderCompileResult ps = compiler.CompileFile(shaderFilePath, "PSMain", "ps_6_0");
    if (!ps.Success)
    {
        AETHER_LOG_ERROR("Renderer", "PBR pixel shader compilation failed: ", ps.Diagnostics);
        return false;
    }

    // b0=FrameConstants, b1=ObjectConstants, b2=PBRMaterialConstants,
    // t0=normal map SRV table, s0=linear clamp static sampler.
    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = kMaterialConstantsParameter + 1;
    RHI::RHIDescriptorTableDesc normalTable{};
    normalTable.Visibility = RHI::RHIShaderVisibility::Pixel;
    normalTable.Ranges.push_back({ RHI::RHIDescriptorType::SRV, 0, 1, 0 });
    rootDesc.Tables.push_back(normalTable);
    RHI::RHIStaticSamplerDesc sampler{};
    sampler.ShaderRegister = 0;
    sampler.Filter = RHI::RHISamplerFilter::Linear;
    sampler.AddressU = RHI::RHISamplerAddressMode::Clamp;
    sampler.AddressV = RHI::RHISamplerAddressMode::Clamp;
    sampler.AddressW = RHI::RHISamplerAddressMode::Clamp;
    rootDesc.StaticSamplers.push_back(sampler);
    m_rootSignature = device.CreateRootSignature(rootDesc);

    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = m_rootSignature.get();
    pipelineDesc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
    pipelineDesc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
    pipelineDesc.VertexAttributes = {
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 },
        { "NORMAL",   0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 12 },
        { "TEXCOORD", 0, RHI::RHIFormat::R32G32_FLOAT,       0, 24 },
        { "TANGENT",  0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 32 },
        { "COLOR",    0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 48 }
    };
    pipelineDesc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    pipelineDesc.ColorTargetFormat = desc.ColorTargetFormat;
    pipelineDesc.DepthStencilFormat = desc.DepthStencilFormat;
    pipelineDesc.Topology = RHI::RHIPrimitiveTopology::TriangleList;
    pipelineDesc.CullMode = desc.CullMode;
    pipelineDesc.DepthTestEnabled = desc.DepthTestEnabled;
    pipelineDesc.DepthWriteEnabled = desc.DepthWriteEnabled;
    pipelineDesc.AlphaBlendEnabled = desc.AlphaBlendEnabled;
    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);

    RHI::RHIBufferDesc bufferDesc{};
    bufferDesc.SizeInBytes = sizeof(PBRMaterialConstants);
    bufferDesc.Usage = RHI::RHIBufferUsage::Constant;
    bufferDesc.CPUAccessible = true;
    bufferDesc.DebugName = "PBRMaterialConstants";
    m_constantBuffer = device.CreateBuffer(bufferDesc);

    m_normalTexture = desc.NormalTexture;
    m_hasNormalMap = m_normalTexture != nullptr;

    if (!m_rootSignature || !m_pipeline || !m_constantBuffer)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create PBR material resources");
        Shutdown();
        return false;
    }

    m_vertexShader = std::move(vs.Bytecode);
    m_pixelShader = std::move(ps.Bytecode);
    if (!SetParameters(params))
    {
        Shutdown();
        return false;
    }
    return true;
}

bool PBRMaterial::SetParameters(const PBRMaterialParams& params)
{
    if (!m_constantBuffer)
    {
        return false;
    }

    PBRMaterialConstants constants{};
    constants.BaseColorFactor = params.BaseColor;
    constants.Params = {
        params.Metallic,
        params.Roughness,
        params.AmbientOcclusion,
        params.EmissiveIntensity
    };
    constants.EmissiveColor = params.EmissiveColor;
    constants.NormalParams = {
        params.NormalStrength,
        m_hasNormalMap ? 1.0f : 0.0f,
        0.0f,
        0.0f
    };

    void* mapped = m_constantBuffer->Map();
    if (!mapped)
    {
        return false;
    }
    std::memcpy(mapped, &constants, sizeof(constants));
    m_constantBuffer->Unmap();
    m_params = params;
    return true;
}

void PBRMaterial::Shutdown()
{
    m_normalTexture = nullptr;
    m_hasNormalMap = false;
    m_constantBuffer.reset();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_pixelShader.clear();
    m_params = {};
}

} // namespace Aether::Renderer
