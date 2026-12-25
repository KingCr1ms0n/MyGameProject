#include "Renderer/Texture/IBLMap.h"

#include <algorithm>
#include <cstring>

#include "Core/Logging/Log.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIFence.h"

namespace Aether::Renderer
{

namespace
{

RHI::RHITextureDesc MakeCubeRenderTargetDesc(
    uint32_t faceSize, uint16_t mipLevels, const char* debugName)
{
    RHI::RHITextureDesc desc{};
    desc.Width = faceSize;
    desc.Height = faceSize;
    desc.DepthOrArraySize = 6;
    desc.MipLevels = mipLevels;
    desc.Format = RHI::RHIFormat::R16G16B16A16_FLOAT;
    desc.Dimension = RHI::RHITextureDimension::TextureCube;
    desc.Usage = RHI::RHITextureUsage::RenderTarget |
                 RHI::RHITextureUsage::ShaderResource;
    desc.InitialState = RHI::RHIResourceState::RenderTarget;
    desc.DebugName = debugName;
    return desc;
}

} // namespace

bool IBLMap::Initialize(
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
        AETHER_LOG_ERROR("Renderer", "IBL convolution shader compilation failed: ",
            vs.Success ? ps.Diagnostics : vs.Diagnostics);
        return false;
    }

    // b0 = ConvolutionConstants, t0 = source cube, s0 = linear clamp sampler.
    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = 1;
    RHI::RHIDescriptorTableDesc sourceTable{};
    sourceTable.Visibility = RHI::RHIShaderVisibility::Pixel;
    sourceTable.Ranges.push_back({ RHI::RHIDescriptorType::SRV, 0, 1, 0 });
    rootDesc.Tables.push_back(sourceTable);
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
    pipelineDesc.ColorTargetFormat = RHI::RHIFormat::R16G16B16A16_FLOAT;
    pipelineDesc.DepthStencilFormat = RHI::RHIFormat::Unknown;
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    pipelineDesc.DepthTestEnabled = false;
    pipelineDesc.DepthWriteEnabled = false;
    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);

    RHI::RHIBufferDesc constantsDesc{};
    constantsDesc.SizeInBytes = kTotalDraws * kConstantSlotSize;
    constantsDesc.Usage = RHI::RHIBufferUsage::Constant;
    constantsDesc.CPUAccessible = true;
    constantsDesc.DebugName = "IBLConvolutionConstants";
    m_constantsBuffer = device.CreateBuffer(constantsDesc);

    m_irradiance = device.CreateTexture(MakeCubeRenderTargetDesc(
        kIrradianceFaceSize, 1, "IBLIrradianceCube"));
    m_prefiltered = device.CreateTexture(MakeCubeRenderTargetDesc(
        kPrefilterBaseSize, static_cast<uint16_t>(kPrefilterMipLevels),
        "IBLPrefilteredCube"));

    RHI::RHIDescriptorHeapDesc irradianceRTVDesc{};
    irradianceRTVDesc.Type = RHI::RHIDescriptorHeapType::RTV;
    irradianceRTVDesc.Capacity = 6;
    m_irradianceRTVHeap = device.CreateDescriptorHeap(irradianceRTVDesc);

    RHI::RHIDescriptorHeapDesc prefilteredRTVDesc{};
    prefilteredRTVDesc.Type = RHI::RHIDescriptorHeapType::RTV;
    prefilteredRTVDesc.Capacity = 6 * kPrefilterMipLevels;
    m_prefilteredRTVHeap = device.CreateDescriptorHeap(prefilteredRTVDesc);

    RHI::RHIDescriptorHeapDesc srvDesc{};
    srvDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    srvDesc.Capacity = 1;
    srvDesc.ShaderVisible = true;
    m_irradianceSRVHeap = device.CreateDescriptorHeap(srvDesc);
    m_prefilteredSRVHeap = device.CreateDescriptorHeap(srvDesc);

    if (!m_rootSignature || !m_pipeline || !m_constantsBuffer ||
        !m_irradiance || !m_prefiltered ||
        !m_irradianceRTVHeap || !m_prefilteredRTVHeap ||
        !m_irradianceSRVHeap || !m_prefilteredSRVHeap)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to allocate IBL resources");
        Shutdown();
        return false;
    }

    for (uint32_t face = 0; face < 6; ++face)
    {
        if (!m_irradianceRTVHeap->CreateRenderTargetView(
                *m_irradiance, face, 0, face).Valid)
        {
            AETHER_LOG_ERROR("Renderer", "Failed to create irradiance cube RTV");
            Shutdown();
            return false;
        }
    }
    for (uint32_t mip = 0; mip < kPrefilterMipLevels; ++mip)
    {
        for (uint32_t face = 0; face < 6; ++face)
        {
            const uint32_t index = mip * 6 + face;
            if (!m_prefilteredRTVHeap->CreateRenderTargetView(
                    *m_prefiltered, index, mip, face).Valid)
            {
                AETHER_LOG_ERROR("Renderer", "Failed to create prefiltered cube RTV");
                Shutdown();
                return false;
            }
        }
    }
    m_irradianceSRV = m_irradianceSRVHeap->CreateShaderResourceView(*m_irradiance, 0);
    m_prefilteredSRV = m_prefilteredSRVHeap->CreateShaderResourceView(*m_prefiltered, 0);
    if (!m_irradianceSRV.Valid || !m_prefilteredSRV.Valid)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create IBL cube SRVs");
        Shutdown();
        return false;
    }

    m_vertexShader = std::move(vs.Bytecode);
    m_pixelShader = std::move(ps.Bytecode);
    m_initialized = true;
    return true;
}

