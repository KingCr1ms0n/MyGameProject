#include "Renderer/PostProcess/ModernPipeline.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Material/BasicMaterial.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Material/SkyboxMaterial.h"
#include "Renderer/Renderer.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIFence.h"

namespace Aether::Renderer
{

namespace
{

// Low-discrepancy Halton sequence for TAA sub-pixel jitter.
float Halton(uint32_t index, uint32_t base)
{
    float result = 0.0f;
    float fraction = 1.0f / static_cast<float>(base);
    while (index > 0u)
    {
        result += fraction * static_cast<float>(index % base);
        index /= base;
        fraction /= static_cast<float>(base);
    }
    return result;
}

RHI::RHITextureDesc MakeColorDesc(
    uint32_t width, uint32_t height, RHI::RHIFormat format, const char* name)
{
    RHI::RHITextureDesc desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = format;
    desc.Usage = RHI::RHITextureUsage::RenderTarget |
                 RHI::RHITextureUsage::ShaderResource;
    desc.InitialState = RHI::RHIResourceState::ShaderResource;
    desc.DebugName = name;
    return desc;
}

RHI::RHIDescriptorHandle CreateSRV(
    RHI::RHIDescriptorHeap& heap, uint32_t slot, const RHI::RHITexture& texture)
{
    return heap.CreateShaderResourceView(
        const_cast<RHI::RHITexture&>(texture), slot);
}

} // namespace

bool ModernPipeline::IsActive() const
{
    return m_config.HDREnabled || m_config.DeferredEnabled ||
           m_config.BloomEnabled || m_config.ToneMappingEnabled ||
           m_config.ColorGradingEnabled || m_config.TAAEnabled ||
           m_config.SSAOEnabled || m_config.AtmosphereEnabled ||
           m_config.VolumetricFogEnabled || m_config.MotionBlurEnabled ||
           m_config.DepthOfFieldEnabled || m_config.SunShaftsEnabled ||
           m_config.RayTracingEnabled || m_config.GlobalIlluminationEnabled ||
           m_config.GpuCullingEnabled || m_config.GpuDrivenRenderingEnabled;
}

bool ModernPipeline::Initialize(
    RHI::RHIDevice& device,
    RHI::RHIContext& context,
    ShaderCompiler& compiler,
    Renderer& renderer)
{
    Shutdown();
    m_device = &device;
    m_context = &context;
    m_compiler = &compiler;
    m_renderer = &renderer;

    if (!InitializePasses())
    {
        Shutdown();
        return false;
    }

    RHI::RHIBufferDesc postDesc{};
    postDesc.SizeInBytes = sizeof(PostConstants);
    postDesc.Usage = RHI::RHIBufferUsage::Constant;
    postDesc.CPUAccessible = true;
    postDesc.DebugName = "Stage7PostConstants";
    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        auto buffer = device.CreateBuffer(postDesc);
        if (!buffer)
        {
            Shutdown();
            return false;
        }
        m_postConstants.push_back(std::move(buffer));
    }

    RHI::RHIBufferDesc debugViewDesc{};
    debugViewDesc.SizeInBytes = sizeof(DebugViewConstants);
    debugViewDesc.Usage = RHI::RHIBufferUsage::Constant;
    debugViewDesc.CPUAccessible = true;
    debugViewDesc.DebugName = "M6DebugViewConstants";
    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        auto buffer = device.CreateBuffer(debugViewDesc);
        if (!buffer)
        {
            Shutdown();
            return false;
        }
        m_debugViewConstants.push_back(std::move(buffer));
    }

    RHI::RHIBufferDesc atmosphereDesc{};
    atmosphereDesc.SizeInBytes = sizeof(AtmosphereConstants);
    atmosphereDesc.Usage = RHI::RHIBufferUsage::Constant;
    atmosphereDesc.CPUAccessible = true;
    atmosphereDesc.DebugName = "Stage11AtmosphereConstants";
    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        auto buffer = device.CreateBuffer(atmosphereDesc);
        if (!buffer)
        {
            Shutdown();
            return false;
        }
        m_atmosphereConstants.push_back(std::move(buffer));
    }

    RHI::RHIBufferDesc defaultPBRDesc{};
    defaultPBRDesc.SizeInBytes = sizeof(PBRMaterialConstants);
    defaultPBRDesc.Usage = RHI::RHIBufferUsage::Constant;
    defaultPBRDesc.CPUAccessible = true;
    defaultPBRDesc.DebugName = "Stage7DefaultPBRConstants";
    m_defaultPBRConstants = device.CreateBuffer(defaultPBRDesc);
    if (m_defaultPBRConstants)
    {
        PBRMaterialConstants defaults{};
        defaults.BaseColorFactor = Math::Vector4::One();
        defaults.Params = { 0.0f, 0.5f, 1.0f, 0.0f };
        defaults.NormalParams = { 1.0f, 0.0f, 0.0f, 0.0f };
        void* mapped = m_defaultPBRConstants->Map();
        if (mapped)
        {
            std::memcpy(mapped, &defaults, sizeof(defaults));
            m_defaultPBRConstants->Unmap();
        }
    }
    if (!m_defaultPBRConstants)
    {
        Shutdown();
        return false;
    }

    InitializeRayTracing();
    m_gpuCulling = std::make_unique<GpuCulling>();
    if (!m_gpuCulling->Initialize(device, context, compiler))
    {
        AETHER_LOG_WARNING("Renderer", "GPU culling pipeline unavailable; opt-in disabled");
        m_gpuCulling.reset();
    }
    m_initialized = true;
    return true;
}

bool ModernPipeline::InitializeRayTracing()
{
    if (!m_device || !m_compiler || !m_device->IsRayTracingSupported())
    {
        return false;
    }
    m_rayTracing = m_device->CreateRayTracing();
    if (!m_rayTracing || !m_rayTracing->IsSupported())
    {
        m_rayTracing.reset();
        return false;
    }

    // Inline RayQuery requires Shader Model 6.6+ (DXR 1.1).
    const ShaderCompileResult library = m_compiler->CompileFile(
        AETHER_RAY_TRACING_SHADER_PATH, "", "lib_6_6");
    if (!library.Success)
    {
        AETHER_LOG_WARNING("Renderer", "RayTracing library compile failed: ",
            library.Diagnostics);
        m_rayTracing.reset();
        return false;
    }
    m_rtLibraryBytecode = library.Bytecode;

    RHI::RHIRayTracingPipelineDesc pipelineDesc{};
    pipelineDesc.LibraryBytecode = m_rtLibraryBytecode;
    pipelineDesc.RayGenEntry = "RayGen";
    pipelineDesc.MaxRecursionDepth = 1;
    m_rtPipeline = m_rayTracing->CreatePipeline(pipelineDesc);
    if (!m_rtPipeline || !m_rtPipeline->IsValid())
    {
        AETHER_LOG_WARNING("Renderer", "RayTracing pipeline creation failed");
        m_rtLibraryBytecode.clear();
        m_rayTracing.reset();
        return false;
    }

    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        RHI::RHIBufferDesc constantDesc{};
        constantDesc.SizeInBytes = sizeof(RayTracingConstants);
        constantDesc.Usage = RHI::RHIBufferUsage::Constant;
        constantDesc.CPUAccessible = true;
        constantDesc.DebugName = "Stage11RayTracingConstants";
        auto constants = m_device->CreateBuffer(constantDesc);
        if (!constants)
        {
            return false;
        }
        m_rtConstants.push_back(std::move(constants));

        RHI::RHIBufferDesc materialDesc{};
        materialDesc.SizeInBytes = 32u * 64u;
        materialDesc.Usage = RHI::RHIBufferUsage::Structured;
        materialDesc.CPUAccessible = true;
        materialDesc.DebugName = "Stage11RayTracingMaterials";
        auto materials = m_device->CreateBuffer(materialDesc);
        if (!materials)
        {
            return false;
        }
        m_rtMaterials.push_back(std::move(materials));
    }

    AETHER_LOG_INFO("Renderer", "DXR Ray Tracing initialized (Tier 1.",
        m_rayTracing->GetTier() - 10u, ", inline RayQuery reflection & shadow)");
    return true;
}

