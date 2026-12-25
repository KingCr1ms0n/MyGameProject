#include "Renderer/Shadow/ShadowMap.h"

#include <cstring>

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

bool ShadowMap::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& shaderFilePath,
    const ShadowMapConfig& config)
{
    Shutdown();
    m_device = &device;
    m_config = config;
    if (m_config.Resolution < 64u)
    {
        m_config.Resolution = 64u;
    }

    const ShaderCompileResult vs =
        compiler.CompileFile(shaderFilePath, "VSMain", "vs_6_0");
    if (!vs.Success)
    {
        AETHER_LOG_ERROR("Renderer", "Shadow vertex shader compilation failed: ", vs.Diagnostics);
        Shutdown();
        return false;
    }
    m_vertexShader = std::move(vs.Bytecode);

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = kObjectConstantsParameter + 1;
    m_rootSignature = device.CreateRootSignature(rootDesc);

    if (!InitializeResources(device) || !CreatePipeline(device, m_vertexShader))
    {
        Shutdown();
        return false;
    }

    m_constants.clear();
    m_constants.reserve(RHI::RHIContext::kFramesInFlight);
    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        RHI::RHIBufferDesc bufferDesc{};
        bufferDesc.SizeInBytes = sizeof(ShadowConstants);
        bufferDesc.Usage = RHI::RHIBufferUsage::Constant;
        bufferDesc.CPUAccessible = true;
        bufferDesc.DebugName = "ShadowConstants";
        auto buffer = device.CreateBuffer(bufferDesc);
        if (!buffer)
        {
            Shutdown();
            return false;
        }
        m_constants.push_back(std::move(buffer));
    }
    m_constantsReady = true;

    AETHER_LOG_INFO("Renderer", "Directional shadow map initialized (",
        m_config.Resolution, "x", m_config.Resolution,
        ", slope bias = ", m_config.SlopeScaledDepthBias,
        ", PCF radius = ", m_config.PCFRadius, ")");
    return true;
}

bool ShadowMap::InitializeResources(RHI::RHIDevice& device)
{
    m_dsvHeap.reset();
    m_depthTexture.reset();
    m_dsv = {};

    RHI::RHITextureDesc depthDesc{};
    depthDesc.Width = m_config.Resolution;
    depthDesc.Height = m_config.Resolution;
    depthDesc.Format = RHI::RHIFormat::D32_FLOAT;
    depthDesc.Usage = RHI::RHITextureUsage::DepthStencil;
    depthDesc.InitialState = RHI::RHIResourceState::DepthWrite;
    depthDesc.DebugName = "DirectionalShadowMap";
    m_depthTexture = device.CreateTexture(depthDesc);

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::DSV;
    heapDesc.Capacity = 1;
    m_dsvHeap = device.CreateDescriptorHeap(heapDesc);

    if (!m_depthTexture || !m_dsvHeap)
    {
        return false;
    }
    m_dsv = m_dsvHeap->CreateDepthStencilView(*m_depthTexture, 0);
    m_inShaderResourceState = false;
    return m_dsv.Valid;
}

bool ShadowMap::CreatePipeline(
    RHI::RHIDevice& device, const std::vector<uint8_t>& vertexShader)
{
    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = m_rootSignature.get();
    pipelineDesc.VertexShader = { vertexShader.data(),
        static_cast<uint32_t>(vertexShader.size()) };
    pipelineDesc.VertexAttributes = {
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 },
        { "NORMAL",   0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 12 },
        { "TEXCOORD", 0, RHI::RHIFormat::R32G32_FLOAT,       0, 24 },
        { "TANGENT",  0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 32 },
        { "COLOR",    0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 48 }
    };
    pipelineDesc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    pipelineDesc.ColorTargetFormat = RHI::RHIFormat::Unknown; // depth-only pass
    pipelineDesc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    pipelineDesc.Topology = RHI::RHIPrimitiveTopology::TriangleList;
    // Render both faces so single-sided geometry (planes, triangles) also casts
    // shadows; slope-scaled rasterizer bias suppresses self-shadow acne.
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    pipelineDesc.DepthTestEnabled = true;
    pipelineDesc.DepthWriteEnabled = true;
    pipelineDesc.DepthBias = m_config.DepthBias;
    pipelineDesc.SlopeScaledDepthBias = m_config.SlopeScaledDepthBias;

    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);
    return m_pipeline != nullptr;
}

void ShadowMap::SetConfig(const ShadowMapConfig& config)
{
    if (!m_device || !IsInitialized())
    {
        return;
    }
    const ShadowMapConfig previous = m_config;
    m_config = config;
    if (m_config.Resolution < 64u)
    {
        m_config.Resolution = 64u;
    }

    if (m_config.Resolution != previous.Resolution)
    {
        if (!InitializeResources(*m_device))
        {
            AETHER_LOG_ERROR("Renderer", "Failed to resize shadow map to ",
                m_config.Resolution, "x", m_config.Resolution);
            m_config = previous;
            InitializeResources(*m_device);
            return;
        }
    }
    if (m_config.DepthBias != previous.DepthBias ||
        m_config.SlopeScaledDepthBias != previous.SlopeScaledDepthBias)
    {
        CreatePipeline(*m_device, m_vertexShader);
    }
}

void ShadowMap::BeginPass(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    const Math::Matrix4x4& viewProjection)
{
    if (!IsInitialized() || frameIndex >= m_constants.size())
    {
        return;
    }

    ShadowConstants constants{};
    constants.ViewProjection = viewProjection;
    void* mapped = m_constants[frameIndex]->Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        m_constants[frameIndex]->Unmap();
    }

    if (m_inShaderResourceState)
    {
        commandList.TransitionBarrier(
            *m_depthTexture,
            RHI::RHIResourceState::ShaderResource,
            RHI::RHIResourceState::DepthWrite);
        m_inShaderResourceState = false;
    }

    const float resolution = static_cast<float>(m_config.Resolution);
    commandList.ClearDepthStencil(m_dsv, 1.0f);
    commandList.SetRenderTarget({}, m_dsv);
    commandList.SetViewport(0.0f, 0.0f, resolution, resolution);
    commandList.SetScissorRect(
        0, 0, static_cast<int32_t>(m_config.Resolution),
        static_cast<int32_t>(m_config.Resolution));
    commandList.SetRootSignature(*m_rootSignature);
    commandList.SetPipelineState(*m_pipeline);
    commandList.SetGraphicsRootConstantBuffer(
        kShadowConstantsParameter, *m_constants[frameIndex]);
}

void ShadowMap::EndPass(RHI::RHICommandList& commandList)
{
    if (!IsInitialized() || m_inShaderResourceState)
    {
        return;
    }
    commandList.TransitionBarrier(
        *m_depthTexture,
        RHI::RHIResourceState::DepthWrite,
        RHI::RHIResourceState::ShaderResource);
    m_inShaderResourceState = true;
}

void ShadowMap::Shutdown()
{
    m_constants.clear();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_dsv = {};
    m_dsvHeap.reset();
    m_depthTexture.reset();
    m_constantsReady = false;
    m_inShaderResourceState = false;
    m_device = nullptr;
    m_config = {};
}

} // namespace Aether::Renderer
