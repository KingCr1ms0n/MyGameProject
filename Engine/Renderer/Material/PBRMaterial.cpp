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
    // t0=normal map, t1=irradiance cube, t2=prefiltered cube, t3=BRDF LUT,
    // t4=shadow map, t5=cascade shadow map array, t6=point light shadow cube array,
    // t7=screen-space contact shadow depth, t8=glTF baseColor/albedo map,
    // t9=glTF metallicRoughness map, t10=glTF occlusion map, t11=glTF emissive map,
    // s0=linear clamp, s1=linear wrap cube, s2=linear clamp LUT,
    // s3=LESS_EQUAL comparison sampler for hardware PCF, s4=linear wrap,
    // s5=point clamp depth, s6=anisotropic linear wrap for material maps.
    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = kMaterialConstantsParameter + 1;
    for (uint32_t registerIndex = 0; registerIndex < kMaterialTextureCount; ++registerIndex)
    {
        RHI::RHIDescriptorTableDesc table{};
        table.Visibility = RHI::RHIShaderVisibility::Pixel;
        table.Ranges.push_back({ RHI::RHIDescriptorType::SRV, registerIndex, 1, 0 });
        rootDesc.Tables.push_back(table);
    }
    RHI::RHIStaticSamplerDesc normalSampler{};
    normalSampler.ShaderRegister = 0;
    normalSampler.Filter = RHI::RHISamplerFilter::Linear;
    normalSampler.AddressU = RHI::RHISamplerAddressMode::Clamp;
    normalSampler.AddressV = RHI::RHISamplerAddressMode::Clamp;
    normalSampler.AddressW = RHI::RHISamplerAddressMode::Clamp;
    rootDesc.StaticSamplers.push_back(normalSampler);
    RHI::RHIStaticSamplerDesc brdfLUTSampler = normalSampler;
    brdfLUTSampler.ShaderRegister = 2;
    rootDesc.StaticSamplers.push_back(brdfLUTSampler);
    RHI::RHIStaticSamplerDesc cubeSampler{};
    cubeSampler.ShaderRegister = 1;
    cubeSampler.Filter = RHI::RHISamplerFilter::Linear;
    cubeSampler.AddressU = RHI::RHISamplerAddressMode::Wrap;
    cubeSampler.AddressV = RHI::RHISamplerAddressMode::Wrap;
    cubeSampler.AddressW = RHI::RHISamplerAddressMode::Wrap;
    rootDesc.StaticSamplers.push_back(cubeSampler);
    RHI::RHIStaticSamplerDesc shadowSampler = normalSampler;
    shadowSampler.ShaderRegister = 3;
    shadowSampler.Comparison = true;
    rootDesc.StaticSamplers.push_back(shadowSampler);
    RHI::RHIStaticSamplerDesc baseColorSampler{};
    baseColorSampler.ShaderRegister = 4;
    baseColorSampler.Filter = RHI::RHISamplerFilter::Linear;
    baseColorSampler.AddressU = RHI::RHISamplerAddressMode::Wrap;
    baseColorSampler.AddressV = RHI::RHISamplerAddressMode::Wrap;
    baseColorSampler.AddressW = RHI::RHISamplerAddressMode::Wrap;
    rootDesc.StaticSamplers.push_back(baseColorSampler);
    RHI::RHIStaticSamplerDesc depthSampler = normalSampler;
    depthSampler.ShaderRegister = 5;
    depthSampler.Filter = RHI::RHISamplerFilter::Point;
    rootDesc.StaticSamplers.push_back(depthSampler);
    RHI::RHIStaticSamplerDesc materialSampler = baseColorSampler;
    materialSampler.ShaderRegister = 6;
    materialSampler.MaxAnisotropy = 8;
    rootDesc.StaticSamplers.push_back(materialSampler);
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
    // CBV views are rounded to 256 bytes by the D3D12 RHI; allocate a full
    // 256-byte backing store so GPU validation never sees a short view.
    bufferDesc.SizeInBytes = 256;
    bufferDesc.Usage = RHI::RHIBufferUsage::Constant;
    bufferDesc.CPUAccessible = true;
    bufferDesc.DebugName = "PBRMaterialConstants";
    m_constantBuffer = device.CreateBuffer(bufferDesc);

    m_normalTexture = desc.NormalTexture;
    m_hasNormalMap = m_normalTexture != nullptr;
    m_baseColorTexture = desc.BaseColorTexture;
    m_metallicRoughnessTexture = desc.MetallicRoughnessTexture;
    m_occlusionTexture = desc.OcclusionTexture;
    m_emissiveTexture = desc.EmissiveTexture;

    if (!m_rootSignature || !m_pipeline || !m_constantBuffer)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create PBR material resources");
        Shutdown();
        return false;
    }

    m_vertexShader = std::move(vs.Bytecode);
    m_pixelShader = std::move(ps.Bytecode);
    m_desc = desc;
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
        params.NormalStrength * m_desc.NormalScale,
        m_hasNormalMap ? 1.0f : 0.0f,
        0.0f,
        m_baseColorTexture ? 1.0f : 0.0f
    };
    constants.TextureFlags = {
        m_metallicRoughnessTexture ? 1.0f : 0.0f,
        m_occlusionTexture ? 1.0f : 0.0f,
        m_emissiveTexture ? 1.0f : 0.0f,
        m_desc.CombinedORM ? 1.0f : 0.0f
    };
    constants.UVTransform = m_desc.UVTransform;
    constants.AlphaParams = {
        m_desc.AlphaCutoff,
        static_cast<float>(m_desc.AlphaMode),
        m_desc.UVRotation,
        m_desc.OcclusionStrength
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

bool PBRMaterial::SetBaseColorTexture(const Texture2D* texture)
{
    if (!m_constantBuffer)
    {
        return false;
    }
    m_baseColorTexture = texture;
    m_desc.BaseColorTexture = texture;
    return SetParameters(m_params);
}

std::unique_ptr<RHI::RHIPipelineState> PBRMaterial::CreatePipelineForFormat(
    RHI::RHIDevice& device, RHI::RHIFormat colorFormat,
    RHI::RHIFormat depthFormat) const
{
    if (!m_rootSignature || m_vertexShader.empty() || m_pixelShader.empty())
    {
        return nullptr;
    }
    RHI::RHIGraphicsPipelineDesc desc{};
    desc.RootSignature = m_rootSignature.get();
    desc.VertexShader = { m_vertexShader.data(), static_cast<uint32_t>(m_vertexShader.size()) };
    desc.PixelShader = { m_pixelShader.data(), static_cast<uint32_t>(m_pixelShader.size()) };
    desc.VertexAttributes = {
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 },
        { "NORMAL",   0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 12 },
        { "TEXCOORD", 0, RHI::RHIFormat::R32G32_FLOAT,       0, 24 },
        { "TANGENT",  0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 32 },
        { "COLOR",    0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 48 }
    };
    desc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    desc.ColorTargetFormat = colorFormat;
    desc.DepthStencilFormat = depthFormat;
    desc.CullMode = m_desc.CullMode;
    desc.DepthTestEnabled = m_desc.DepthTestEnabled;
    desc.DepthWriteEnabled = m_desc.DepthWriteEnabled;
    desc.AlphaBlendEnabled = m_desc.AlphaBlendEnabled;
    return device.CreateGraphicsPipeline(desc);
}

void PBRMaterial::Shutdown()
{
    m_normalTexture = nullptr;
    m_baseColorTexture = nullptr;
    m_metallicRoughnessTexture = nullptr;
    m_occlusionTexture = nullptr;
    m_emissiveTexture = nullptr;
    m_hasNormalMap = false;
    m_constantBuffer.reset();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_pixelShader.clear();
    m_params = {};
}

} // namespace Aether::Renderer