bool ModernPipeline::InitializePasses()
{
    const RHI::RHIFormat hdrFormat = RHI::RHIFormat::R16G16B16A16_FLOAT;
    const RHI::RHIFormat ldrFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
    const std::string fullscreenVS = AETHER_FULLSCREEN_SHADER_PATH;
    const std::string pbrShader = AETHER_PBR_SHADER_PATH;

    // GBuffer material shares PBR.hlsl's root signature and bindings.
    const ShaderCompileResult vs = m_compiler->CompileFile(
        AETHER_GBUFFER_SHADER_PATH, "VSMain", "vs_6_0");
    const ShaderCompileResult ps = m_compiler->CompileFile(
        AETHER_GBUFFER_SHADER_PATH, "GBufferPSMain", "ps_6_0");
    if (!vs.Success || !ps.Success)
    {
        AETHER_LOG_ERROR("Renderer", "GBuffer shader compilation failed: ",
            vs.Success ? ps.Diagnostics : vs.Diagnostics);
        return false;
    }
    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = PBRMaterial::kMaterialConstantsParameter + 1;
    for (uint32_t reg = 0; reg < PBRMaterial::kMaterialTextureCount; ++reg)
    {
        RHI::RHIDescriptorTableDesc table{};
        table.Visibility = RHI::RHIShaderVisibility::Pixel;
        table.Ranges.push_back({ RHI::RHIDescriptorType::SRV, reg, 1, 0 });
        rootDesc.Tables.push_back(table);
    }
    rootDesc.StaticSamplers.push_back(FullscreenPass::MakeSampler(0));
    rootDesc.StaticSamplers.push_back(FullscreenPass::MakeSampler(1, true));
    rootDesc.StaticSamplers.push_back(FullscreenPass::MakeSampler(2));
    rootDesc.StaticSamplers.push_back(FullscreenPass::MakeSampler(3, false, true));
    rootDesc.StaticSamplers.push_back(FullscreenPass::MakeSampler(4, true));
    rootDesc.StaticSamplers.push_back(FullscreenPass::MakeSampler(5, false, false, true));
    RHI::RHIStaticSamplerDesc materialSampler = FullscreenPass::MakeSampler(6, true);
    materialSampler.MaxAnisotropy = 8;
    rootDesc.StaticSamplers.push_back(materialSampler);
    m_gbufferRootSignature = m_device->CreateRootSignature(rootDesc);

    RHI::RHIGraphicsPipelineDesc gbufferDesc{};
    gbufferDesc.RootSignature = m_gbufferRootSignature.get();
    gbufferDesc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
    gbufferDesc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
    gbufferDesc.VertexAttributes = {
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 },
        { "NORMAL",   0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 12 },
        { "TEXCOORD", 0, RHI::RHIFormat::R32G32_FLOAT,       0, 24 },
        { "TANGENT",  0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 32 },
        { "COLOR",    0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 48 }
    };
    gbufferDesc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    gbufferDesc.ColorTargetFormats = { hdrFormat, hdrFormat, hdrFormat };
    gbufferDesc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    gbufferDesc.CullMode = RHI::RHICullMode::Back;
    m_gbufferPipeline = m_device->CreateGraphicsPipeline(gbufferDesc);
    if (!m_gbufferRootSignature || !m_gbufferPipeline)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create GBuffer pipeline");
        return false;
    }
    m_gbufferVS = std::move(vs.Bytecode);
    m_gbufferPS = std::move(ps.Bytecode);

    // M7-02: instanced GBuffer pipeline for VegetationSystem batches. Reuses
    // the exact same PBR root parameter indices (3..14 for t0..t11) and adds
    // three vertex-stage SRV tables (t12=instances, t13=wind, t14=params).
    {
        const auto fvs = m_compiler->CompileFile(
            AETHER_GBUFFER_INSTANCED_SHADER_PATH, "InstancedVSMain", "vs_6_0");
        const auto fps = m_compiler->CompileFile(
            AETHER_GBUFFER_INSTANCED_SHADER_PATH, "GBufferInstancedPSMain", "ps_6_0");
        if (!fvs.Success || !fps.Success)
        {
            AETHER_LOG_ERROR("Renderer", "Instanced GBuffer shader failed: ",
                fvs.Success ? fps.Diagnostics : fvs.Diagnostics);
            return false;
        }
        RHI::RHIRootSignatureDesc fres{};
        // b3 carries the per-batch instance offset for g_Instances / g_WindData.
        fres.RootConstantBufferCount = PBRMaterial::kMaterialConstantsParameter + 2;
        for (uint32_t reg = 0; reg < PBRMaterial::kMaterialTextureCount; ++reg)
        {
            RHI::RHIDescriptorTableDesc table{};
            table.Visibility = RHI::RHIShaderVisibility::Pixel;
            table.Ranges.push_back({ RHI::RHIDescriptorType::SRV, reg, 1, 0 });
            fres.Tables.push_back(table);
        }
        for (uint32_t reg = PBRMaterial::kMaterialTextureCount;
             reg < PBRMaterial::kMaterialTextureCount + 3; ++reg)
        {
            RHI::RHIDescriptorTableDesc table{};
            table.Visibility = RHI::RHIShaderVisibility::Vertex;
            table.Ranges.push_back({ RHI::RHIDescriptorType::SRV, reg, 1, 0 });
            fres.Tables.push_back(table);
        }
        fres.StaticSamplers = rootDesc.StaticSamplers;
        m_foliageRootSignature = m_device->CreateRootSignature(fres);

        RHI::RHIGraphicsPipelineDesc fdesc = gbufferDesc;
        fdesc.RootSignature = m_foliageRootSignature.get();
        fdesc.VertexShader = { fvs.Bytecode.data(), static_cast<uint32_t>(fvs.Bytecode.size()) };
        fdesc.PixelShader = { fps.Bytecode.data(), static_cast<uint32_t>(fps.Bytecode.size()) };
        fdesc.CullMode = RHI::RHICullMode::None;
        m_foliagePipeline = m_device->CreateGraphicsPipeline(fdesc);
        if (!m_foliageRootSignature || !m_foliagePipeline)
        {
            AETHER_LOG_ERROR("Renderer", "Failed to create instanced GBuffer pipeline");
            return false;
        }
        RHI::RHIBufferDesc paramsDesc{};
        paramsDesc.SizeInBytes = sizeof(Math::Vector4) * 2u;
        paramsDesc.Usage = RHI::RHIBufferUsage::Structured;
        paramsDesc.StructureByteStride = sizeof(Math::Vector4);
        paramsDesc.CPUAccessible = true;
        paramsDesc.DebugName = "M7FoliageParams";
        m_foliageParamsBuffer = m_device->CreateBuffer(paramsDesc);
        for (auto& offsetBuffer : m_foliageBatchOffsetBuffers)
        {
            RHI::RHIBufferDesc offsetDesc{};
            offsetDesc.SizeInBytes = 16u;
            offsetDesc.Usage = RHI::RHIBufferUsage::Constant;
            offsetDesc.CPUAccessible = true;
            offsetDesc.DebugName = "M7FoliageBatchOffset";
            offsetBuffer = m_device->CreateBuffer(offsetDesc);
        }
        RHI::RHIDescriptorHeapDesc heapDesc{};
        heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
        // Slots 0..11 = shared PBR maps, 12..14 = vertex-side instance buffers,
        // 15.. = per-batch material maps (5 per batch, up to 16 batches).
        heapDesc.Capacity = 15u + 5u * 16u;
        heapDesc.ShaderVisible = true;
        m_foliageSRVHeap = m_device->CreateDescriptorHeap(heapDesc);
        if (!m_foliageParamsBuffer || !m_foliageSRVHeap)
        {
            AETHER_LOG_ERROR("Renderer", "Failed to allocate instanced foliage resources");
            return false;
        }
        m_foliageSRVHeap->CreateStructuredBufferSRV(
            *m_foliageParamsBuffer, PBRMaterial::kMaterialTextureCount + 2u);
    }

    const auto setupPass = [this, &fullscreenVS](
        PassIndex index, const char* name, const char* shader,
        const char* entry, const std::vector<RHI::RHIFormat>& formats,
        uint32_t cbCount, uint32_t srvCount,
        const std::vector<RHI::RHIStaticSamplerDesc>& samplers)
    {
        FullscreenPassDesc desc;
        desc.Name = name;
        desc.ShaderFilePath = shader;
        desc.EntryPoint = entry;
        desc.ColorTargetFormats = formats;
        desc.RootConstantBufferCount = cbCount;
        desc.SRVCount = srvCount;
        desc.Samplers = samplers;
        return m_passes[static_cast<uint32_t>(index)].Initialize(
            *m_device, *m_compiler, fullscreenVS, desc);
    };

    const std::vector<RHI::RHIStaticSamplerDesc> linearSampler = {
        FullscreenPass::MakeSampler(0)
    };
    const std::vector<RHI::RHIStaticSamplerDesc> pbrSamplers = {
        FullscreenPass::MakeSampler(0),
        FullscreenPass::MakeSampler(1, true),
        FullscreenPass::MakeSampler(2),
        FullscreenPass::MakeSampler(3, false, true),
        FullscreenPass::MakeSampler(5, false, false, true)
    };
    const std::vector<RHI::RHIStaticSamplerDesc> atmoSamplers = {
        FullscreenPass::MakeSampler(0),
        FullscreenPass::MakeSampler(1, false, true)
    };

    if (!setupPass(PassIndex::SSAORaw, "SSAORaw", AETHER_SSAO_SHADER_PATH,
            "SSAORawPS", { ldrFormat }, 1, 3, linearSampler) ||
        !setupPass(PassIndex::SSAOBlur, "SSAOBlur", AETHER_SSAO_SHADER_PATH,
            "SSAOBlurPS", { ldrFormat }, 1, 3, linearSampler) ||
        !setupPass(PassIndex::DeferredLighting, "DeferredLighting",
            AETHER_DEFERRED_LIGHTING_SHADER_PATH, "DeferredLightingPS",
            { hdrFormat }, 4, 13, pbrSamplers) ||
        !setupPass(PassIndex::AtmosphereFog, "AtmosphereFog",
            AETHER_ATMOSPHERE_FOG_SHADER_PATH, "AtmosphereFogPS",
            { hdrFormat }, 2, 3, atmoSamplers) ||
        !setupPass(PassIndex::LightShafts, "LightShafts",
            AETHER_LIGHT_SHAFTS_SHADER_PATH, "LightShaftsPS",
            { hdrFormat }, 2, 2, linearSampler) ||
        !setupPass(PassIndex::BloomBright, "BloomBright",
            AETHER_BLOOM_SHADER_PATH, "BloomBrightPS",
            { hdrFormat }, 1, 1, linearSampler) ||
        !setupPass(PassIndex::BloomBlurH, "BloomBlurH",
            AETHER_BLOOM_SHADER_PATH, "BloomBlurHPS",
            { hdrFormat }, 1, 1, linearSampler) ||
        !setupPass(PassIndex::BloomBlurV, "BloomBlurV",
            AETHER_BLOOM_SHADER_PATH, "BloomBlurVPS",
            { hdrFormat }, 1, 1, linearSampler) ||
        !setupPass(PassIndex::TAAResolve, "TAAResolve",
            AETHER_TAA_SHADER_PATH, "TAAResolvePS",
            { hdrFormat }, 1, 4, linearSampler) ||
        !setupPass(PassIndex::MotionBlur, "MotionBlur",
            AETHER_MOTION_BLUR_SHADER_PATH, "MotionBlurPS",
            { hdrFormat }, 1, 2, linearSampler) ||
        !setupPass(PassIndex::DepthOfField, "DepthOfField",
            AETHER_DEPTH_OF_FIELD_SHADER_PATH, "DepthOfFieldPS",
            { hdrFormat }, 1, 2, linearSampler) ||
        !setupPass(PassIndex::PostFinal, "PostFinal",
            AETHER_POST_FINAL_SHADER_PATH, "PostFinalPS",
            { m_context->GetSwapChain()->GetFormat() }, 1, 2, linearSampler) ||
        !setupPass(PassIndex::DebugView, "M6DebugView",
            AETHER_DEBUG_VIEW_SHADER_PATH, "DebugViewPS",
            { m_context->GetSwapChain()->GetFormat() }, 3, 10,
            { FullscreenPass::MakeSampler(0), FullscreenPass::MakeSampler(1, false, true) }) ||
        !setupPass(PassIndex::Water, "WaterCopy",
            AETHER_WATER_SHADER_PATH, "WaterCopyPS",
            { RHI::RHIFormat::R16G16B16A16_FLOAT }, 1, 1, linearSampler))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to initialize Stage 7 fullscreen passes");
        return false;
    }

    m_waterRenderer = std::make_unique<WaterRenderer>();
    if (!m_waterRenderer->Initialize(*m_device, *m_compiler,
            AETHER_WATER_SHADER_PATH,
            RHI::RHIFormat::R16G16B16A16_FLOAT,
            RHI::RHIFormat::D32_FLOAT))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to initialize OW-014 water renderer");
        return false;
    }

    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        for (uint32_t i = 0; i < kPassCount; ++i)
        {
            RHI::RHIDescriptorHeapDesc heapDesc{};
            heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
            heapDesc.Capacity = kSRVHeapCapacity;
            heapDesc.ShaderVisible = true;
            m_passSRVHeaps[frame][i] = m_device->CreateDescriptorHeap(heapDesc);
            if (!m_passSRVHeaps[frame][i])
            {
                return false;
            }
        }
    }
    (void)pbrShader;
    return true;
}

bool ModernPipeline::EnsureSize(
    uint32_t width, uint32_t height, const float clearColor[4])
{
    if (!m_device || width == 0 || height == 0)
    {
        return false;
    }
    const bool sameClear = !clearColor ||
        (m_hasClearColor && std::memcmp(m_clearColor.data(), clearColor,
                                        sizeof(m_clearColor)) == 0);
    if (clearColor)
    {
        std::memcpy(m_clearColor.data(), clearColor, sizeof(m_clearColor));
        m_hasClearColor = true;
    }
    if (m_width == width && m_height == height && m_rtvHeap && sameClear)
    {
        return true;
    }
    if (m_context && m_context->IsInitialized())
    {
        m_context->WaitForGPU();
    }

    m_rtvHeap.reset();
    m_depthDSVHeap.reset();
    m_depth.reset();
    m_hdr.reset();
    m_atmosphere.reset();
    m_lightShafts.reset();
    for (auto& texture : m_gbuffer) texture.reset();
    m_ssaoRaw.reset();
    m_ssaoBlur.reset();
    m_bloomA.reset();
    m_bloomB.reset();
    for (auto& texture : m_history) texture.reset();
    m_motionBlur.reset();
    m_depthOfField.reset();
    m_rayTracingOutput.reset();
    m_water.reset();

    RHI::RHIDescriptorHeapDesc rtvDesc{};
    rtvDesc.Type = RHI::RHIDescriptorHeapType::RTV;
    rtvDesc.Capacity = 15;
    m_rtvHeap = m_device->CreateDescriptorHeap(rtvDesc);
    RHI::RHIDescriptorHeapDesc dsvDesc{};
    dsvDesc.Type = RHI::RHIDescriptorHeapType::DSV;
    dsvDesc.Capacity = 1;
    m_depthDSVHeap = m_device->CreateDescriptorHeap(dsvDesc);
    if (!m_rtvHeap || !m_depthDSVHeap)
    {
        return false;
    }

    RHI::RHITextureDesc depthDesc{};
    depthDesc.Width = width;
    depthDesc.Height = height;
    depthDesc.Format = RHI::RHIFormat::D32_FLOAT;
    depthDesc.Usage = RHI::RHITextureUsage::DepthStencil |
                      RHI::RHITextureUsage::ShaderResource;
    depthDesc.InitialState = RHI::RHIResourceState::DepthWrite;
    depthDesc.Typeless = true;
    depthDesc.DebugName = "Stage7Depth";
    m_depth = m_device->CreateTexture(depthDesc);
    if (!m_depth || !m_depthDSVHeap->CreateDepthStencilView(*m_depth, 0).Valid)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create Stage 7 depth buffer");
        return false;
    }

    // Forward geometry clears HDR directly before the graph runs; deferred
    // lighting writes it inside the graph. RenderTarget works for both paths,
    // and the graph restores this state at the end of every frame.
    RHI::RHITextureDesc hdrDesc = MakeColorDesc(
        width, height, RHI::RHIFormat::R16G16B16A16_FLOAT, "Stage7HDR");
    hdrDesc.InitialState = RHI::RHIResourceState::RenderTarget;
    if (m_hasClearColor)
    {
        hdrDesc.ClearColor = m_clearColor;
    }
    m_hdr = m_device->CreateTexture(hdrDesc);
    m_atmosphere = m_device->CreateTexture(MakeColorDesc(
        width, height, RHI::RHIFormat::R16G16B16A16_FLOAT, "Stage11Atmosphere"));
    m_lightShafts = m_device->CreateTexture(MakeColorDesc(
        width, height, RHI::RHIFormat::R16G16B16A16_FLOAT, "Stage11LightShafts"));
    m_water = m_device->CreateTexture(MakeColorDesc(
        width, height, RHI::RHIFormat::R16G16B16A16_FLOAT, "OW014Water"));
    for (uint32_t i = 0; i < 3; ++i)
    {
        RHI::RHITextureDesc desc = MakeColorDesc(
            width, height, RHI::RHIFormat::R16G16B16A16_FLOAT,
            i == 0 ? "Stage7GBufferAlbedoMetallic" :
            i == 1 ? "Stage7GBufferNormalRoughness" : "Stage7GBufferEmissiveAO");
        // Deferred geometry writes the GBuffer before the graph runs; the graph
        // restores this state at the end of every frame.
        desc.InitialState = RHI::RHIResourceState::RenderTarget;
        desc.ClearColor = { 0.0f, 0.0f, 0.0f, 1.0f };
        m_gbuffer[i] = m_device->CreateTexture(desc);
    }
    m_ssaoRaw = m_device->CreateTexture(MakeColorDesc(
        width, height, RHI::RHIFormat::R8G8B8A8_UNORM, "Stage7SSAORaw"));
    m_ssaoBlur = m_device->CreateTexture(MakeColorDesc(
        width, height, RHI::RHIFormat::R8G8B8A8_UNORM, "Stage7SSAOBlur"));
    const uint32_t bloomWidth = std::max(1u, width / 2u);
    const uint32_t bloomHeight = std::max(1u, height / 2u);
    m_bloomA = m_device->CreateTexture(MakeColorDesc(
        bloomWidth, bloomHeight, RHI::RHIFormat::R16G16B16A16_FLOAT, "Stage7BloomA"));
    m_bloomB = m_device->CreateTexture(MakeColorDesc(
        bloomWidth, bloomHeight, RHI::RHIFormat::R16G16B16A16_FLOAT, "Stage7BloomB"));
    for (uint32_t i = 0; i < 2; ++i)
    {
        m_history[i] = m_device->CreateTexture(MakeColorDesc(
            width, height, RHI::RHIFormat::R16G16B16A16_FLOAT,
            i == 0 ? "Stage7TAAHistory0" : "Stage7TAAHistory1"));
    }
    m_motionBlur = m_device->CreateTexture(MakeColorDesc(
        width, height, RHI::RHIFormat::R16G16B16A16_FLOAT, "Stage11MotionBlur"));
    m_depthOfField = m_device->CreateTexture(MakeColorDesc(
        width, height, RHI::RHIFormat::R16G16B16A16_FLOAT, "Stage11DepthOfField"));
    RHI::RHITextureDesc rtOutputDesc{};
    rtOutputDesc.Width = width;
    rtOutputDesc.Height = height;
    rtOutputDesc.Format = RHI::RHIFormat::R16G16B16A16_FLOAT;
    rtOutputDesc.Usage = RHI::RHITextureUsage::UnorderedAccess |
                         RHI::RHITextureUsage::ShaderResource;
    rtOutputDesc.InitialState = RHI::RHIResourceState::UnorderedAccess;
    rtOutputDesc.DebugName = "Stage11RayTracingOutput";
    m_rayTracingOutput = m_device->CreateTexture(rtOutputDesc);

    const bool allValid = m_hdr && m_atmosphere && m_lightShafts &&
        m_rayTracingOutput &&
        m_ssaoRaw && m_ssaoBlur &&
        m_bloomA && m_bloomB && m_history[0] && m_history[1] &&
        m_motionBlur && m_depthOfField &&
        m_gbuffer[0] && m_gbuffer[1] && m_gbuffer[2] &&
        m_rtvHeap->CreateRenderTargetView(*m_gbuffer[0], 0).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_gbuffer[1], 1).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_gbuffer[2], 2).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_hdr, 3).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_ssaoRaw, 4).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_ssaoBlur, 5).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_bloomA, 6).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_bloomB, 7).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_history[0], 8).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_history[1], 9).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_atmosphere, 10).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_motionBlur, 11).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_depthOfField, 12).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_lightShafts, 13).Valid &&
        m_rtvHeap->CreateRenderTargetView(*m_water, 14).Valid;
    if (!allValid)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create Stage 7 render targets (",
            width, "x", height, ")");
        EnsureSize(0, 0);
        return false;
    }
    m_width = width;
    m_height = height;
    m_historyIndex = 0;
    m_prevViewProjection = Math::Matrix4x4::Identity();
    return true;
}

