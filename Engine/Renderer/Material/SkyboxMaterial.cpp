#include "Renderer/Material/SkyboxMaterial.h"

#include <cstring>

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

bool SkyboxMaterial::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& shaderFilePath,
    RHI::RHIFormat colorTargetFormat,
    RHI::RHIFormat depthStencilFormat)
{
    Shutdown();

    const ShaderCompileResult vs = compiler.CompileFile(shaderFilePath, "VSMain", "vs_6_0");
    if (!vs.Success)
    {
        AETHER_LOG_ERROR("Renderer", "Skybox vertex shader compilation failed: ", vs.Diagnostics);
        return false;
    }
    const ShaderCompileResult ps = compiler.CompileFile(shaderFilePath, "PSMain", "ps_6_0");
    if (!ps.Success)
    {
        AETHER_LOG_ERROR("Renderer", "Skybox pixel shader compilation failed: ", ps.Diagnostics);
        return false;
    }

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = 1;
    RHI::RHIDescriptorTableDesc environmentTable{};
    environmentTable.Visibility = RHI::RHIShaderVisibility::Pixel;
    environmentTable.Ranges.push_back({ RHI::RHIDescriptorType::SRV, 0, 1, 0 });
    rootDesc.Tables.push_back(environmentTable);
    RHI::RHIStaticSamplerDesc sampler{};
    sampler.ShaderRegister = 0;
    sampler.Filter = RHI::RHISamplerFilter::Linear;
    sampler.AddressU = RHI::RHISamplerAddressMode::Wrap;
    sampler.AddressV = RHI::RHISamplerAddressMode::Wrap;
    sampler.AddressW = RHI::RHISamplerAddressMode::Wrap;
    rootDesc.StaticSamplers.push_back(sampler);
    m_rootSignature = device.CreateRootSignature(rootDesc);

    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = m_rootSignature.get();
    pipelineDesc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
    pipelineDesc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
    // Only POSITION is consumed; the stride still matches the shared Mesh vertex buffer.
    pipelineDesc.VertexAttributes = {
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 }
    };
    pipelineDesc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    pipelineDesc.ColorTargetFormat = colorTargetFormat;
    pipelineDesc.DepthStencilFormat = depthStencilFormat;
    // The cube surrounds the camera: cull front faces and disable depth
    // testing/writing so skybox pixels fill the background behind geometry.
    pipelineDesc.CullMode = RHI::RHICullMode::Front;
    pipelineDesc.DepthTestEnabled = false;
    pipelineDesc.DepthWriteEnabled = false;
    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);

    RHI::RHIBufferDesc bufferDesc{};
    bufferDesc.SizeInBytes = sizeof(SkyboxConstants);
    bufferDesc.Usage = RHI::RHIBufferUsage::Constant;
    bufferDesc.CPUAccessible = true;
    bufferDesc.DebugName = "SkyboxConstants";
    m_constantBuffer = device.CreateBuffer(bufferDesc);

    if (!m_rootSignature || !m_pipeline || !m_constantBuffer)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create skybox material resources");
        Shutdown();
        return false;
    }

    m_vertexShader = std::move(vs.Bytecode);
    m_pixelShader = std::move(ps.Bytecode);
    return true;
}

bool SkyboxMaterial::SetParameters(const SkyboxConstants& constants)
{
    if (!m_constantBuffer)
    {
        return false;
    }
    void* mapped = m_constantBuffer->Map();
    if (!mapped)
    {
        return false;
    }
    std::memcpy(mapped, &constants, sizeof(constants));
    m_constantBuffer->Unmap();
    return true;
}

std::unique_ptr<RHI::RHIPipelineState> SkyboxMaterial::CreatePipelineForFormat(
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
    desc.VertexAttributes = { { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 } };
    desc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    desc.ColorTargetFormat = colorFormat;
    desc.DepthStencilFormat = depthFormat;
    desc.CullMode = RHI::RHICullMode::Front;
    desc.DepthTestEnabled = false;
    desc.DepthWriteEnabled = false;
    return device.CreateGraphicsPipeline(desc);
}

void SkyboxMaterial::Shutdown()
{
    m_constantBuffer.reset();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_pixelShader.clear();
}

} // namespace Aether::Renderer
