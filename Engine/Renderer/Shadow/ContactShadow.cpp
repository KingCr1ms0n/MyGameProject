#include "Renderer/Shadow/ContactShadow.h"

#include <algorithm>
#include <cstring>

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Shadow/ShadowMap.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

namespace
{
ContactShadowConfig SanitizeConfig(const ContactShadowConfig& input)
{
    ContactShadowConfig result = input;
    result.MaxRayDistance = std::clamp(input.MaxRayDistance, 0.05f, 4.0f);
    result.DepthBias = std::clamp(input.DepthBias, 0.001f, 0.5f);
    result.Strength = std::clamp(input.Strength, 0.0f, 1.0f);
    result.SampleCount = std::clamp(input.SampleCount, 4u, 16u);
    return result;
}
} // namespace

bool ContactShadow::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& shadowShaderFilePath,
    const ContactShadowConfig& config)
{
    Shutdown();
    m_device = &device;
    m_config = SanitizeConfig(config);

    const ShaderCompileResult vs =
        compiler.CompileFile(shadowShaderFilePath, "VSMain", "vs_6_0");
    if (!vs.Success)
    {
        AETHER_LOG_ERROR("Renderer",
            "Contact shadow vertex shader compilation failed: ", vs.Diagnostics);
        Shutdown();
        return false;
    }
    m_vertexShader = std::move(vs.Bytecode);

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = kObjectConstantsParameter + 1;
    m_rootSignature = device.CreateRootSignature(rootDesc);

    if (!CreatePipeline(device, m_vertexShader))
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
        bufferDesc.DebugName = "ContactShadowConstants";
        auto buffer = device.CreateBuffer(bufferDesc);
        if (!buffer)
        {
            Shutdown();
            return false;
        }
        m_constants.push_back(std::move(buffer));
    }
    m_constantsReady = true;

    AETHER_LOG_INFO("Renderer", "Screen-space contact shadow initialized (",
        m_config.SampleCount, " steps, max distance = ", m_config.MaxRayDistance,
        ", strength = ", m_config.Strength, ")");
    return true;
}

bool ContactShadow::CreatePipeline(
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
    // Match the main pass's front-face convention so the contact depth buffer
    // describes the same visible surfaces that PBR shading will evaluate.
    pipelineDesc.CullMode = RHI::RHICullMode::Back;
    pipelineDesc.DepthTestEnabled = true;
    pipelineDesc.DepthWriteEnabled = true;

    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);
    return m_pipeline != nullptr;
}

bool ContactShadow::CreateDepthResources(uint32_t width, uint32_t height)
{
    m_dsvHeap.reset();
    m_depthTexture.reset();
    m_dsv = {};
    m_width = 0;
    m_height = 0;
    m_inShaderResourceState = false;

    RHI::RHITextureDesc depthDesc{};
    depthDesc.Width = width;
    depthDesc.Height = height;
    depthDesc.Format = RHI::RHIFormat::D32_FLOAT;
    depthDesc.Usage = RHI::RHITextureUsage::DepthStencil;
    depthDesc.InitialState = RHI::RHIResourceState::DepthWrite;
    depthDesc.DebugName = "ContactShadowDepth";
    m_depthTexture = m_device->CreateTexture(depthDesc);

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::DSV;
    heapDesc.Capacity = 1;
    m_dsvHeap = m_device->CreateDescriptorHeap(heapDesc);

    if (!m_depthTexture || !m_dsvHeap)
    {
        return false;
    }
    m_dsv = m_dsvHeap->CreateDepthStencilView(*m_depthTexture, 0);
    if (!m_dsv.Valid)
    {
        m_dsvHeap.reset();
        m_depthTexture.reset();
        return false;
    }
    m_width = width;
    m_height = height;
    return true;
}

bool ContactShadow::EnsureSize(uint32_t width, uint32_t height)
{
    if (!IsInitialized() || width == 0 || height == 0)
    {
        return false;
    }
    if (HasDepthBuffer() && m_width == width && m_height == height)
    {
        return true;
    }
    if (!CreateDepthResources(width, height))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create contact shadow depth (",
            width, "x", height, ")");
        return false;
    }
    return true;
}

void ContactShadow::SetConfig(const ContactShadowConfig& config)
{
    m_config = SanitizeConfig(config);
}

void ContactShadow::BeginPass(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    const Math::Matrix4x4& viewProjection)
{
    if (!HasDepthBuffer() || frameIndex >= m_constants.size())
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

    commandList.ClearDepthStencil(m_dsv, 1.0f);
    commandList.SetRenderTarget({}, m_dsv);
    commandList.SetViewport(0.0f, 0.0f,
        static_cast<float>(m_width), static_cast<float>(m_height));
    commandList.SetScissorRect(
        0, 0, static_cast<int32_t>(m_width), static_cast<int32_t>(m_height));
    commandList.SetRootSignature(*m_rootSignature);
    commandList.SetPipelineState(*m_pipeline);
    commandList.SetGraphicsRootConstantBuffer(
        kShadowConstantsParameter, *m_constants[frameIndex]);
}

void ContactShadow::EndPass(RHI::RHICommandList& commandList)
{
    if (!HasDepthBuffer() || m_inShaderResourceState)
    {
        return;
    }
    commandList.TransitionBarrier(
        *m_depthTexture,
        RHI::RHIResourceState::DepthWrite,
        RHI::RHIResourceState::ShaderResource);
    m_inShaderResourceState = true;
}

void ContactShadow::Shutdown()
{
    m_constants.clear();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_dsv = {};
    m_dsvHeap.reset();
    m_depthTexture.reset();
    m_width = 0;
    m_height = 0;
    m_constantsReady = false;
    m_inShaderResourceState = false;
    m_device = nullptr;
    m_config = {};
}

} // namespace Aether::Renderer