void ModernPipeline::SetConfig(const Stage7Config& config)
{
    if (m_context && m_context->IsInitialized())
    {
        m_context->WaitForGPU();
    }
    m_config = config;
    if (!IsActive())
    {
        m_frameIndex = 0;
        m_historyIndex = 0;
    }
}

bool ModernPipeline::SubmitInstancedFoliage(
    const std::vector<InstanceBufferData>& instances,
    const std::vector<Math::Vector4>& windData,
    const std::vector<FoliageBatchDesc>& batches,
    float timeSeconds)
{
    m_foliageBatches.clear();
    m_foliageInstanceCount = 0;
    m_foliageTimeSeconds = timeSeconds;
    if (!m_foliagePipeline || !m_foliageSRVHeap) return false;
    if (instances.empty() || windData.size() < instances.size()) return true;

    const uint32_t count = static_cast<uint32_t>(instances.size());
    if (count > m_foliageCapacity)
    {
        RHI::RHIBufferDesc instanceDesc{};
        instanceDesc.SizeInBytes = static_cast<uint64_t>(count) * sizeof(InstanceBufferData);
        instanceDesc.Usage = RHI::RHIBufferUsage::Structured;
        instanceDesc.StructureByteStride = sizeof(InstanceBufferData);
        instanceDesc.CPUAccessible = true;
        instanceDesc.DebugName = "M7FoliageInstances";
        m_foliageInstanceBuffer = m_device->CreateBuffer(instanceDesc);

        RHI::RHIBufferDesc windDesc{};
        windDesc.SizeInBytes = static_cast<uint64_t>(count) * sizeof(Math::Vector4);
        windDesc.Usage = RHI::RHIBufferUsage::Structured;
        windDesc.StructureByteStride = sizeof(Math::Vector4);
        windDesc.CPUAccessible = true;
        windDesc.DebugName = "M7FoliageWind";
        m_foliageWindBuffer = m_device->CreateBuffer(windDesc);
        if (!m_foliageInstanceBuffer || !m_foliageWindBuffer)
        {
            m_foliageInstanceBuffer.reset();
            m_foliageWindBuffer.reset();
            m_foliageCapacity = 0;
            return false;
        }
        m_foliageCapacity = count;
    }
    void* instanceMapped = m_foliageInstanceBuffer->Map();
    void* windMapped = m_foliageWindBuffer->Map();
    if (!instanceMapped || !windMapped)
    {
        m_foliageInstanceBuffer->Unmap();
        m_foliageWindBuffer->Unmap();
        return false;
    }
    std::memcpy(instanceMapped, instances.data(),
        count * sizeof(InstanceBufferData));
    std::memcpy(windMapped, windData.data(), count * sizeof(Math::Vector4));
    m_foliageInstanceBuffer->Unmap();
    m_foliageWindBuffer->Unmap();

    m_foliageSRVHeap->CreateStructuredBufferSRV(
        *m_foliageInstanceBuffer, PBRMaterial::kMaterialTextureCount);
    m_foliageSRVHeap->CreateStructuredBufferSRV(
        *m_foliageWindBuffer, PBRMaterial::kMaterialTextureCount + 1u);
    for (const FoliageBatchDesc& batch : batches)
    {
        if (m_foliageBatches.size() >= 16u) break;
        if (batch.Geometry && batch.Geometry->IsInitialized() &&
            batch.Material && batch.Material->IsInitialized() &&
            batch.InstanceCount > 0u)
        {
            const uint32_t slot = static_cast<uint32_t>(m_foliageBatches.size());
            auto& offsetBuffer = m_foliageBatchOffsetBuffers[slot];
            if (offsetBuffer)
            {
                if (void* mapped = offsetBuffer->Map())
                {
                    std::memcpy(mapped, &batch.InstanceOffset, sizeof(uint32_t));
                    offsetBuffer->Unmap();
                }
            }
            m_foliageBatches.push_back(batch);
        }
    }
    m_foliageInstanceCount = count;
    return true;
}

void ModernPipeline::DrawInstancedFoliage(RHI::RHICommandList& commandList,
    uint32_t frameIndex, const Camera& jitteredCamera)
{
    if (m_foliageBatches.empty() || !m_foliagePipeline || !m_foliageSRVHeap ||
        !m_foliageParamsBuffer || !m_renderer)
    {
        return;
    }
    Renderer& r = *m_renderer;
    if (frameIndex >= r.m_frameConstantBuffers.size()) return;

    const Math::Vector4 params[2] = {
        { m_foliageTimeSeconds, 0.28f, 1.7f, 1.0f },
        { 0.89f, 0.0f, 0.45f, 0.0f }
    };
    void* mapped = m_foliageParamsBuffer->Map();
    if (!mapped) return;
    std::memcpy(mapped, params, sizeof(params));
    m_foliageParamsBuffer->Unmap();

    commandList.SetRootSignature(*m_foliageRootSignature);
    commandList.SetPipelineState(*m_foliagePipeline);
    commandList.SetGraphicsRootConstantBuffer(
        BasicMaterial::kFrameConstantsParameter, *r.m_frameConstantBuffers[frameIndex]);
    // ObjectConstants (b1) is declared by PBR.hlsl; bind a valid buffer so
    // D3D12 GPU-Based Validation sees every root argument initialized.
    commandList.SetGraphicsRootConstantBuffer(
        BasicMaterial::kObjectConstantsParameter,
        *r.m_objectConstantBuffers[frameIndex * Renderer::kMaxRenderItems]);
    commandList.SetDescriptorHeap(*m_foliageSRVHeap);

    const RHI::RHITexture& normalTexture = r.m_defaultNormalTexture->GetTexture();
    const RHI::RHITexture& flatWhite = r.m_whiteTexture->GetTexture();
    CreateSRV(*m_foliageSRVHeap, 0, normalTexture);
    CreateSRV(*m_foliageSRVHeap, 1, r.m_fallbackEnvironment.GetTexture());
    CreateSRV(*m_foliageSRVHeap, 2, r.m_fallbackEnvironment.GetTexture());
    CreateSRV(*m_foliageSRVHeap, 3, r.m_brdfLUT.GetTexture());
    CreateSRV(*m_foliageSRVHeap, 4, flatWhite);
    CreateSRV(*m_foliageSRVHeap, 5, *r.m_fallbackCascadeTexture);
    CreateSRV(*m_foliageSRVHeap, 6, *r.m_fallbackPointShadowTexture);
    CreateSRV(*m_foliageSRVHeap, 7, flatWhite);
    CreateSRV(*m_foliageSRVHeap, 8, flatWhite);
    CreateSRV(*m_foliageSRVHeap, 9, flatWhite);
    CreateSRV(*m_foliageSRVHeap, 10, flatWhite);
    CreateSRV(*m_foliageSRVHeap, 11, flatWhite);
    // Four root CBVs (b0..b3) precede the 12 pixel SRV tables (root 4..15)
    // and three vertex SRV tables (root 16..18 for t12..t14).
    constexpr uint32_t kFoliageTableShift =
        PBRMaterial::kMaterialConstantsParameter + 2u - 3u;
    for (uint32_t param = PBRMaterial::kNormalTextureParameter;
         param <= PBRMaterial::kEmissiveTextureParameter; ++param)
    {
        commandList.SetGraphicsRootDescriptorTable(
            param + kFoliageTableShift, *m_foliageSRVHeap,
            param - PBRMaterial::kNormalTextureParameter);
    }
    for (uint32_t v = 0; v < 3u; ++v)
    {
        commandList.SetGraphicsRootDescriptorTable(
            PBRMaterial::kMaterialTextureCount + kFoliageTableShift + v,
            *m_foliageSRVHeap, PBRMaterial::kMaterialTextureCount + v);
    }

    for (uint32_t b = 0; b < static_cast<uint32_t>(m_foliageBatches.size()); ++b)
    {
        const FoliageBatchDesc& batch = m_foliageBatches[b];
        const PBRMaterial& mat = *batch.Material;
        const RHI::RHITexture* itemTextures[5] = {
            (mat.HasNormalMap() && mat.GetNormalTexture())
                ? &mat.GetNormalTexture()->GetTexture() : &normalTexture,
            (mat.HasBaseColorMap() && mat.GetBaseColorTexture())
                ? &mat.GetBaseColorTexture()->GetTexture() : &flatWhite,
            (mat.HasMetallicRoughnessMap() && mat.GetMetallicRoughnessTexture())
                ? &mat.GetMetallicRoughnessTexture()->GetTexture() : &flatWhite,
            (mat.HasOcclusionMap() && mat.GetOcclusionTexture())
                ? &mat.GetOcclusionTexture()->GetTexture() : &flatWhite,
            (mat.HasEmissiveMap() && mat.GetEmissiveTexture())
                ? &mat.GetEmissiveTexture()->GetTexture() : &flatWhite
        };
        const uint32_t slot = 15u + b * 5u;
        for (uint32_t t = 0; t < 5u; ++t)
        {
            CreateSRV(*m_foliageSRVHeap, slot + t, *itemTextures[t]);
        }
        // itemTextures[0] = t0 normal; [1..4] = t8 BaseColor, t9 MR, t10 AO, t11 Emissive.
        commandList.SetGraphicsRootDescriptorTable(
            PBRMaterial::kNormalTextureParameter + kFoliageTableShift,
            *m_foliageSRVHeap, slot);
        for (uint32_t t = 0; t < 4u; ++t)
        {
            commandList.SetGraphicsRootDescriptorTable(
                PBRMaterial::kBaseColorTextureParameter + t + kFoliageTableShift,
                *m_foliageSRVHeap, slot + 1u + t);
        }
        commandList.SetGraphicsRootConstantBuffer(
            PBRMaterial::kMaterialConstantsParameter,
            batch.Material->GetMaterialConstantsBuffer());
        commandList.SetGraphicsRootConstantBuffer(
            PBRMaterial::kMaterialConstantsParameter + 1u,
            *m_foliageBatchOffsetBuffers[b]);
        commandList.SetVertexBuffer(0, batch.Geometry->GetVertexBuffer());
        commandList.SetIndexBuffer(
            batch.Geometry->GetIndexBuffer(), 0, RHI::RHIFormat::R32_UINT);
        commandList.DrawIndexed(batch.Geometry->GetIndexCount(),
            batch.InstanceCount, 0, 0, batch.InstanceOffset);
    }
    (void)jitteredCamera;
}

