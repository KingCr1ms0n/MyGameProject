#include "Renderer/PostProcess/FullscreenPass.h"

#include "Core/Logging/Log.h"

namespace Aether::Renderer
{

RHI::RHIStaticSamplerDesc FullscreenPass::MakeSampler(
    uint32_t shaderRegister, bool wrap, bool comparison, bool point)
{
    RHI::RHIStaticSamplerDesc sampler{};
    sampler.ShaderRegister = shaderRegister;
    sampler.Filter = point ? RHI::RHISamplerFilter::Point
                           : RHI::RHISamplerFilter::Linear;
    sampler.AddressU = wrap ? RHI::RHISamplerAddressMode::Wrap
                            : RHI::RHISamplerAddressMode::Clamp;
    sampler.AddressV = wrap ? RHI::RHISamplerAddressMode::Wrap
                            : RHI::RHISamplerAddressMode::Clamp;
    sampler.AddressW = wrap ? RHI::RHISamplerAddressMode::Wrap
                            : RHI::RHISamplerAddressMode::Clamp;
    sampler.Comparison = comparison;
    return sampler;
}

bool FullscreenPass::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& fullscreenVSPath,
    const FullscreenPassDesc& desc)
{
    Shutdown();
    if (desc.ColorTargetFormats.empty() || desc.SRVCount == 0 ||
        desc.RootConstantBufferCount == 0)
    {
        return false;
    }

    const ShaderCompileResult vs = compiler.CompileFile(fullscreenVSPath, "VSMain", "vs_6_0");
    const ShaderCompileResult ps =
        compiler.CompileFile(desc.ShaderFilePath, desc.EntryPoint, "ps_6_0");
    if (!vs.Success || !ps.Success)
    {
        AETHER_LOG_ERROR("Renderer", "Fullscreen pass '", desc.Name,
            "' shader compilation failed: ", vs.Success ? ps.Diagnostics : vs.Diagnostics);
        return false;
    }

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = desc.RootConstantBufferCount;
    RHI::RHIDescriptorTableDesc table{};
    table.Visibility = RHI::RHIShaderVisibility::Pixel;
    table.Ranges.push_back({ RHI::RHIDescriptorType::SRV, 0, desc.SRVCount, 0 });
    rootDesc.Tables.push_back(table);
    rootDesc.StaticSamplers = desc.Samplers;
    m_rootSignature = device.CreateRootSignature(rootDesc);

    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = m_rootSignature.get();
    pipelineDesc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
    pipelineDesc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
    pipelineDesc.ColorTargetFormats = desc.ColorTargetFormats;
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    pipelineDesc.DepthTestEnabled = false;
    pipelineDesc.DepthWriteEnabled = false;
    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);

    if (!m_rootSignature || !m_pipeline)
    {
        Shutdown();
        return false;
    }
    m_vertexShader = std::move(vs.Bytecode);
    m_pixelShader = std::move(ps.Bytecode);
    m_rootConstantBufferCount = desc.RootConstantBufferCount;
    m_initialized = true;
    return true;
}

void FullscreenPass::Shutdown()
{
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_pixelShader.clear();
    m_rootConstantBufferCount = 1;
    m_initialized = false;
}

void FullscreenPass::Draw(
    RHI::RHICommandList& commandList,
    const std::vector<RHI::RHIBuffer*>& constantBuffers,
    RHI::RHIDescriptorHeap& srvHeap,
    uint32_t srvOffset) const
{
    if (!m_initialized)
    {
        return;
    }
    commandList.SetRootSignature(*m_rootSignature);
    commandList.SetPipelineState(*m_pipeline);
    for (uint32_t i = 0; i < m_rootConstantBufferCount && i < constantBuffers.size(); ++i)
    {
        if (constantBuffers[i])
        {
            commandList.SetGraphicsRootConstantBuffer(i, *constantBuffers[i]);
        }
    }
    commandList.SetDescriptorHeap(srvHeap);
    commandList.SetGraphicsRootDescriptorTable(
        m_rootConstantBufferCount, srvHeap, srvOffset);
    commandList.Draw(3);
}

} // namespace Aether::Renderer
