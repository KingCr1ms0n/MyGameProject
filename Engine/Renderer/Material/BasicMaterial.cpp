#include "Renderer/Material/BasicMaterial.h"

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

bool BasicMaterial::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& shaderFilePath,
    const BasicMaterialDesc& desc)
{
    Shutdown();

    const ShaderCompileResult vs = compiler.CompileFile(shaderFilePath, "VSMain", "vs_6_0");
    if (!vs.Success)
    {
        AETHER_LOG_ERROR("Renderer", "Vertex shader compilation failed: ", vs.Diagnostics);
        return false;
    }
    const ShaderCompileResult ps = compiler.CompileFile(shaderFilePath, "PSMain", "ps_6_0");
    if (!ps.Success)
    {
        AETHER_LOG_ERROR("Renderer", "Pixel shader compilation failed: ", ps.Diagnostics);
        return false;
    }

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = 2; // b0 = FrameConstants, b1 = ObjectConstants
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

    if (!m_rootSignature || !m_pipeline)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create BasicMaterial root signature or PSO");
        Shutdown();
        return false;
    }

    m_vertexShader = std::move(vs.Bytecode);
    m_pixelShader = std::move(ps.Bytecode);
    return true;
}

std::unique_ptr<RHI::RHIPipelineState> BasicMaterial::CreatePipelineForFormat(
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
    desc.CullMode = RHI::RHICullMode::Back;
    return device.CreateGraphicsPipeline(desc);
}

void BasicMaterial::Shutdown()
{
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_pixelShader.clear();
}

} // namespace Aether::Renderer