bool ModernPipeline::SubmitWaterMesh(const WaterSurfaceMesh& mesh)
{
    if (!m_waterRenderer || !m_waterRenderer->IsInitialized()) return false;
    return m_waterRenderer->Upload(mesh);
}

void ModernPipeline::Shutdown()
{
    m_graph.Clear();
    m_defaultPBRConstants.reset();
    for (auto& pass : m_passes) pass.Shutdown();
    m_postConstants.clear();
    m_debugViewConstants.clear();
    m_atmosphereConstants.clear();
    for (auto& frameHeaps : m_passSRVHeaps)
    {
        for (auto& heap : frameHeaps) heap.reset();
    }
    m_rtvHeap.reset();
    m_depthDSVHeap.reset();
    m_depth.reset();
    m_hdr.reset();
    m_atmosphere.reset();
    m_lightShafts.reset();
    for (auto& texture : m_gbuffer) texture.reset();
    m_ssaoRaw.reset();
    m_ssaoBlur.reset();
    m_bloomA.reset();
    m_bloomB.reset();
    for (auto& texture : m_history) texture.reset();
    m_motionBlur.reset();
    m_depthOfField.reset();
    m_rayTracingOutput.reset();
    m_water.reset();
    if (m_waterRenderer) m_waterRenderer->Shutdown();
    m_waterRenderer.reset();
    m_foliageBatches.clear();
    m_foliageInstanceCount = 0;
    m_foliageCapacity = 0;
    m_foliageInstanceBuffer.reset();
    m_foliageWindBuffer.reset();
    m_foliageParamsBuffer.reset();
    m_foliageSRVHeap.reset();
    m_foliagePipeline.reset();
    m_foliageRootSignature.reset();
    m_rtScene.reset();
    m_rtPipeline.reset();
    m_rtLibraryBytecode.clear();
    m_rtConstants.clear();
    m_rtMaterials.clear();
    m_rtSceneSignature.clear();
    m_rtStructureSignature.clear();
    m_rtLastInstances.clear();
    m_rtCacheStats = RayTracingCacheStats{};
    m_rtTlasDirty = false;
    m_rayTracing.reset();
    if (m_gpuCulling)
    {
        m_gpuCulling->Shutdown();
        m_gpuCulling.reset();
    }
    m_lastVisibleIndices.clear();
    m_hdrPBRPipelines.clear();
    m_hdrBasicPipelines.clear();
    m_hdrSkyboxPipeline.reset();
    m_gbufferPipeline.reset();
    m_gbufferRootSignature.reset();
    m_gbufferVS.clear();
    m_gbufferPS.clear();
    m_width = 0;
    m_height = 0;
    m_frameIndex = 0;
    m_historyIndex = 0;
    m_prevViewProjection = Math::Matrix4x4::Identity();
    m_previousBloomIntensity = 0.0f;
    m_currentJitter = { 0.0f, 0.0f };
    m_lastSunDirection = { 0.0f, 1.0f, 0.0f };
    m_device = nullptr;
    m_context = nullptr;
    m_compiler = nullptr;
    m_renderer = nullptr;
    m_initialized = false;
}

void ModernPipeline::UpdateJitter(uint32_t width, uint32_t height)
{
    if (m_config.TAAEnabled)
    {
        // Halton(2,3) centered in [-0.5, 0.5] pixel, expressed in NDC.
        const float jx = (Halton((m_frameIndex % 16u) + 1u, 2u) - 0.5f) * 2.0f /
                         static_cast<float>(std::max(1u, width));
        const float jy = (Halton((m_frameIndex % 16u) + 1u, 3u) - 0.5f) * 2.0f /
                         static_cast<float>(std::max(1u, height));
        m_currentJitter = { jx, jy };
    }
    else
    {
        m_currentJitter = { 0.0f, 0.0f };
    }
}

void ModernPipeline::WritePostConstants(
    uint32_t frameIndex, const Camera& jitteredCamera, const float clearColor[4])
{
    if (frameIndex >= m_postConstants.size())
    {
        return;
    }
    const float width = static_cast<float>(std::max(1u, m_width));
    const float height = static_cast<float>(std::max(1u, m_height));
    const bool bloom = m_config.BloomEnabled;
    const bool ssao = m_config.SSAOEnabled && m_config.DeferredEnabled;
    const bool taa = m_config.TAAEnabled;

    PostConstants constants{};
    constants.InvViewProjection = jitteredCamera.GetViewProjectionMatrix().Invert();
    constants.PrevViewProjection = m_prevViewProjection;
    constants.ViewProjection = jitteredCamera.GetViewProjectionMatrix();
    constants.View = jitteredCamera.GetViewMatrix();
    constants.CameraPosition = Math::Vector4(jitteredCamera.Position, 1.0f);
    constants.Params0 = { width, height, 1.0f / width, 1.0f / height };
    constants.Params1 = {
        m_config.Exposure * std::pow(2.0f, m_config.ExposureCompensation),
        bloom ? m_config.BloomIntensity : 0.0f,
        m_config.BloomThreshold,
        m_config.BloomScale
    };
    constants.Params2 = {
        m_config.ToneMappingEnabled ? static_cast<float>(m_config.ToneMappingMode + 1u) : 0.0f,
        m_config.ColorGradingEnabled ? 1.0f : 0.0f,
        m_config.Contrast,
        m_config.Saturation
    };
    constants.Params3 = {
        m_config.Temperature, m_config.Tint, m_config.Vignette, m_config.Gamma
    };
    constants.Params4 = {
        taa ? 1.0f : 0.0f, m_currentJitter.X, m_currentJitter.Y, m_config.TAABlend
    };
    constants.Params5 = {
        ssao ? 1.0f : 0.0f, m_config.SSAORadius, m_config.SSAOStrength, m_config.SSAOBias
    };
    constants.Params6 = {
        static_cast<float>(m_frameIndex),
        m_config.HighlightWarmth,
        m_config.ShadowCoolness,
        m_config.FilmicContrast
    };
    constants.Params7 = {
        clearColor[0], clearColor[1], clearColor[2], clearColor[3]
    };
    constants.Params8 = {
        m_config.MotionBlurEnabled ? 1.0f : 0.0f,
        m_config.MotionBlurStrength,
        m_config.MotionBlurMaxVelocity,
        m_config.DOFStrength
    };
    constants.Params9 = {
        m_config.DepthOfFieldEnabled ? 1.0f : 0.0f,
        m_config.DOFFocusDistance,
        m_config.DOFFocusRange,
        m_config.DOFMaxBlurRadius
    };
    constants.Params10 = {
        m_config.SunShaftsEnabled ? 1.0f : 0.0f,
        m_config.SunShaftsStrength,
        m_config.SunShaftsDensity,
        m_config.SunShaftsDecay
    };
    float sunU = 0.5f;
    float sunV = 0.5f;
    float sunVisibility = 0.0f;
    if (m_config.SunShaftsEnabled)
    {
        const Math::Vector4 sunClip = Math::Vector4(
            m_lastSunDirection.X * 10000.0f,
            m_lastSunDirection.Y * 10000.0f,
            m_lastSunDirection.Z * 10000.0f, 1.0f) *
            jitteredCamera.GetViewProjectionMatrix();
        if (sunClip.W > 1e-4f)
        {
            const float ndcX = sunClip.X / sunClip.W;
            const float ndcY = sunClip.Y / sunClip.W;
            sunU = ndcX * 0.5f + 0.5f;
            sunV = 0.5f - ndcY * 0.5f;
            const float facing = jitteredCamera.GetForwardVector().Dot(m_lastSunDirection);
            sunVisibility = std::clamp((facing + 0.05f) / 0.25f, 0.0f, 1.0f);
            const float offScreen = std::max({
                0.0f, 0.5f - sunU, sunU - 0.5f, 0.5f - sunV, sunV - 0.5f });
            sunVisibility *= std::clamp(1.0f - (offScreen - 0.5f) / 0.75f, 0.0f, 1.0f);
        }
    }
    constants.Params11 = { sunU, sunV, sunVisibility, m_config.AmbientFillStrength };
    constants.Params12 = {
        m_config.BloomFallbackWhiteVeilEnabled ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f
    };

    void* mapped = m_postConstants[frameIndex]->Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        m_postConstants[frameIndex]->Unmap();
    }
    m_previousBloomIntensity = bloom ? m_config.BloomIntensity : 0.0f;
}

void ModernPipeline::WriteDebugViewConstants(
    uint32_t frameIndex, const Camera& camera)
{
    if (frameIndex >= m_debugViewConstants.size())
    {
        return;
    }
    const bool atmosphere =
        m_config.AtmosphereEnabled || m_config.VolumetricFogEnabled;
    const bool ssao = m_config.SSAOEnabled && m_config.DeferredEnabled;
    const bool shadow = m_renderer->m_cascadeShadowsEnabled &&
                        m_renderer->m_cascadeShadowMap.IsInitialized();
    DebugViewConstants constants{};
    constants.Params0 = { static_cast<float>(m_config.DebugViewMode),
                          camera.NearZ, camera.FarZ, 0.0f };
    constants.Params1 = { atmosphere ? 1.0f : 0.0f,
                          ssao ? 1.0f : 0.0f,
                          shadow ? 1.0f : 0.0f, 0.0f };
    void* mapped = m_debugViewConstants[frameIndex]->Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        m_debugViewConstants[frameIndex]->Unmap();
    }
}

void ModernPipeline::WriteAtmosphereConstants(
    uint32_t frameIndex, const Math::Vector4& lightDirection,
    const Math::Vector4& lightColor)
{
    if (frameIndex >= m_atmosphereConstants.size())
    {
        return;
    }
    Math::Vector3 sunDir(-lightDirection.X, -lightDirection.Y, -lightDirection.Z);
    if (sunDir.LengthSquared() > 1e-8f)
    {
        sunDir.Normalize();
    }
    else
    {
        sunDir = { 0.0f, 1.0f, 0.0f };
    }
    m_lastSunDirection = sunDir;
    const float maxChannel = std::max({ lightColor.X, lightColor.Y,
                                        lightColor.Z, 1e-4f });
    const Math::Vector3 sunColor = {
        lightColor.X / maxChannel,
        lightColor.Y / maxChannel,
        lightColor.Z / maxChannel
    };
    AtmosphereConstants constants{};
    constants.FogParams0 = {
        m_config.FogDensity, m_config.FogHeightFalloff,
        m_config.FogBaseHeight, m_config.FogAnisotropy
    };
    constants.FogParams1 = {
        m_config.RayleighScale, m_config.MieScale, m_config.FogMaxDistance,
        m_config.AtmosphereEnabled ? 1.0f : 0.0f
    };
    constants.FogParams2 = {
        m_config.VolumetricFogEnabled ? 1.0f : 0.0f,
        static_cast<float>(m_config.FogStepCount),
        m_config.AerialPerspective,
        m_config.SkyIntensity
    };
    constants.SunColorIntensity = {
        sunColor.X, sunColor.Y, sunColor.Z,
        std::clamp(maxChannel, 0.5f, 6.0f)
    };
    constants.SunDirection = { sunDir.X, sunDir.Y, sunDir.Z, 0.0f };

    // Cascade shadow data for CSM-occluded volumetric light shafts. Written
    // after DrawGeometry so m_cascadeFrame holds this frame's light frusta.
    const Renderer& r = *m_renderer;
    const CascadeShadowFrameData& cascadeFrame = r.m_cascadeFrame;
    const CascadeShadowMapConfig& cascadeConfig = r.m_cascadeShadowMap.GetConfig();
    const uint32_t cascadeCount =
        r.m_cascadeShadowsEnabled && r.m_cascadeShadowMap.IsInitialized()
            ? cascadeFrame.Count : 0u;
    for (uint32_t c = 0; c < kMaxCascadeCount; ++c)
    {
        constants.CascadeViewProjections[c] = cascadeFrame.ViewProjections[c];
        constants.CascadeTexelInfo[c] = {
            cascadeFrame.WorldPerTexel[c], cascadeFrame.DepthRanges[c],
            cascadeConfig.Resolution > 0u
                ? 1.0f / static_cast<float>(cascadeConfig.Resolution) : 0.001f,
            0.0f
        };
    }
    constants.CascadeSplits = cascadeFrame.Splits;
    constants.ShaftParams = {
        m_config.VolumetricShaftsEnabled ? 1.0f : 0.0f,
        m_config.VolumetricShaftsShadowStrength,
        m_config.VolumetricShaftsBoost,
        static_cast<float>(cascadeCount)
    };
    constants.FogParams3 = {
        m_config.FogStart, m_config.FogInScatterScale, 0.0f, 0.0f
    };
    constants.FogColor = m_config.FogColor;

    void* mapped = m_atmosphereConstants[frameIndex]->Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        m_atmosphereConstants[frameIndex]->Unmap();
    }
}

