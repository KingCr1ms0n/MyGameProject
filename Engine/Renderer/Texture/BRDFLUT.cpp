#include "Renderer/Texture/BRDFLUT.h"

#include "Core/Logging/Log.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIFence.h"

namespace Aether::Renderer
{

bool BRDFLUT::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& shaderFilePath)
{
    Shutdown();

    const ShaderCompileResult vs =
        compiler.CompileFile(shaderFilePath, "VSMain", "vs_6_0");
    const ShaderCompileResult ps =
        compiler.CompileFile(shaderFilePath, "PSMain", "ps_6_0");
    if (!vs.Success || !ps.Success)
    {
        AETHER_LOG_ERROR("Renderer", "BRDF LUT shader compilation failed: ",
            vs.Success ? ps.Diagnostics : vs.Diagnostics);
        return false;
    }

    // The integration shader takes no resources: one full-screen triangle.
    RHI::RHIRootSignatureDesc rootDesc{};
    m_rootSignature = device.CreateRootSignature(rootDesc);

    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = m_rootSignature.get();
    pipelineDesc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
    pipelineDesc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
    pipelineDesc.ColorTargetFormat = RHI::RHIFormat::R16G16B16A16_FLOAT;
    pipelineDesc.DepthStencilFormat = RHI::RHIFormat::Unknown;
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    pipelineDesc.DepthTestEnabled = false;
    pipelineDesc.DepthWriteEnabled = false;
    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);

    RHI::RHITextureDesc textureDesc{};
    textureDesc.Width = kSize;
    textureDesc.Height = kSize;
    textureDesc.Format = RHI::RHIFormat::R16G16B16A16_FLOAT;
    textureDesc.Usage = RHI::RHITextureUsage::RenderTarget |
                        RHI::RHITextureUsage::ShaderResource;
    textureDesc.InitialState = RHI::RHIResourceState::RenderTarget;
    textureDesc.DebugName = "BRDFLUT";
    m_texture = device.CreateTexture(textureDesc);

    RHI::RHIDescriptorHeapDesc rtvDesc{};
    rtvDesc.Type = RHI::RHIDescriptorHeapType::RTV;
    rtvDesc.Capacity = 1;
    m_rtvHeap = device.CreateDescriptorHeap(rtvDesc);

    RHI::RHIDescriptorHeapDesc srvDesc{};
    srvDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    srvDesc.Capacity = 1;
    srvDesc.ShaderVisible = true;
    m_srvHeap = device.CreateDescriptorHeap(srvDesc);

    if (!m_rootSignature || !m_pipeline || !m_texture ||
        !m_rtvHeap || !m_srvHeap)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to allocate BRDF LUT resources");
        Shutdown();
        return false;
    }

    if (!m_rtvHeap->CreateRenderTargetView(*m_texture, 0).Valid)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create BRDF LUT RTV");
        Shutdown();
        return false;
    }
    m_srv = m_srvHeap->CreateShaderResourceView(*m_texture, 0);
    if (!m_srv.Valid)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create BRDF LUT SRV");
        Shutdown();
        return false;
    }

    m_vertexShader = std::move(vs.Bytecode);
    m_pixelShader = std::move(ps.Bytecode);
    m_initialized = true;
    return true;
}

bool BRDFLUT::Generate(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence)
{
    if (!m_initialized)
    {
        return false;
    }

    auto commandList = device.CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!commandList || !commandList->Reset())
    {
        AETHER_LOG_ERROR("Renderer", "Failed to reset BRDF LUT command list");
        return false;
    }

    if (m_generated)
    {
        commandList->TransitionBarrier(
            *m_texture, RHI::RHIResourceState::ShaderResource,
            RHI::RHIResourceState::RenderTarget);
    }

    commandList->SetRootSignature(*m_rootSignature);
    commandList->SetPipelineState(*m_pipeline);
    commandList->SetRenderTarget(m_rtvHeap->GetCPUHandle(0));
    commandList->SetViewport(0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize));
    commandList->SetScissorRect(0, 0, static_cast<int32_t>(kSize), static_cast<int32_t>(kSize));
    commandList->Draw(3);

    commandList->TransitionBarrier(
        *m_texture, RHI::RHIResourceState::RenderTarget,
        RHI::RHIResourceState::ShaderResource);
    if (!commandList->Close())
    {
        return false;
    }

    const uint64_t fenceValue = fence.GetCompletedValue() + 1;
    queue.Execute(*commandList);
    queue.Signal(fence, fenceValue);
    if (!fence.Wait(fenceValue))
    {
        AETHER_LOG_ERROR("Renderer", "BRDF LUT fence wait failed");
        return false;
    }
    m_generated = true;
    return true;
}

void BRDFLUT::Shutdown()
{
    m_srv = {};
    m_srvHeap.reset();
    m_rtvHeap.reset();
    m_texture.reset();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_pixelShader.clear();
    m_generated = false;
    m_initialized = false;
}

} // namespace Aether::Renderer