bool IBLMap::Generate(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    const EnvironmentMap& source)
{
    if (!m_initialized || !source.IsInitialized())
    {
        return false;
    }

    auto* mapped = static_cast<uint8_t*>(m_constantsBuffer->Map());
    if (!mapped)
    {
        return false;
    }
    const uint32_t maxMip = kPrefilterMipLevels - 1;
    const auto writeSlot = [&](uint32_t slot, float face, float mip,
                               float roughness, float mode, float faceSize,
                               float sampleCount)
    {
        ConvolutionConstants constants{};
        constants.Params = { face, mip, roughness, mode };
        constants.Dimensions = { faceSize, sampleCount, static_cast<float>(maxMip), 0.0f };
        std::memcpy(mapped + static_cast<std::size_t>(slot) * kConstantSlotSize,
                    &constants, sizeof(constants));
    };
    for (uint32_t face = 0; face < 6; ++face)
    {
        writeSlot(face, static_cast<float>(face), 0.0f, 0.0f, 0.0f,
                  static_cast<float>(kIrradianceFaceSize),
                  static_cast<float>(kDiffuseSamples));
    }
    for (uint32_t mip = 0; mip < kPrefilterMipLevels; ++mip)
    {
        const float roughness = mip == 0
            ? 0.045f
            : static_cast<float>(mip) / static_cast<float>(maxMip);
        const float faceSize = static_cast<float>(
            kPrefilterBaseSize >> mip);
        for (uint32_t face = 0; face < 6; ++face)
        {
            writeSlot(6 + mip * 6 + face, static_cast<float>(face),
                      static_cast<float>(mip), roughness, 1.0f,
                      faceSize, static_cast<float>(kSpecularSamples));
        }
    }
    m_constantsBuffer->Unmap();

    auto commandList = device.CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!commandList || !commandList->Reset())
    {
        AETHER_LOG_ERROR("Renderer", "Failed to reset IBL convolution command list");
        return false;
    }

    if (m_convolved)
    {
        commandList->TransitionBarrier(
            *m_irradiance, RHI::RHIResourceState::ShaderResource,
            RHI::RHIResourceState::RenderTarget);
        commandList->TransitionBarrier(
            *m_prefiltered, RHI::RHIResourceState::ShaderResource,
            RHI::RHIResourceState::RenderTarget);
    }

    commandList->SetRootSignature(*m_rootSignature);
    commandList->SetPipelineState(*m_pipeline);
    commandList->SetDescriptorHeap(source.GetSRVHeap());
    commandList->SetGraphicsRootDescriptorTable(1, source.GetSRVHeap(), 0);

    for (uint32_t face = 0; face < 6; ++face)
    {
        commandList->SetRenderTarget(m_irradianceRTVHeap->GetCPUHandle(face));
        commandList->SetViewport(0.0f, 0.0f,
            static_cast<float>(kIrradianceFaceSize),
            static_cast<float>(kIrradianceFaceSize));
        commandList->SetScissorRect(0, 0,
            static_cast<int32_t>(kIrradianceFaceSize),
            static_cast<int32_t>(kIrradianceFaceSize));
        commandList->SetGraphicsRootConstantBuffer(
            0, *m_constantsBuffer, face * kConstantSlotSize);
        commandList->Draw(3);
    }

    for (uint32_t mip = 0; mip < kPrefilterMipLevels; ++mip)
    {
        const int32_t faceSize =
            static_cast<int32_t>(kPrefilterBaseSize >> mip);
        for (uint32_t face = 0; face < 6; ++face)
        {
            const uint32_t index = mip * 6 + face;
            commandList->SetRenderTarget(m_prefilteredRTVHeap->GetCPUHandle(index));
            commandList->SetViewport(0.0f, 0.0f,
                static_cast<float>(faceSize), static_cast<float>(faceSize));
            commandList->SetScissorRect(0, 0, faceSize, faceSize);
            commandList->SetGraphicsRootConstantBuffer(
                0, *m_constantsBuffer, (6 + index) * kConstantSlotSize);
            commandList->Draw(3);
        }
    }

    commandList->TransitionBarrier(
        *m_irradiance, RHI::RHIResourceState::RenderTarget,
        RHI::RHIResourceState::ShaderResource);
    commandList->TransitionBarrier(
        *m_prefiltered, RHI::RHIResourceState::RenderTarget,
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
        AETHER_LOG_ERROR("Renderer", "IBL convolution fence wait failed");
        return false;
    }
    m_convolved = true;
    return true;
}

void IBLMap::Shutdown()
{
    m_irradianceSRV = {};
    m_prefilteredSRV = {};
    m_irradianceSRVHeap.reset();
    m_prefilteredSRVHeap.reset();
    m_irradianceRTVHeap.reset();
    m_prefilteredRTVHeap.reset();
    m_prefiltered.reset();
    m_irradiance.reset();
    m_constantsBuffer.reset();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_pixelShader.clear();
    m_convolved = false;
    m_initialized = false;
}

} // namespace Aether::Renderer