bool ModernPipeline::UpdateRayTracingScene(const std::vector<RenderItem>& items)
{
    if (!m_rayTracing || !m_context || !m_context->GetQueue() ||
        m_rtMaterials.size() < RHI::RHIContext::kFramesInFlight)
    {
        return false;
    }

    struct InstanceMaterial
    {
        Math::Vector4 BaseColor;
        float Metallic = 0.0f;
        float Roughness = 0.5f;
    };

    std::vector<InstanceMaterial> materials;
    std::string structureSignature;
    RHI::RHIRayTracingSceneDesc sceneDesc;
    materials.reserve(items.size());
    sceneDesc.Geometries.reserve(items.size());
    sceneDesc.Instances.reserve(items.size());

    for (const auto& item : items)
    {
        if (!item.Mesh || !item.Mesh->IsInitialized())
        {
            continue;
        }
        InstanceMaterial material{ item.BaseColor, 0.0f, 0.5f };
        if (item.PBR)
        {
            const auto& params = item.PBR->GetParameters();
            material.BaseColor = Math::Vector4{
                params.BaseColor.X * item.BaseColor.X,
                params.BaseColor.Y * item.BaseColor.Y,
                params.BaseColor.Z * item.BaseColor.Z,
                params.BaseColor.W * item.BaseColor.W };
            material.Metallic = params.Metallic;
            material.Roughness = params.Roughness;
        }

        // OW-007: structure signature deliberately excludes transforms so
        // moving an instance updates only the TLAS, never the BLAS set.
        structureSignature.append(reinterpret_cast<const char*>(&item.Mesh), sizeof(item.Mesh));
        structureSignature.append(reinterpret_cast<const char*>(&material.BaseColor.X), 4u * sizeof(float));
        structureSignature.append(reinterpret_cast<const char*>(&material.Metallic), sizeof(float));
        structureSignature.append(reinterpret_cast<const char*>(&material.Roughness), sizeof(float));

        RHI::RHIRayTracingGeometryDesc geometry{};
        geometry.VertexBuffer = &item.Mesh->GetVertexBuffer();
        geometry.IndexBuffer = &item.Mesh->GetIndexBuffer();
        geometry.VertexCount = item.Mesh->GetVertexCount();
        geometry.IndexCount = item.Mesh->GetIndexCount();
        geometry.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
        geometry.VertexFormat = RHI::RHIFormat::R32G32B32_FLOAT;
        geometry.IndexFormat = RHI::RHIFormat::R32_UINT;
        geometry.MaterialIndex = static_cast<uint32_t>(materials.size());
        sceneDesc.Geometries.push_back(geometry);

        RHI::RHIRayTracingInstanceDesc instance{};
        std::memcpy(instance.Transform, item.Model.Data(), sizeof(instance.Transform));
        instance.GeometryIndex = geometry.MaterialIndex;
        instance.InstanceId = geometry.MaterialIndex;
        sceneDesc.Instances.push_back(instance);
        materials.push_back(material);
    }

    if (sceneDesc.Instances.empty())
    {
        m_rtScene.reset();
        m_rtSceneSignature.clear();
        m_rtStructureSignature.clear();
        m_rtLastInstances.clear();
        m_rtTlasDirty = false;
        return false;
    }

    if (m_rtScene && m_rtStructureSignature == structureSignature)
    {
        bool transformChanged = m_rtLastInstances.size() != sceneDesc.Instances.size();
        for (std::size_t i = 0; !transformChanged && i < sceneDesc.Instances.size(); ++i)
        {
            if (std::memcmp(m_rtLastInstances[i].Transform,
                    sceneDesc.Instances[i].Transform,
                    sizeof(float) * 16u) != 0)
            {
                transformChanged = true;
            }
        }
        if (transformChanged && m_rtScene->UpdateInstances(sceneDesc.Instances))
        {
            m_rtLastInstances = sceneDesc.Instances;
            m_rtTlasDirty = true;
            ++m_rtCacheStats.TlasUpdateCount;
        }
        const auto sceneStats = m_rtScene->GetStats();
        m_rtCacheStats.BlasBuildCount = sceneStats.BlasBuildCount;
        m_rtCacheStats.BlasReuseCount = sceneStats.BlasReuseCount;
        return true;
    }

    auto scene = m_rayTracing->CreateScene(sceneDesc, *m_context->GetQueue());
    if (!scene)
    {
        AETHER_LOG_WARNING("Renderer", "RayTracing: failed to build acceleration structures");
        return false;
    }
    const auto sceneStats = scene->GetStats();
    m_rtCacheStats.CreateSceneCount += 1u;
    m_rtCacheStats.BlasBuildCount = sceneStats.BlasBuildCount;
    m_rtCacheStats.BlasReuseCount = sceneStats.BlasReuseCount;
    m_rtScene = std::move(scene);
    m_rtSceneSignature.clear();
    m_rtStructureSignature = std::move(structureSignature);
    m_rtLastInstances = sceneDesc.Instances;
    m_rtTlasDirty = false;

    // Upload one 32-byte RTMaterial per instance (matches StructuredBuffer stride).
    for (auto& buffer : m_rtMaterials)
    {
        void* mapped = buffer->Map();
        if (!mapped)
        {
            return false;
        }
        std::memset(mapped, 0, buffer->GetSizeInBytes());
        float* dst = static_cast<float*>(mapped);
        for (uint32_t i = 0; i < materials.size(); ++i)
        {
            const auto& mat = materials[i];
            dst[i * 8u + 0u] = mat.BaseColor.X;
            dst[i * 8u + 1u] = mat.BaseColor.Y;
            dst[i * 8u + 2u] = mat.BaseColor.Z;
            dst[i * 8u + 3u] = mat.BaseColor.W;
            dst[i * 8u + 4u] = mat.Metallic;
            dst[i * 8u + 5u] = mat.Roughness;
        }
        buffer->Unmap();
    }
    return true;
}

void ModernPipeline::WriteRayTracingConstants(
    uint32_t frameIndex, const Camera& camera,
    const Math::Vector4& lightDirection,
    const Math::Vector4& lightColor,
    const Math::Vector4& ambientLight)
{
    if (frameIndex >= m_rtConstants.size() || m_width == 0 || m_height == 0)
    {
        return;
    }
    RayTracingConstants constants{};
    constants.ViewProjection = camera.GetViewProjectionMatrix();
    constants.InvViewProjection = constants.ViewProjection.Invert();
    constants.CameraPosition = Math::Vector4(camera.Position, 1.0f);
    constants.LightDirection = lightDirection;
    constants.LightColorIntensity = lightColor;
    constants.AmbientLight = ambientLight;
    constants.RTParams = {
        m_config.RayTracedReflection ? 1.0f : 0.0f,
        m_config.RayTracedReflectionStrength,
        m_config.RayTracedShadows ? 1.0f : 0.0f,
        m_config.RayTracedShadowStrength
    };
    constants.ScreenSize = {
        static_cast<float>(m_width), static_cast<float>(m_height),
        1.0f / static_cast<float>(m_width), 1.0f / static_cast<float>(m_height)
    };
    constants.GIParams = {
        m_config.GlobalIlluminationEnabled ? 1.0f : 0.0f,
        m_config.GIStrength,
        static_cast<float>(std::clamp<uint32_t>(m_config.GIRayCount, 1u, 4u)),
        m_config.GIMaxDistance
    };
    constants.FrameParams = { static_cast<float>(frameIndex & 0xFFFFu), 0.0f, 0.0f, 0.0f };
    void* mapped = m_rtConstants[frameIndex]->Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        m_rtConstants[frameIndex]->Unmap();
    }
}

void ModernPipeline::BindAtmosphereFogSRVs(
    uint32_t frameIndex, const RHI::RHITexture& source)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::AtmosphereFog);
    CreateSRV(heap, 0, const_cast<RHI::RHITexture&>(source));
    CreateSRV(heap, 1, *m_depth);
    Renderer& r = *m_renderer;
    const bool cascadeActive =
        r.m_cascadeShadowsEnabled && r.m_cascadeShadowMap.IsInitialized();
    CreateSRV(heap, 2, cascadeActive
        ? r.m_cascadeShadowMap.GetTexture()
        : *r.m_fallbackCascadeTexture);
}

void ModernPipeline::BindDeferredLightingSRVs(uint32_t frameIndex, bool ssaoActive)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::DeferredLighting);
    Renderer& r = *m_renderer;
    const bool iblActive = r.m_iblIntensity > 0.001f &&
                           r.m_environmentMap && r.m_iblMap.HasGenerated();
    const bool shadowActive = r.m_shadowsEnabled && r.m_shadowMap.IsInitialized();
    const bool cascadeActive =
        r.m_cascadeShadowsEnabled && r.m_cascadeShadowMap.IsInitialized();
    const bool pointShadowActive =
        r.m_pointLightShadowsEnabled && r.m_pointLightShadowMap.IsInitialized() &&
        r.m_pointShadowFrame.Count > 0u;
    const bool contactActive =
        r.m_contactShadowsEnabled && r.m_contactShadow.HasDepthBuffer();

    CreateSRV(heap, 0, r.m_whiteTexture->GetTexture());
    CreateSRV(heap, 1, iblActive ? r.m_iblMap.GetIrradianceTexture()
                                 : r.m_fallbackEnvironment.GetTexture());
    CreateSRV(heap, 2, iblActive ? r.m_iblMap.GetPrefilteredTexture()
                                 : r.m_fallbackEnvironment.GetTexture());
    CreateSRV(heap, 3, r.m_brdfLUT.GetTexture());
    CreateSRV(heap, 4, shadowActive ? r.m_shadowMap.GetTexture()
                                    : r.m_whiteTexture->GetTexture());
    CreateSRV(heap, 5, cascadeActive ? r.m_cascadeShadowMap.GetTexture()
                                     : *r.m_fallbackCascadeTexture);
    CreateSRV(heap, 6, pointShadowActive ? r.m_pointLightShadowMap.GetTexture()
                                         : *r.m_fallbackPointShadowTexture);
    CreateSRV(heap, 7, contactActive ? r.m_contactShadow.GetTexture()
                                     : r.m_whiteTexture->GetTexture());
    CreateSRV(heap, 8, *m_gbuffer[0]);
    CreateSRV(heap, 9, *m_gbuffer[1]);
    CreateSRV(heap, 10, *m_gbuffer[2]);
    CreateSRV(heap, 11, *m_depth);
    CreateSRV(heap, 12, ssaoActive ? *m_ssaoBlur : r.m_whiteTexture->GetTexture());
}

void ModernPipeline::BindSSAORawSRVs(uint32_t frameIndex)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::SSAORaw);
    CreateSRV(heap, 0, *m_gbuffer[1]);
    CreateSRV(heap, 1, *m_depth);
    CreateSRV(heap, 2, m_renderer->m_whiteTexture->GetTexture());
}

void ModernPipeline::BindSSAOBlurSRVs(uint32_t frameIndex)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::SSAOBlur);
    // SSAO.hlsl declares g_Depth at t1 and g_SSAOInput at t2; binding
    // m_ssaoRaw to t0 left the blur pass sampling the white fallback instead.
    CreateSRV(heap, 0, *m_gbuffer[1]);
    CreateSRV(heap, 1, *m_depth);
    CreateSRV(heap, 2, *m_ssaoRaw);
}

void ModernPipeline::BindLightShaftsSRVs(
    uint32_t frameIndex, const RHI::RHITexture& source)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::LightShafts);
    CreateSRV(heap, 0, source);
    CreateSRV(heap, 1, *m_depth);
}

void ModernPipeline::BindBloomSRVs(
    uint32_t frameIndex, const RHI::RHITexture& source)
{
    auto& bright = GetPassSRVHeap(frameIndex, PassIndex::BloomBright);
    auto& blurH = GetPassSRVHeap(frameIndex, PassIndex::BloomBlurH);
    auto& blurV = GetPassSRVHeap(frameIndex, PassIndex::BloomBlurV);
    CreateSRV(bright, 0, source);
    CreateSRV(blurH, 0, *m_bloomA);
    CreateSRV(blurV, 0, *m_bloomB);
}

void ModernPipeline::BindTAASRVs(
    uint32_t frameIndex, uint32_t prevHistoryIndex,
    const RHI::RHITexture& source)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::TAAResolve);
    CreateSRV(heap, 0, source);
    CreateSRV(heap, 1, m_config.BloomEnabled
        ? *m_bloomA : m_renderer->m_whiteTexture->GetTexture());
    CreateSRV(heap, 2, *m_history[prevHistoryIndex]);
    CreateSRV(heap, 3, *m_depth);
}

void ModernPipeline::BindMotionBlurSRVs(
    uint32_t frameIndex, const RHI::RHITexture& source)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::MotionBlur);
    CreateSRV(heap, 0, source);
    CreateSRV(heap, 1, *m_depth);
}

void ModernPipeline::BindDOFSRVs(
    uint32_t frameIndex, const RHI::RHITexture& source)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::DepthOfField);
    CreateSRV(heap, 0, source);
    CreateSRV(heap, 1, *m_depth);
}

void ModernPipeline::BindFinalSRVs(
    uint32_t frameIndex, const RHI::RHITexture& source,
    const RHI::RHITexture& bloom, float bloomIntensity)
{
    (void)bloomIntensity;
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::PostFinal);
    CreateSRV(heap, 0, source);
    CreateSRV(heap, 1, bloom);
}

void ModernPipeline::BindDebugViewSRVs(
    uint32_t frameIndex, const RHI::RHITexture& source,
    const RHI::RHITexture& atmosphere, const RHI::RHITexture& bloom)
{
    auto& heap = GetPassSRVHeap(frameIndex, PassIndex::DebugView);
    Renderer& r = *m_renderer;
    const bool cascadeActive = r.m_cascadeShadowsEnabled &&
                               r.m_cascadeShadowMap.IsInitialized();
    CreateSRV(heap, 0, source);
    CreateSRV(heap, 1, *m_hdr);
    CreateSRV(heap, 2, atmosphere);
    CreateSRV(heap, 3, *m_gbuffer[0]);
    CreateSRV(heap, 4, *m_gbuffer[1]);
    CreateSRV(heap, 5, *m_gbuffer[2]);
    CreateSRV(heap, 6, *m_depth);
    CreateSRV(heap, 7, (m_config.SSAOEnabled && m_config.DeferredEnabled)
        ? *m_ssaoBlur : r.m_whiteTexture->GetTexture());
    CreateSRV(heap, 8, cascadeActive
        ? r.m_cascadeShadowMap.GetTexture()
        : *r.m_fallbackCascadeTexture);
    CreateSRV(heap, 9, bloom);
}

void ModernPipeline::DrawDeferredGeometry(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    const Camera& jitteredCamera,
    const std::vector<RenderItem>& items,
    const std::vector<uint32_t>* itemIndices)
{
    Renderer& r = *m_renderer;
    const float zeroClear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (uint32_t i = 0; i < 3; ++i)
    {
        commandList.ClearRenderTarget(m_rtvHeap->GetCPUHandle(i), zeroClear);
    }
    commandList.ClearDepthStencil(m_depthDSVHeap->GetCPUHandle(0), 1.0f);
    std::vector<RHI::RHIDescriptorHandle> rtvs = {
        m_rtvHeap->GetCPUHandle(0),
        m_rtvHeap->GetCPUHandle(1),
        m_rtvHeap->GetCPUHandle(2)
    };
    commandList.SetRenderTargets(rtvs, m_depthDSVHeap->GetCPUHandle(0));
    commandList.SetViewport(0.0f, 0.0f, static_cast<float>(m_width),
                            static_cast<float>(m_height));
    commandList.SetScissorRect(0, 0, static_cast<int32_t>(m_width),
                               static_cast<int32_t>(m_height));
    if (frameIndex >= r.m_frameConstantBuffers.size() ||
        frameIndex >= r.m_pbrTextureHeaps.size())
    {
        return;
    }
    r.WriteFrameConstants(frameIndex, jitteredCamera, r.m_lastLightDirection,
                          r.m_lastLightColor, r.m_lastAmbientLight, r.m_lastLocalLights);

    commandList.SetRootSignature(*m_gbufferRootSignature);
    commandList.SetPipelineState(*m_gbufferPipeline);
    commandList.SetGraphicsRootConstantBuffer(
        BasicMaterial::kFrameConstantsParameter, *r.m_frameConstantBuffers[frameIndex]);
    auto& textureHeap = *r.m_pbrTextureHeaps[frameIndex];
    const RHI::RHITexture& normalTexture = r.m_defaultNormalTexture->GetTexture();
    const RHI::RHITexture& flatWhite = r.m_whiteTexture->GetTexture();
    CreateSRV(textureHeap, 0, normalTexture);
    CreateSRV(textureHeap, 1, r.m_fallbackEnvironment.GetTexture());
    CreateSRV(textureHeap, 2, r.m_fallbackEnvironment.GetTexture());
    CreateSRV(textureHeap, 3, r.m_brdfLUT.GetTexture());
    CreateSRV(textureHeap, 4, flatWhite);
    CreateSRV(textureHeap, 5, *r.m_fallbackCascadeTexture);
    CreateSRV(textureHeap, 6, *r.m_fallbackPointShadowTexture);
    CreateSRV(textureHeap, 7, flatWhite);
    CreateSRV(textureHeap, 8, flatWhite);
    CreateSRV(textureHeap, 9, flatWhite);
    CreateSRV(textureHeap, 10, flatWhite);
    CreateSRV(textureHeap, 11, flatWhite);
    commandList.SetDescriptorHeap(textureHeap);
    for (uint32_t param = PBRMaterial::kNormalTextureParameter;
         param <= PBRMaterial::kEmissiveTextureParameter; ++param)
    {
        commandList.SetGraphicsRootDescriptorTable(
            param, textureHeap, param - PBRMaterial::kNormalTextureParameter);
    }

    const Mesh* boundMesh = nullptr;
    const uint32_t itemCount = itemIndices
        ? std::min<uint32_t>(static_cast<uint32_t>(itemIndices->size()),
                             Renderer::kMaxRenderItems)
        : std::min<uint32_t>(static_cast<uint32_t>(items.size()),
                             Renderer::kMaxRenderItems);
    for (uint32_t n = 0; n < itemCount; ++n)
    {
        // Keep the original item index so object constant / per-item SRV slots
        // stay aligned with the shadow pre-pass on the CPU upload buffers.
        const uint32_t i = itemIndices ? (*itemIndices)[n] : n;
        if (i >= items.size() || i >= Renderer::kMaxRenderItems)
        {
            continue;
        }
        const RenderItem& item = items[i];
        if (!item.Mesh || !item.Mesh->IsInitialized())
        {
            continue;
        }
        const RHI::RHITexture* itemTextures[5] = { &normalTexture, &flatWhite,
                                                   &flatWhite, &flatWhite, &flatWhite };
        if (r.IsPBREnabled() && item.PBR && item.PBR->IsInitialized())
        {
            const PBRMaterial& pbr = *item.PBR;
            itemTextures[0] = (pbr.HasNormalMap() && pbr.GetNormalTexture())
                ? &pbr.GetNormalTexture()->GetTexture() : &normalTexture;
            itemTextures[1] = (pbr.HasBaseColorMap() && pbr.GetBaseColorTexture())
                ? &pbr.GetBaseColorTexture()->GetTexture() : &flatWhite;
            itemTextures[2] = (pbr.HasMetallicRoughnessMap() && pbr.GetMetallicRoughnessTexture())
                ? &pbr.GetMetallicRoughnessTexture()->GetTexture() : &flatWhite;
            itemTextures[3] = (pbr.HasOcclusionMap() && pbr.GetOcclusionTexture())
                ? &pbr.GetOcclusionTexture()->GetTexture() : &flatWhite;
            itemTextures[4] = (pbr.HasEmissiveMap() && pbr.GetEmissiveTexture())
                ? &pbr.GetEmissiveTexture()->GetTexture() : &flatWhite;
        }
        const uint32_t perItemSlot = PBRMaterial::kMaterialTextureCount + i * 5;
        for (uint32_t t = 0; t < 5u; ++t)
        {
            CreateSRV(textureHeap, perItemSlot + t, *itemTextures[t]);
        }
        // itemTextures[0] = t0 normal; [1..4] = t8 BaseColor, t9 MR, t10 AO, t11 Emissive.
        commandList.SetGraphicsRootDescriptorTable(
            PBRMaterial::kNormalTextureParameter, textureHeap, perItemSlot);
        for (uint32_t t = 0; t < 4u; ++t)
        {
            commandList.SetGraphicsRootDescriptorTable(
                PBRMaterial::kBaseColorTextureParameter + t,
                textureHeap, perItemSlot + 1u + t);
        }
        commandList.SetGraphicsRootConstantBuffer(
            PBRMaterial::kMaterialConstantsParameter,
            r.IsPBREnabled() && item.PBR && item.PBR->IsInitialized()
                ? item.PBR->GetMaterialConstantsBuffer()
                : *m_defaultPBRConstants);
        if (item.Mesh != boundMesh)
        {
            commandList.SetVertexBuffer(0, item.Mesh->GetVertexBuffer());
            commandList.SetIndexBuffer(
                item.Mesh->GetIndexBuffer(), 0, RHI::RHIFormat::R32_UINT);
            boundMesh = item.Mesh;
        }
        r.WriteObjectConstants(frameIndex, i, item);
        commandList.SetGraphicsRootConstantBuffer(
            BasicMaterial::kObjectConstantsParameter,
            *r.m_objectConstantBuffers[frameIndex * Renderer::kMaxRenderItems + i]);
        commandList.DrawIndexed(item.Mesh->GetIndexCount());
    }
    DrawInstancedFoliage(commandList, frameIndex, jitteredCamera);
}

void ModernPipeline::DrawForwardGeometry(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    const Camera& jitteredCamera,
    const std::vector<RenderItem>& items,
    const float clearColor[4])
{
    Renderer& r = *m_renderer;
    const RHI::RHIFormat hdrFormat = RHI::RHIFormat::R16G16B16A16_FLOAT;
    commandList.ClearRenderTarget(m_rtvHeap->GetCPUHandle(3), clearColor);
    commandList.ClearDepthStencil(m_depthDSVHeap->GetCPUHandle(0), 1.0f);
    commandList.SetRenderTarget(
        m_rtvHeap->GetCPUHandle(3), m_depthDSVHeap->GetCPUHandle(0));
    commandList.SetViewport(0.0f, 0.0f, static_cast<float>(m_width),
                            static_cast<float>(m_height));
    commandList.SetScissorRect(0, 0, static_cast<int32_t>(m_width),
                               static_cast<int32_t>(m_height));

    if (r.m_environmentMap && r.m_environmentMap->IsInitialized() &&
        r.m_skyboxMaterial.IsInitialized() && r.m_cube.IsInitialized() &&
        !m_hdrSkyboxPipeline)
    {
        m_hdrSkyboxPipeline = r.m_skyboxMaterial.CreatePipelineForFormat(
            *m_device, hdrFormat, RHI::RHIFormat::D32_FLOAT);
    }

    r.WriteFrameConstants(frameIndex, jitteredCamera, r.m_lastLightDirection,
                          r.m_lastLightColor, r.m_lastAmbientLight, r.m_lastLocalLights);

    const auto getHDRPipeline = [this, &r, hdrFormat](const RenderItem& item)
        -> RHI::RHIPipelineState*
    {
        if (r.IsPBREnabled() && item.PBR && item.PBR->IsInitialized())
        {
            auto it = m_hdrPBRPipelines.find(item.PBR);
            if (it == m_hdrPBRPipelines.end())
            {
                auto pipeline = item.PBR->CreatePipelineForFormat(
                    *m_device, hdrFormat, RHI::RHIFormat::D32_FLOAT);
                it = m_hdrPBRPipelines.emplace(item.PBR, std::move(pipeline)).first;
            }
            return it->second.get();
        }
        const BasicMaterial* material =
            (item.Material && item.Material->IsInitialized())
                ? item.Material : &r.m_defaultMaterial;
        auto it = m_hdrBasicPipelines.find(material);
        if (it == m_hdrBasicPipelines.end())
        {
            auto pipeline = material->CreatePipelineForFormat(
                *m_device, hdrFormat, RHI::RHIFormat::D32_FLOAT);
            it = m_hdrBasicPipelines.emplace(material, std::move(pipeline)).first;
        }
        return it->second.get();
    };

    r.Render(commandList, jitteredCamera, items, r.m_lastLightDirection,
             r.m_lastLightColor, r.m_lastAmbientLight, r.m_lastLocalLights,
             getHDRPipeline, m_hdrSkyboxPipeline.get());
}

void ModernPipeline::DrawGeometry(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    const Camera& jitteredCamera,
    const std::vector<RenderItem>& items,
    const float clearColor[4])
{
    if (m_config.DeferredEnabled)
    {
        const bool cullingActive =
            (m_config.GpuCullingEnabled || m_config.GpuDrivenRenderingEnabled) &&
            m_gpuCulling && m_gpuCulling->IsInitialized();
        if (cullingActive)
        {
            GpuCullingConfig gpuConfig{};
            gpuConfig.Enabled = m_config.GpuCullingEnabled;
            gpuConfig.DrivenRendering = m_config.GpuDrivenRenderingEnabled;
            gpuConfig.MaxDistance = m_config.GpuCullingMaxDistance;
            gpuConfig.ScreenSizeThreshold = m_config.GpuCullingScreenSizeThreshold;
            if (m_gpuCulling->BeginFrame(
                    jitteredCamera, items, gpuConfig, m_width, m_height))
            {
                m_gpuCulling->Dispatch(commandList, frameIndex);
                if (m_config.GpuDrivenRenderingEnabled)
                {
                    const float zeroClear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                    for (uint32_t i = 0; i < 3; ++i)
                    {
                        commandList.ClearRenderTarget(m_rtvHeap->GetCPUHandle(i), zeroClear);
                    }
                    commandList.ClearDepthStencil(m_depthDSVHeap->GetCPUHandle(0), 1.0f);
                    commandList.SetRenderTargets(
                        { m_rtvHeap->GetCPUHandle(0), m_rtvHeap->GetCPUHandle(1),
                          m_rtvHeap->GetCPUHandle(2) },
                        m_depthDSVHeap->GetCPUHandle(0));
                    commandList.SetViewport(0.0f, 0.0f, static_cast<float>(m_width),
                                            static_cast<float>(m_height));
                    commandList.SetScissorRect(0, 0, static_cast<int32_t>(m_width),
                                               static_cast<int32_t>(m_height));
                    m_renderer->WriteFrameConstants(
                        frameIndex, jitteredCamera, m_renderer->m_lastLightDirection,
                        m_renderer->m_lastLightColor, m_renderer->m_lastAmbientLight,
                        m_renderer->m_lastLocalLights);
                    m_gpuCulling->DrawIndirectGBuffer(commandList, frameIndex);
                    if (m_config.GpuCullingEnabled)
                    {
                        m_gpuCulling->QueueReadback(commandList);
                    }
                    return;
                }
                if (m_config.GpuCullingEnabled)
                {
                    m_gpuCulling->QueueReadback(commandList);
                    if (!m_lastVisibleIndices.empty())
                    {
                        std::vector<uint32_t> visibleIndices;
                        visibleIndices.reserve(m_lastVisibleIndices.size());
                        for (uint32_t index : m_lastVisibleIndices)
                        {
                            if (index < items.size())
                            {
                                visibleIndices.push_back(index);
                            }
                        }
                        std::sort(visibleIndices.begin(), visibleIndices.end());
                        visibleIndices.erase(
                            std::unique(visibleIndices.begin(), visibleIndices.end()),
                            visibleIndices.end());
                        if (!visibleIndices.empty())
                        {
                            DrawDeferredGeometry(commandList, frameIndex,
                                jitteredCamera, items, &visibleIndices);
                            return;
                        }
                    }
                }
            }
        }
        DrawDeferredGeometry(commandList, frameIndex, jitteredCamera, items);
    }
    else
    {
        DrawForwardGeometry(commandList, frameIndex, jitteredCamera, items, clearColor);
    }
}

void ModernPipeline::Render(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    RHI::RHIDescriptorHandle displayRTV,
    const Camera& camera,
    const std::vector<RenderItem>& items,
    const float clearColor[4],
    const Math::Vector4& lightDirection,
    const Math::Vector4& lightColor,
    const Math::Vector4& ambientLight,
    const std::vector<Light>& localLights)
{
    if (!IsActive() || !m_initialized)
    {
        return;
    }
    const uint32_t width = m_width;
    const uint32_t height = m_height;
    if (width == 0 || height == 0 || frameIndex >= m_postConstants.size())
    {
        return;
    }
    if (!m_hasClearColor ||
        std::memcmp(m_clearColor.data(), clearColor, sizeof(m_clearColor)) != 0)
    {
        if (!EnsureSize(width, height, clearColor))
        {
            return;
        }
    }

    Renderer& r = *m_renderer;
    r.m_lastLightDirection = lightDirection;
    r.m_lastLightColor = lightColor;
    r.m_lastAmbientLight = ambientLight;
    r.m_lastLocalLights = localLights;

    UpdateJitter(width, height);
    Camera jitteredCamera = camera;
    jitteredCamera.Jitter = m_currentJitter;

    DrawGeometry(commandList, frameIndex, jitteredCamera, items, clearColor);
    WriteAtmosphereConstants(frameIndex, lightDirection, lightColor);
    WritePostConstants(frameIndex, jitteredCamera, clearColor);
    WriteDebugViewConstants(frameIndex, jitteredCamera);

    const bool deferred = m_config.DeferredEnabled;
    const bool rtAvailable = deferred &&
        (m_config.RayTracingEnabled || m_config.GlobalIlluminationEnabled) &&
        m_rayTracing && m_rtPipeline && m_rayTracingOutput &&
        m_rtConstants.size() >= RHI::RHIContext::kFramesInFlight &&
        m_rtMaterials.size() >= RHI::RHIContext::kFramesInFlight;
    const bool rayTracing = rtAvailable && UpdateRayTracingScene(items) &&
        m_rtScene != nullptr;
    if (rayTracing)
    {
        WriteRayTracingConstants(
            frameIndex, jitteredCamera, lightDirection, lightColor, ambientLight);
    }
    const bool ssao = m_config.SSAOEnabled && deferred;
    const bool bloom = m_config.BloomEnabled;
    const bool taa = m_config.TAAEnabled;
    const bool motionBlur = m_config.MotionBlurEnabled;
    const bool dof = m_config.DepthOfFieldEnabled;
    const bool atmosphere =
        m_config.AtmosphereEnabled || m_config.VolumetricFogEnabled;
    const bool lightShafts = m_config.SunShaftsEnabled;
    const std::string rtSource = rayTracing ? "RayTracing" : "HDR";
    const RHI::RHITexture& rtTexture =
        rayTracing ? *m_rayTracingOutput : *m_hdr;
    const std::string atmosphereSource = atmosphere ? "Atmosphere" : rtSource;
    const RHI::RHITexture& atmosphereTexture =
        atmosphere ? *m_atmosphere : rtTexture;
    std::string colorSource = lightShafts ? "LightShafts" : atmosphereSource;
    const RHI::RHITexture* colorTexturePtr =
        lightShafts ? m_lightShafts.get() : &atmosphereTexture;
    const bool water = m_config.WaterEnabled && m_waterRenderer &&
        m_waterRenderer->IsInitialized() && m_waterRenderer->HasGeometry() &&
        m_water != nullptr;
    const uint32_t prevHistoryIndex = m_historyIndex;
    const uint32_t currentHistoryIndex = 1u - prevHistoryIndex;

    m_graph.Clear();
    const auto addResource = [this](const char* name, RHI::RHITexture& texture,
        RHI::RHIResourceState initial, RHI::RHIResourceState read =
            RHI::RHIResourceState::ShaderResource)
    {
        RenderGraphResource resource;
        resource.Name = name;
        resource.Resource = &texture;
        resource.InitialState = initial;
        resource.ReadState = read;
        m_graph.AddResource(resource);
    };

    addResource("HDR", *m_hdr, RHI::RHIResourceState::RenderTarget);
    addResource("Atmosphere", *m_atmosphere,
                RHI::RHIResourceState::ShaderResource);
    addResource("LightShafts", *m_lightShafts,
                RHI::RHIResourceState::ShaderResource);
    addResource("GBuffer0", *m_gbuffer[0], deferred
        ? RHI::RHIResourceState::RenderTarget : RHI::RHIResourceState::ShaderResource);
    addResource("GBuffer1", *m_gbuffer[1], deferred
        ? RHI::RHIResourceState::RenderTarget : RHI::RHIResourceState::ShaderResource);
    addResource("GBuffer2", *m_gbuffer[2], deferred
        ? RHI::RHIResourceState::RenderTarget : RHI::RHIResourceState::ShaderResource);
    addResource("Depth", *m_depth, RHI::RHIResourceState::DepthWrite);
    addResource("SSAORaw", *m_ssaoRaw, RHI::RHIResourceState::ShaderResource);
    addResource("SSAOBlur", *m_ssaoBlur, RHI::RHIResourceState::ShaderResource);
    addResource("BloomA", *m_bloomA, RHI::RHIResourceState::ShaderResource);
    addResource("BloomB", *m_bloomB, RHI::RHIResourceState::ShaderResource);
    addResource("History0", *m_history[0], RHI::RHIResourceState::ShaderResource);
    addResource("History1", *m_history[1], RHI::RHIResourceState::ShaderResource);
    addResource("MotionBlur", *m_motionBlur, RHI::RHIResourceState::ShaderResource);
    addResource("DepthOfField", *m_depthOfField,
                RHI::RHIResourceState::ShaderResource);
    if (water)
    {
        addResource("Water", *m_water, RHI::RHIResourceState::ShaderResource);
    }
    if (rayTracing)
    {
        RenderGraphResource resource;
        resource.Name = "RayTracing";
        resource.Resource = m_rayTracingOutput.get();
        resource.InitialState = RHI::RHIResourceState::UnorderedAccess;
        resource.ReadState = RHI::RHIResourceState::ShaderResource;
        m_graph.AddResource(resource);
    }

    const auto addPass = [this](const char* name,
        std::vector<std::string> reads, std::vector<std::string> writes,
        std::function<void(RHI::RHICommandList&)> execute,
        RHI::RHIResourceState writeState = RHI::RHIResourceState::RenderTarget)
    {
        RenderGraphPass pass;
        pass.Name = name;
        pass.Reads = std::move(reads);
        pass.Writes = std::move(writes);
        pass.WriteState = writeState;
        pass.Execute = std::move(execute);
        m_graph.AddPass(pass);
    };

    const RHI::RHIBuffer* postCB = m_postConstants[frameIndex].get();
    const RHI::RHIBuffer* atmoCB = m_atmosphereConstants[frameIndex].get();
    const RHI::RHIBuffer* frameCB = r.m_frameConstantBuffers[frameIndex].get();

    if (ssao)
    {
        addPass("SSAORaw", { "GBuffer1", "Depth" }, { "SSAORaw" },
            [this, postCB, frameIndex](RHI::RHICommandList& list)
            {
                BindSSAORawSRVs(frameIndex);
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(4));
                m_passes[static_cast<uint32_t>(PassIndex::SSAORaw)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::SSAORaw), 0);
            });
        addPass("SSAOBlur", { "SSAORaw", "Depth" }, { "SSAOBlur" },
            [this, postCB, frameIndex](RHI::RHICommandList& list)
            {
                BindSSAOBlurSRVs(frameIndex);
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(5));
                m_passes[static_cast<uint32_t>(PassIndex::SSAOBlur)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::SSAOBlur), 0);
            });
    }

    if (deferred)
    {
        std::vector<std::string> reads = {
            "GBuffer0", "GBuffer1", "GBuffer2", "Depth"
        };
        if (ssao) reads.push_back("SSAOBlur");
        addPass("DeferredLighting", std::move(reads), { "HDR" },
            [this, postCB, frameCB, ssao, frameIndex](RHI::RHICommandList& list)
            {
                BindDeferredLightingSRVs(frameIndex, ssao);
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(3));
                std::vector<RHI::RHIBuffer*> cbs = {
                    const_cast<RHI::RHIBuffer*>(frameCB),
                    const_cast<RHI::RHIBuffer*>(postCB),
                    const_cast<RHI::RHIBuffer*>(postCB),
                    const_cast<RHI::RHIBuffer*>(postCB)
                };
                m_passes[static_cast<uint32_t>(PassIndex::DeferredLighting)].Draw(
                    list, cbs,
                    GetPassSRVHeap(frameIndex, PassIndex::DeferredLighting), 0);
            });
    }

    if (rayTracing)
    {
        addPass("RayTracing", { "GBuffer0", "GBuffer1", "Depth", "HDR" },
            { "RayTracing" },
            [this, frameIndex, rtCB = m_rtConstants[frameIndex].get()](
                RHI::RHICommandList& list)
            {
                RHI::RHIRayTracingDispatchDesc rtDesc{};
                rtDesc.Pipeline = m_rtPipeline.get();
                rtDesc.DescriptorHeap = &GetPassSRVHeap(frameIndex, PassIndex::RayTracing);
                rtDesc.Constants = rtCB;
                rtDesc.Bindings.GBuffer0 = m_gbuffer[0].get();
                rtDesc.Bindings.GBuffer1 = m_gbuffer[1].get();
                rtDesc.Bindings.Depth = m_depth.get();
                rtDesc.Bindings.HDR = m_hdr.get();
                rtDesc.Bindings.Output = m_rayTracingOutput.get();
                rtDesc.Bindings.Scene = m_rtScene.get();
                rtDesc.Bindings.MaterialBuffer = m_rtMaterials[frameIndex].get();
                rtDesc.Width = m_width;
                rtDesc.Height = m_height;
                rtDesc.FrameIndex = frameIndex;
                rtDesc.RebuildTLAS = m_rtTlasDirty;
                if (!m_rayTracing->Dispatch(list, rtDesc))
                {
                    AETHER_LOG_ERROR("Renderer", "RayTracing DispatchRays failed");
                }
            },
            RHI::RHIResourceState::UnorderedAccess);
    }

    if (atmosphere)
    {
        addPass("AtmosphereFog", { rtSource, "Depth" }, { "Atmosphere" },
            [this, postCB, atmoCB, frameIndex, rtTexture = &rtTexture](
                RHI::RHICommandList& list)
            {
                BindAtmosphereFogSRVs(frameIndex, *rtTexture);
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(10));
                m_passes[static_cast<uint32_t>(PassIndex::AtmosphereFog)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB),
                            const_cast<RHI::RHIBuffer*>(atmoCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::AtmosphereFog), 0);
            });
    }

    if (lightShafts)
    {
        addPass("LightShafts", { atmosphereSource, "Depth" }, { "LightShafts" },
            [this, postCB, atmoCB, frameIndex, atmosphereTexture = &atmosphereTexture](
                RHI::RHICommandList& list)
            {
                BindLightShaftsSRVs(frameIndex, *atmosphereTexture);
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(13));
                m_passes[static_cast<uint32_t>(PassIndex::LightShafts)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB),
                            const_cast<RHI::RHIBuffer*>(atmoCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::LightShafts), 0);
            });
    }

    if (water)
    {
        WaterConstants wc{};
        wc.ViewProjection = jitteredCamera.GetViewProjectionMatrix();
        wc.CameraParams = { jitteredCamera.Position.X,
                            jitteredCamera.Position.Y,
                            jitteredCamera.Position.Z,
                            m_config.WaterTimeSeconds };
        wc.WaterParams = { m_config.WaterReflectionStrength,
                           m_config.WaterRefractionStrength,
                           m_config.WaterFoamEnabled ? 1.0f : 0.0f,
                           m_config.WaterShallowDepth };
        wc.ColorParams = m_config.WaterFlowEnabled
            ? Math::Vector4{ 0.14f, 0.44f, 0.48f, 0.95f }
            : Math::Vector4{ 0.16f, 0.52f, 0.55f, 0.85f };
        wc.SunParams = { lightDirection.X, lightDirection.Y,
                         lightDirection.Z, lightColor.W };
        wc.ScreenParams = { static_cast<float>(m_width),
                            static_cast<float>(m_height),
                            m_config.WaterFlowEnabled ? 2.0f : 1.0f,
                            m_config.WaterUnderwaterTint ? 1.0f : 0.0f };
        m_waterRenderer->SetConstants(frameIndex, wc);
        addPass("Water", { colorSource, "Depth" }, { "Water" },
            [this, postCB, frameIndex, colorTexturePtr](
                RHI::RHICommandList& list)
            {
                auto& waterHeap = GetPassSRVHeap(frameIndex, PassIndex::Water);
                CreateSRV(waterHeap, 0, *colorTexturePtr);
                CreateSRV(waterHeap, 1, *m_depth);
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(14));
                m_passes[static_cast<uint32_t>(PassIndex::Water)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    waterHeap, 0);
                // M7-03: the RenderGraph leaves Depth in ShaderResource state
                // for the downstream passes; temporarily transition it to
                // DepthRead so hardware depth testing clips water behind banks,
                // rocks and the character, then restore ShaderResource.
                if (m_config.WaterFlowEnabled)
                {
                    list.TransitionBarrier(*m_depth,
                        RHI::RHIResourceState::ShaderResource,
                        RHI::RHIResourceState::DepthRead);
                }
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(14),
                    m_depthDSVHeap->GetCPUHandle(0));
                m_waterRenderer->Draw(list, frameIndex, waterHeap, 0);
                if (m_config.WaterFlowEnabled)
                {
                    list.TransitionBarrier(*m_depth,
                        RHI::RHIResourceState::DepthRead,
                        RHI::RHIResourceState::ShaderResource);
                }
            });
        colorSource = "Water";
        colorTexturePtr = m_water.get();
    }

    if (bloom)
    {
        BindBloomSRVs(frameIndex, *colorTexturePtr);
        addPass("BloomBright", { colorSource }, { "BloomA" },
            [this, postCB, frameIndex](RHI::RHICommandList& list)
            {
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(6));
                m_passes[static_cast<uint32_t>(PassIndex::BloomBright)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::BloomBright), 0);
            });
        addPass("BloomBlurH", { "BloomA" }, { "BloomB" },
            [this, postCB, frameIndex](RHI::RHICommandList& list)
            {
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(7));
                m_passes[static_cast<uint32_t>(PassIndex::BloomBlurH)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::BloomBlurH), 0);
            });
        addPass("BloomBlurV", { "BloomB" }, { "BloomA" },
            [this, postCB, frameIndex](RHI::RHICommandList& list)
            {
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(6));
                m_passes[static_cast<uint32_t>(PassIndex::BloomBlurV)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::BloomBlurV), 0);
            });
    }

    std::string taaSource = taa
        ? (currentHistoryIndex == 0 ? "History0" : "History1") : colorSource;
    if (taa)
    {
        const std::string prevSource = prevHistoryIndex == 0 ? "History0" : "History1";
        BindTAASRVs(frameIndex, prevHistoryIndex, *colorTexturePtr);
        std::vector<std::string> reads = { colorSource, prevSource, "Depth" };
        if (bloom) reads.push_back("BloomA");
        addPass("TAAResolve", std::move(reads), { taaSource },
            [this, postCB, currentHistoryIndex, frameIndex](RHI::RHICommandList& list)
            {
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(
                    currentHistoryIndex == 0 ? 8 : 9));
                m_passes[static_cast<uint32_t>(PassIndex::TAAResolve)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::TAAResolve), 0);
            });
    }

    // Stage 11 cinematic lens effects run after TAA on the resolved HDR image:
    // TAA keeps a sharp temporal history, while motion blur and DOF blur the
    // resolved frame before exposure/tone mapping in PostFinal.
    const RHI::RHITexture* lensSource = taa
        ? m_history[currentHistoryIndex].get() : colorTexturePtr;
    if (motionBlur)
    {
        BindMotionBlurSRVs(frameIndex, *lensSource);
        addPass("MotionBlur", { taaSource, "Depth" }, { "MotionBlur" },
            [this, postCB, frameIndex](RHI::RHICommandList& list)
            {
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(11));
                m_passes[static_cast<uint32_t>(PassIndex::MotionBlur)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::MotionBlur), 0);
            });
        taaSource = "MotionBlur";
        lensSource = m_motionBlur.get();
    }
    if (dof)
    {
        BindDOFSRVs(frameIndex, *lensSource);
        addPass("DepthOfField", { taaSource, "Depth" }, { "DepthOfField" },
            [this, postCB, frameIndex](RHI::RHICommandList& list)
            {
                list.SetRenderTarget(m_rtvHeap->GetCPUHandle(12));
                m_passes[static_cast<uint32_t>(PassIndex::DepthOfField)].Draw(
                    list, { const_cast<RHI::RHIBuffer*>(postCB) },
                    GetPassSRVHeap(frameIndex, PassIndex::DepthOfField), 0);
            });
        taaSource = "DepthOfField";
        lensSource = m_depthOfField.get();
    }

    // Restore the display viewport/scissor before the final target draw.
    const bool debugView = m_config.DebugViewMode != 0u &&
        m_debugViewConstants.size() >= RHI::RHIContext::kFramesInFlight;
    if (debugView)
    {
        const RHI::RHITexture& debugAtmosphere =
            atmosphere ? *m_atmosphere : *m_hdr;
        const RHI::RHITexture& debugBloom =
            bloom && !taa ? *m_bloomA : m_renderer->m_whiteTexture->GetTexture();
        const auto debugExecute = [this, postCB, atmoCB, displayRTV, lensSource,
                                   &debugAtmosphere, &debugBloom, frameIndex](
                                       RHI::RHICommandList& list)
        {
            BindDebugViewSRVs(frameIndex, *lensSource, debugAtmosphere, debugBloom);
            list.SetRenderTarget(displayRTV);
            list.SetViewport(0.0f, 0.0f, static_cast<float>(m_width),
                             static_cast<float>(m_height));
            list.SetScissorRect(0, 0, static_cast<int32_t>(m_width),
                                static_cast<int32_t>(m_height));
            m_passes[static_cast<uint32_t>(PassIndex::DebugView)].Draw(
                list,
                { const_cast<RHI::RHIBuffer*>(postCB),
                  const_cast<RHI::RHIBuffer*>(m_debugViewConstants[frameIndex].get()),
                  const_cast<RHI::RHIBuffer*>(atmoCB) },
                GetPassSRVHeap(frameIndex, PassIndex::DebugView), 0);
        };
        std::vector<std::string> debugReads;
        const auto addRead = [&debugReads](const std::string& name)
        {
            if (std::find(debugReads.begin(), debugReads.end(), name) ==
                debugReads.end())
            {
                debugReads.push_back(name);
            }
        };
        addRead("GBuffer0");
        addRead("GBuffer1");
        addRead("GBuffer2");
        addRead("Depth");
        addRead("HDR");
        addRead(taaSource);
        if (atmosphere) addRead("Atmosphere");
        if (bloom && !taa) addRead("BloomA");
        if (ssao) addRead("SSAOBlur");
        addPass("M6DebugView", std::move(debugReads), {}, debugExecute);
    }
    else
    {
        const auto finalExecute = [this, postCB, displayRTV, taa, bloom, lensSource,
                                   frameIndex](RHI::RHICommandList& list)
        {
            BindFinalSRVs(frameIndex, *lensSource,
                bloom && !taa ? *m_bloomA : m_renderer->m_whiteTexture->GetTexture(),
                bloom && !taa ? m_config.BloomIntensity : 0.0f);
            list.SetRenderTarget(displayRTV);
            list.SetViewport(0.0f, 0.0f, static_cast<float>(m_width),
                             static_cast<float>(m_height));
            list.SetScissorRect(0, 0, static_cast<int32_t>(m_width),
                                static_cast<int32_t>(m_height));
            m_passes[static_cast<uint32_t>(PassIndex::PostFinal)].Draw(
                list, { const_cast<RHI::RHIBuffer*>(postCB) },
                GetPassSRVHeap(frameIndex, PassIndex::PostFinal), 0);
        };
        std::vector<std::string> finalReads = { taaSource };
        if (bloom && !taa) finalReads.push_back("BloomA");
        addPass("PostFinal", std::move(finalReads), {}, finalExecute);
    }

    if (!m_graph.Compile())
    {
        AETHER_LOG_ERROR("RenderGraph", "Stage 7 graph compile failed: ",
            m_graph.GetLastError());
        return;
    }
    m_graph.Execute(commandList);

    if (m_gpuCulling &&
        (m_config.GpuCullingEnabled || m_config.GpuDrivenRenderingEnabled) &&
        m_gpuCulling->GetInstanceCount() > 0)
    {
        m_gpuCulling->EndFrame(commandList);
        if (m_config.GpuCullingEnabled && !m_config.GpuDrivenRenderingEnabled &&
            m_context)
        {
            // CPU-driven culling mode consumes the previous frame's GPU-visible
            // list. Wait on the already-submitted frame to avoid a stall here.
            m_context->WaitForGPU();
            m_gpuCulling->ReadVisibleIndices(m_lastVisibleIndices);
        }
    }

    m_prevViewProjection = jitteredCamera.GetViewProjectionMatrix();
    m_historyIndex = currentHistoryIndex;
    ++m_frameIndex;
}

} // namespace Aether::Renderer
