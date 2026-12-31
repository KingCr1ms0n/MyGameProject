#include "Renderer/Renderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Core/Logging/Log.h"
#include "RHI/RHICommandQueue.h"

namespace Aether::Renderer
{

bool Renderer::Initialize(
    RHI::RHIDevice& device,
    RHI::RHIContext& context,
    const std::string& shaderFilePath,
    const std::string& pbrShaderFilePath,
    const std::string& skyboxShaderFilePath,
    const std::string& iblShaderFilePath,
    const std::string& brdfLUTShaderFilePath,
    const std::string& shadowShaderFilePath)
{
    Shutdown();
    m_device = &device;
    m_context = &context;

    if (!m_shaderCompiler.Initialize())
    {
        AETHER_LOG_ERROR("Renderer", "Failed to initialize shader compiler");
        Shutdown();
        return false;
    }

    BasicMaterialDesc materialDesc{};
    materialDesc.ColorTargetFormat = context.GetSwapChain()->GetFormat();
    materialDesc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    materialDesc.CullMode = RHI::RHICullMode::Back;
    if (!m_defaultMaterial.Initialize(
            device, m_shaderCompiler, shaderFilePath, materialDesc))
    {
        Shutdown();
        return false;
    }

    m_uploadFence = device.CreateFence();
    auto* queue = context.GetQueue();
    // Verify that the PBR shader is available before the renderer reports ready;
    // PBR material instances are created by the caller from this shader file.
    const ShaderCompileResult pbrProbe =
        m_shaderCompiler.CompileFile(pbrShaderFilePath, "PSMain", "ps_6_0");
    if (!pbrProbe.Success)
    {
        AETHER_LOG_ERROR("Renderer", "PBR shader compilation failed: ", pbrProbe.Diagnostics);
        Shutdown();
        return false;
    }
    m_pbrShaderFilePath = pbrShaderFilePath;

    if (!m_skyboxMaterial.Initialize(
            device, m_shaderCompiler, skyboxShaderFilePath,
            context.GetSwapChain()->GetFormat(), RHI::RHIFormat::D32_FLOAT))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to initialize skybox material");
        Shutdown();
        return false;
    }

    if (!m_uploadFence || !queue ||
        !m_triangle.Initialize(device, *queue, *m_uploadFence, MeshFactory::CreateTriangle()) ||
        !m_cube.Initialize(device, *queue, *m_uploadFence, MeshFactory::CreateCube()) ||
        !m_sphere.Initialize(device, *queue, *m_uploadFence, MeshFactory::CreateSphere()) ||
        !m_plane.Initialize(device, *queue, *m_uploadFence, MeshFactory::CreatePlane()))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to upload built-in meshes");
        Shutdown();
        return false;
    }

    // One shared 1x1 flat tangent-space normal map keeps the PBR SRV binding
    // valid for materials that do not supply a normal map.
    m_defaultNormalTexture = std::make_unique<Texture2D>();
    const uint8_t flatNormal[4] = { 128, 128, 255, 255 };
    if (!m_defaultNormalTexture->Initialize(
            device, *queue, *m_uploadFence, 1, 1, flatNormal,
            sizeof(flatNormal), "FlatNormalMap"))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create default flat normal texture");
        Shutdown();
        return false;
    }

    // Fallback 1x1 black cube keeps IBL texture bindings valid when no
    // environment map is active; the shader skips sampling it (intensity 0).
    const uint16_t zeroHalfs[6 * 4] = {};
    if (!m_fallbackEnvironment.Initialize(
            device, *queue, *m_uploadFence, 1, zeroHalfs,
            sizeof(zeroHalfs) / sizeof(zeroHalfs[0]), "IBLFallbackCube") ||
        !m_iblMap.Initialize(device, m_shaderCompiler, iblShaderFilePath))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to initialize IBL resources");
        Shutdown();
        return false;
    }

    // Environment-independent split-sum BRDF LUT, precomputed once at startup.
    if (!m_brdfLUT.Initialize(device, m_shaderCompiler, brdfLUTShaderFilePath) ||
        !m_brdfLUT.Generate(*m_device, *queue, *m_uploadFence))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to generate BRDF LUT");
        Shutdown();
        return false;
    }

    // Directional light shadow depth pass (off by default; opt in via
    // SetShadowsEnabled). Also create a white 1x1 fallback for t4.
    if (!m_shadowMap.Initialize(
            device, m_shaderCompiler, shadowShaderFilePath, m_shadowMap.GetConfig()) ||
        !m_cascadeShadowMap.Initialize(
            device, m_shaderCompiler, shadowShaderFilePath, m_cascadeShadowMap.GetConfig()) ||
        !m_pointLightShadowMap.Initialize(
            device, m_shaderCompiler, shadowShaderFilePath,
            m_pointLightShadowMap.GetConfig()) ||
        !m_contactShadow.Initialize(
            device, m_shaderCompiler, shadowShaderFilePath,
            m_contactShadow.GetConfig()))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to initialize shadow maps");
        Shutdown();
        return false;
    }
    // 1x1x1 R32_FLOAT array keeps the t5 Texture2DArray binding valid when CSM
    // is disabled; the shader skips sampling it (g_CascadeParams.x == 0).
    RHI::RHITextureDesc fallbackCascadeDesc{};
    fallbackCascadeDesc.Width = 1;
    fallbackCascadeDesc.Height = 1;
    fallbackCascadeDesc.DepthOrArraySize = 1;
    fallbackCascadeDesc.Format = RHI::RHIFormat::R32_FLOAT;
    fallbackCascadeDesc.Usage = RHI::RHITextureUsage::ShaderResource;
    fallbackCascadeDesc.InitialState = RHI::RHIResourceState::ShaderResource;
    fallbackCascadeDesc.DebugName = "CSMFallbackArray";
    m_fallbackCascadeTexture = device.CreateTexture(fallbackCascadeDesc);
    // 1x1 TextureCubeArray keeps the t6 binding valid while point light shadows
    // are disabled; the shader skips sampling it (g_PointShadowParams.x == 0).
    RHI::RHITextureDesc fallbackPointDesc = fallbackCascadeDesc;
    fallbackPointDesc.DepthOrArraySize = 1;
    fallbackPointDesc.Dimension = RHI::RHITextureDimension::TextureCubeArray;
    fallbackPointDesc.DebugName = "PointShadowFallbackCubeArray";
    m_fallbackPointShadowTexture = device.CreateTexture(fallbackPointDesc);
    if (!m_fallbackCascadeTexture || !m_fallbackPointShadowTexture)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create shadow fallback textures");
        Shutdown();
        return false;
    }
    m_whiteTexture = std::make_unique<Texture2D>();
    const uint8_t whitePixel[4] = { 255, 255, 255, 255 };
    if (!m_whiteTexture->Initialize(
            device, *queue, *m_uploadFence, 1, 1, whitePixel,
            sizeof(whitePixel), "ShadowFallbackWhite"))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create shadow fallback texture");
        Shutdown();
        return false;
    }

    m_pbrTextureHeaps.clear();
    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        RHI::RHIDescriptorHeapDesc heapDesc{};
        heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
        // Slots 0..(kMaterialTextureCount-1) hold shared SRVs; remaining slots
        // hold five per-item descriptors (normal, baseColor, MR, AO, emissive)
        // so each draw reads its own textures when the command list executes.
        heapDesc.Capacity =
            PBRMaterial::kMaterialTextureCount + 5 * kMaxRenderItems;
        heapDesc.ShaderVisible = true;
        auto heap = m_device->CreateDescriptorHeap(heapDesc);
        if (!heap)
        {
            Shutdown();
            return false;
        }
        m_pbrTextureHeaps.push_back(std::move(heap));
    }

    if (!EnsureDepthBuffer(context.GetWidth(), context.GetHeight()) ||
        !EnsureConstantBuffers())
    {
        Shutdown();
        return false;
    }

    m_modern = std::make_unique<ModernPipeline>();
    if (!m_modern->Initialize(device, context, m_shaderCompiler, *this))
    {
        Shutdown();
        return false;
    }

    // Baseline accounting for renderer-owned persistent GPU allocations.
    m_memoryBudget.Register("RendererShadows",
        1024ull * 1024ull * 4ull * 3ull + 6ull * 512ull * 512ull * 4ull * 2ull);
    m_memoryBudget.Register("RendererIBL", 4ull * 1024ull * 1024ull);
    m_memoryBudget.Register("RendererTargets",
        static_cast<uint64_t>(context.GetWidth()) *
        static_cast<uint64_t>(context.GetHeight()) * 4ull * 12ull);

    m_initialized = true;
    AETHER_LOG_INFO("Renderer", "Forward renderer initialized (",
        m_triangle.GetVertexCount(), " triangle vertices, ",
        m_cube.GetIndexCount(), " cube indices, ",
        m_sphere.GetIndexCount(), " sphere indices, ",
        m_plane.GetIndexCount(), " plane indices)");
    return true;
}

void Renderer::Shutdown()
{
    // In-flight frames may still reference constant buffers, meshes or the
    // depth buffer; wait for the GPU before releasing any of them.
    if (m_context && m_context->IsInitialized())
    {
        m_context->WaitForGPU();
    }

    if (m_modern)
    {
        m_modern->Shutdown();
        m_modern.reset();
    }
    m_memoryBudget.Clear();
    m_objectConstantBuffers.clear();
    m_frameConstantBuffers.clear();
    m_skyboxConstantBuffers.clear();
    m_pbrTextureHeaps.clear();
    m_skyboxMaterial.Shutdown();
    m_environmentMap = nullptr;
    m_iblIntensity = 0.0f;
    m_useBRDFLUT = true;
    m_shadowsEnabled = false;
    m_cascadeShadowsEnabled = false;
    m_pointLightShadowsEnabled = false;
    m_contactShadowsEnabled = false;
    m_shadowParams = Math::Vector4::Zero();
    m_cascadeFrame = {};
    m_pointShadowFrame = {};
    m_contactShadow.Shutdown();
    m_cascadeShadowMap.Shutdown();
    m_fallbackCascadeTexture.reset();
    m_pointLightShadowMap.Shutdown();
    m_fallbackPointShadowTexture.reset();
    m_shadowMap.Shutdown();
    if (m_whiteTexture)
    {
        m_whiteTexture->Shutdown();
    }
    m_whiteTexture.reset();
    m_brdfLUT.Shutdown();
    m_iblMap.Shutdown();
    m_fallbackEnvironment.Shutdown();
    m_depthHeap.reset();
    m_depthTexture.reset();
    if (m_defaultNormalTexture)
    {
        m_defaultNormalTexture->Shutdown();
    }
    m_defaultNormalTexture.reset();
    m_uploadFence.reset();
    m_plane.Shutdown();
    m_sphere.Shutdown();
    m_cube.Shutdown();
    m_triangle.Shutdown();
    m_defaultMaterial.Shutdown();
    m_shaderCompiler.Shutdown();
    m_depthWidth = 0;
    m_depthHeight = 0;
    m_constantBuffersReady = false;
    m_context = nullptr;
    m_device = nullptr;
    m_initialized = false;
}

bool Renderer::SetEnvironmentMap(const EnvironmentMap* environmentMap)
{
    if (!m_initialized || !m_device || !m_context || !m_uploadFence)
    {
        return false;
    }
    if (!environmentMap)
    {
        m_environmentMap = nullptr;
        m_iblIntensity = 0.0f;
        return true;
    }

    // In-flight frames may still sample the IBL textures; wait before changing
    // their resource state and contents.
    m_context->WaitForGPU();
    if (!m_iblMap.Generate(
            *m_device, *m_context->GetQueue(), *m_uploadFence, *environmentMap))
    {
        AETHER_LOG_ERROR("Renderer", "Failed to convolve environment map into IBL maps");
        return false;
    }
    m_environmentMap = environmentMap;
    m_iblIntensity = 1.0f;
    return true;
}

RHI::RHIDescriptorHandle Renderer::GetDepthStencilView() const
{
    return m_depthHeap ? m_depthHeap->GetCPUHandle(0) : RHI::RHIDescriptorHandle{};
}

RHI::RHIDescriptorHandle Renderer::GetModernDepthStencilView() const
{
    return m_modern ? m_modern->GetDepthDSV() : RHI::RHIDescriptorHandle{};
}

bool Renderer::EnsureDepthBuffer(uint32_t width, uint32_t height)
{
    if (!m_device || width == 0 || height == 0)
    {
        return false;
    }
    if (m_depthTexture && m_depthWidth == width && m_depthHeight == height)
    {
        return true;
    }

    // In-flight frames may still reference the previous depth buffer.
    if (m_context && m_context->IsInitialized())
    {
        m_context->WaitForGPU();
    }
    m_depthHeap.reset();
    m_depthTexture.reset();

    RHI::RHITextureDesc depthDesc{};
    depthDesc.Width = width;
    depthDesc.Height = height;
    depthDesc.Format = RHI::RHIFormat::D32_FLOAT;
    depthDesc.Usage = RHI::RHITextureUsage::DepthStencil;
    depthDesc.InitialState = RHI::RHIResourceState::DepthWrite;
    depthDesc.DebugName = "Stage4DepthBuffer";
    m_depthTexture = m_device->CreateTexture(depthDesc);

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::DSV;
    heapDesc.Capacity = 1;
    m_depthHeap = m_device->CreateDescriptorHeap(heapDesc);

    if (!m_depthTexture || !m_depthHeap ||
        !m_depthHeap->CreateDepthStencilView(*m_depthTexture, 0).Valid)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create depth buffer (",
            width, "x", height, ")");
        m_depthHeap.reset();
        m_depthTexture.reset();
        return false;
    }

    m_depthWidth = width;
    m_depthHeight = height;
    return true;
}

bool Renderer::EnsureContactShadowBuffer(uint32_t width, uint32_t height)
{
    if (!m_contactShadowsEnabled || !m_contactShadow.IsInitialized() ||
        width == 0 || height == 0)
    {
        return true;
    }
    if (m_contactShadow.HasDepthBuffer() &&
        m_contactShadow.GetWidth() == width &&
        m_contactShadow.GetHeight() == height)
    {
        return true;
    }
    if (m_context && m_context->IsInitialized())
    {
        m_context->WaitForGPU();
    }
    return m_contactShadow.EnsureSize(width, height);
}

bool Renderer::EnsureConstantBuffers()
{
    if (!m_device || m_constantBuffersReady)
    {
        return m_constantBuffersReady;
    }

    m_frameConstantBuffers.clear();
    m_objectConstantBuffers.clear();
    m_frameConstantBuffers.reserve(RHI::RHIContext::kFramesInFlight);
    m_skyboxConstantBuffers.reserve(RHI::RHIContext::kFramesInFlight);
    m_objectConstantBuffers.reserve(
        RHI::RHIContext::kFramesInFlight * kMaxRenderItems);

    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        RHI::RHIBufferDesc skyboxDesc{};
        skyboxDesc.SizeInBytes = sizeof(SkyboxConstants);
        skyboxDesc.Usage = RHI::RHIBufferUsage::Constant;
        skyboxDesc.CPUAccessible = true;
        skyboxDesc.DebugName = "SkyboxFrameConstants";
        auto skyboxBuffer = m_device->CreateBuffer(skyboxDesc);
        if (!skyboxBuffer)
        {
            return false;
        }
        m_skyboxConstantBuffers.push_back(std::move(skyboxBuffer));

        RHI::RHIBufferDesc frameDesc{};
        frameDesc.SizeInBytes = sizeof(FrameConstants);
        frameDesc.Usage = RHI::RHIBufferUsage::Constant;
        frameDesc.CPUAccessible = true;
        frameDesc.DebugName = "FrameConstants";
        auto frameBuffer = m_device->CreateBuffer(frameDesc);
        if (!frameBuffer)
        {
            return false;
        }
        m_frameConstantBuffers.push_back(std::move(frameBuffer));

        for (uint32_t item = 0; item < kMaxRenderItems; ++item)
        {
            RHI::RHIBufferDesc objectDesc{};
            objectDesc.SizeInBytes = sizeof(ObjectConstants);
            objectDesc.Usage = RHI::RHIBufferUsage::Constant;
            objectDesc.CPUAccessible = true;
            objectDesc.DebugName = "ObjectConstants";
            auto objectBuffer = m_device->CreateBuffer(objectDesc);
            if (!objectBuffer)
            {
                return false;
            }
            m_objectConstantBuffers.push_back(std::move(objectBuffer));
        }
    }

    m_constantBuffersReady = true;
    return true;
}

void Renderer::WriteFrameConstants(
    uint32_t frameIndex, const Camera& camera,
    const Math::Vector4& lightDirection,
    const Math::Vector4& lightColor,
    const Math::Vector4& ambientLight,
    const std::vector<Light>& localLights) const
{
    FrameConstants constants{};
    constants.ViewProjection = camera.GetViewProjectionMatrix();
    constants.LightDirection = lightDirection;
    constants.CameraPosition = Math::Vector4(camera.Position, 1.0f);
    constants.LightColor = lightColor;
    constants.AmbientLight = ambientLight;

    const uint32_t lightCount = static_cast<uint32_t>(
        std::min<std::size_t>(localLights.size(), kMaxLights));
    constants.LightCounts = { static_cast<float>(lightCount), 0.0f, 0.0f, 0.0f };
    for (uint32_t i = 0; i < lightCount; ++i)
    {
        constants.Lights[i] = PackLightData(localLights[i]);
    }
    constants.IBLParams = {
        m_iblIntensity,
        static_cast<float>(m_iblMap.GetMaxPrefilterMip()),
        (m_useBRDFLUT && m_brdfLUT.HasGenerated()) ? 1.0f : 0.0f,
        0.0f
    };
    constants.ShadowViewProjection = m_shadowViewProjection;
    constants.ShadowParams = m_shadowParams;
    for (uint32_t cascade = 0; cascade < kMaxCascadeCount; ++cascade)
    {
        constants.CascadeViewProjections[cascade] =
            m_cascadeFrame.ViewProjections[cascade];
    }
    constants.CascadeSplits = m_cascadeFrame.Splits;
    constants.CascadeParams = m_cascadeFrame.Count > 0u
        ? Math::Vector4{
            static_cast<float>(m_cascadeFrame.Count),
            m_cascadeShadowMap.GetConfig().DepthBiasNormalized,
            m_cascadeShadowMap.GetConfig().NormalBias,
            m_cascadeShadowMap.GetConfig().PCFRadius }
        : Math::Vector4::Zero();
    constants.CameraForward = Math::Vector4(camera.GetForwardVector(), 0.0f);
    constants.CascadeBlend = m_cascadeBlendingEnabled
        ? Math::Vector4{
            m_cascadeFrame.BlendFraction,
            m_cascadeFrame.BlendWidths[0],
            m_cascadeFrame.BlendWidths[1],
            m_cascadeFrame.BlendWidths[2] }
        : Math::Vector4::Zero();
    for (uint32_t cascade = 0; cascade < kMaxCascadeCount; ++cascade)
    {
        constants.CascadeTexelInfo[cascade] = {
            m_cascadeFrame.WorldPerTexel[cascade],
            m_cascadeFrame.DepthRanges[cascade], 0.0f, 0.0f };
    }
    constants.CascadeBiasParams = {
        m_cascadeShadowMap.GetConfig().NormalBiasTexels,
        m_cascadeShadowMap.GetConfig().DepthBiasTexels,
        m_cascadeShadowMap.GetConfig().ShadowStrength,
        m_cascadeShadowMap.GetConfig().PCSSMaxPenumbraTexels };

    if (m_pointLightShadowsEnabled && m_pointLightShadowMap.IsInitialized() &&
        m_pointShadowFrame.Count > 0u)
    {
        const PointLightShadowMapConfig& config = m_pointLightShadowMap.GetConfig();
        constants.PointShadowParams = {
            static_cast<float>(m_pointShadowFrame.Count),
            config.DepthBiasNormalized,
            config.NormalBias,
            config.PCFRadius > 0.0f
                ? config.PCFRadius / static_cast<float>(config.FaceResolution)
                : 0.0f
        };
        for (uint32_t slot = 0; slot < kMaxPointShadowLights; ++slot)
        {
            constants.PointShadowLightIndices[slot].X =
                static_cast<float>(m_pointShadowFrame.LightIndices[slot]);
            constants.PointShadowFarPlanes[slot].X = m_pointShadowFrame.FarPlanes[slot];
        }
        std::memcpy(
            constants.PointShadowViewProjections,
            m_pointShadowFrame.ViewProjections.data(),
            sizeof(constants.PointShadowViewProjections));
    }

    const bool contactShadowActive = m_contactShadowsEnabled &&
                                     m_contactShadow.HasDepthBuffer();
    if (contactShadowActive)
    {
        const Math::Matrix4x4 projection = camera.GetProjectionMatrix();
        const ContactShadowConfig& config = m_contactShadow.GetConfig();
        constants.ContactInvProjection = projection.Invert();
        constants.ContactProjection = projection;
        constants.ContactView = camera.GetViewMatrix();
        constants.ContactShadowParams = {
            1.0f, config.MaxRayDistance, config.DepthBias, config.Strength
        };
        constants.ContactShadowViewport = {
            static_cast<float>(m_contactShadow.GetWidth()),
            static_cast<float>(m_contactShadow.GetHeight()),
            static_cast<float>(config.SampleCount),
            0.0f
        };
    }

    void* mapped = m_frameConstantBuffers[frameIndex]->Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        m_frameConstantBuffers[frameIndex]->Unmap();
    }
}

void Renderer::WriteObjectConstants(
    uint32_t frameIndex, uint32_t itemIndex, const RenderItem& item) const
{
    ObjectConstants constants{};
    constants.Model = item.Model;
    constants.NormalMatrix = item.NormalMatrix;
    constants.BaseColor = item.BaseColor;

    const uint32_t bufferIndex = frameIndex * kMaxRenderItems + itemIndex;
    auto& buffer = m_objectConstantBuffers[bufferIndex];
    void* mapped = buffer->Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        buffer->Unmap();
    }
}

Math::Matrix4x4 Renderer::ComputeShadowViewProjection(
    const std::vector<RenderItem>& items,
    const Math::Vector4& lightDirection) const
{
    using namespace Math;

    Vector3 minBounds(1e9f, 1e9f, 1e9f);
    Vector3 maxBounds(-1e9f, -1e9f, -1e9f);
    bool hasBounds = false;
    for (const RenderItem& item : items)
    {
        if (!item.Mesh || !item.Mesh->IsInitialized())
        {
            continue;
        }
        const Vector3& localMin = item.Mesh->GetLocalMin();
        const Vector3& localMax = item.Mesh->GetLocalMax();
        for (uint32_t corner = 0; corner < 8; ++corner)
        {
            const Vector3 local{
                (corner & 1u) ? localMax.X : localMin.X,
                (corner & 2u) ? localMax.Y : localMin.Y,
                (corner & 4u) ? localMax.Z : localMin.Z
            };
            const Vector3 world = item.Model.TransformPoint(local);
            minBounds.X = std::min(minBounds.X, world.X);
            minBounds.Y = std::min(minBounds.Y, world.Y);
            minBounds.Z = std::min(minBounds.Z, world.Z);
            maxBounds.X = std::max(maxBounds.X, world.X);
            maxBounds.Y = std::max(maxBounds.Y, world.Y);
            maxBounds.Z = std::max(maxBounds.Z, world.Z);
            hasBounds = true;
        }
    }

    const Vector3 center = hasBounds ? (minBounds + maxBounds) * 0.5f : Vector3::Zero();
    const Vector3 extent = hasBounds ? (maxBounds - minBounds) * 0.5f
                                     : Vector3(8.0f, 8.0f, 8.0f);
    const float radius = std::max(extent.Length() + 0.5f, 1.0f);
    const Vector3 travel = lightDirection.XYZ().LengthSquared() > 1e-6f
        ? lightDirection.XYZ().Normalize() : Vector3(0.0f, -1.0f, 0.0f);
    const float distance = radius * 2.0f + 2.0f;
    const Vector3 up = std::abs(travel.Y) > 0.98f
        ? Vector3::UnitZ() : Vector3::UnitY();

    Vector3 eye = center - travel * distance;
    Matrix4x4 view = Matrix4x4::LookAtLH(eye, center, up);

    // Snap the light-space center to texel boundaries to reduce shadow
    // shimmering when the scene (or light direction) moves slightly.
    const float worldPerTexel = (2.0f * radius) /
        static_cast<float>(m_shadowMap.GetResolution());
    const Vector3 centerLS = view.TransformPoint(center);
    const float snappedX = std::round(centerLS.X / worldPerTexel) * worldPerTexel;
    const float snappedY = std::round(centerLS.Y / worldPerTexel) * worldPerTexel;
    const Vector3 rightAxis(view.At(0, 0), view.At(1, 0), view.At(2, 0));
    const Vector3 upAxis(view.At(0, 1), view.At(1, 1), view.At(2, 1));
    eye += rightAxis * (centerLS.X - snappedX) + upAxis * (centerLS.Y - snappedY);
    view = Matrix4x4::LookAtLH(eye, center, up);

    const Matrix4x4 projection = Matrix4x4::OrthographicLH(
        2.0f * radius, 2.0f * radius, 0.1f, distance + radius + 2.0f);
    return view * projection;
}

void Renderer::PrepareShadowPass(
    const Camera& camera,
    const std::vector<RenderItem>& items,
    const Math::Vector4& lightDirection,
    const std::vector<Light>& localLights)
{
    m_cascadeFrame = {};
    m_pointShadowFrame = {};
    if (m_pointLightShadowsEnabled && m_pointLightShadowMap.IsInitialized())
    {
        m_pointShadowFrame = PointLightShadowMap::BuildPointLightShadows(
            localLights, m_pointLightShadowMap.GetConfig());
    }
    if (m_directionalLightCastsShadow && m_cascadeShadowsEnabled &&
        m_cascadeShadowMap.IsInitialized())
    {
        const CascadeShadowMapConfig& config = m_cascadeShadowMap.GetConfig();
        m_cascadeFrame = CascadeShadowMap::BuildCascades(camera, lightDirection, config);
        m_shadowParams = {
            config.DepthBiasNormalized,
            config.NormalBias,
            1.0f / static_cast<float>(config.Resolution),
            config.PCFRadius
        };
        return;
    }
    if (m_directionalLightCastsShadow && m_shadowsEnabled && m_shadowMap.IsInitialized())
    {
        m_shadowViewProjection = ComputeShadowViewProjection(items, lightDirection);
        const ShadowMapConfig& config = m_shadowMap.GetConfig();
        m_shadowParams = {
            config.DepthBiasNormalized,
            config.NormalBias,
            1.0f / static_cast<float>(config.Resolution),
            config.PCFRadius
        };
        return;
    }
    m_shadowParams = Math::Vector4::Zero();
}

void Renderer::RenderShadowPass(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    const Camera& camera,
    const std::vector<RenderItem>& items)
{
    if (frameIndex >= m_frameConstantBuffers.size())
    {
        return;
    }

    auto drawCasters = [this, &commandList, frameIndex, &items](
        RHI::RHIRootSignature& rootSignature, RHI::RHIPipelineState& pipelineState,
        uint32_t constantsParameter)
    {
        RHI::RHIRootSignature* boundRootSignature = nullptr;
        const Mesh* boundMesh = nullptr;
        for (uint32_t i = 0; i < items.size() && i < kMaxRenderItems; ++i)
        {
            const RenderItem& item = items[i];
            if (!item.Mesh || !item.Mesh->IsInitialized() || !item.CastShadow)
            {
                continue;
            }
            if (boundRootSignature != &rootSignature)
            {
                commandList.SetRootSignature(rootSignature);
                commandList.SetPipelineState(pipelineState);
                boundRootSignature = &rootSignature;
                boundMesh = nullptr;
            }
            if (item.Mesh != boundMesh)
            {
                commandList.SetVertexBuffer(0, item.Mesh->GetVertexBuffer());
                commandList.SetIndexBuffer(
                    item.Mesh->GetIndexBuffer(), 0, RHI::RHIFormat::R32_UINT);
                boundMesh = item.Mesh;
            }
            WriteObjectConstants(frameIndex, i, item);
            commandList.SetGraphicsRootConstantBuffer(
                constantsParameter,
                *m_objectConstantBuffers[frameIndex * kMaxRenderItems + i]);
            commandList.DrawIndexed(item.Mesh->GetIndexCount());
        }
    };

    if (m_directionalLightCastsShadow && m_cascadeShadowsEnabled &&
        m_cascadeShadowMap.IsInitialized() && m_cascadeFrame.Count > 0u)
    {
        m_cascadeShadowMap.BeginPass(commandList);
        for (uint32_t cascade = 0; cascade < m_cascadeFrame.Count; ++cascade)
        {
            m_cascadeShadowMap.BeginCascade(
                commandList, frameIndex, cascade,
                m_cascadeFrame.ViewProjections[cascade]);
            drawCasters(
                m_cascadeShadowMap.GetRootSignature(),
                m_cascadeShadowMap.GetPipelineState(),
                CascadeShadowMap::kObjectConstantsParameter);
        }
        m_cascadeShadowMap.EndPass(commandList);
    }
    else if (m_directionalLightCastsShadow && m_shadowsEnabled &&
             m_shadowMap.IsInitialized())
    {
        m_shadowMap.BeginPass(commandList, frameIndex, m_shadowViewProjection);
        drawCasters(
            m_shadowMap.GetRootSignature(),
            m_shadowMap.GetPipelineState(),
            ShadowMap::kObjectConstantsParameter);
        m_shadowMap.EndPass(commandList);
    }

    if (m_pointLightShadowsEnabled && m_pointLightShadowMap.IsInitialized() &&
        m_pointShadowFrame.Count > 0u)
    {
        m_pointLightShadowMap.BeginPass(commandList);
        for (uint32_t slot = 0; slot < m_pointShadowFrame.Count; ++slot)
        {
            for (uint32_t face = 0; face < kCubeFaceCount; ++face)
            {
                m_pointLightShadowMap.BeginFace(
                    commandList, frameIndex, slot, face,
                    m_pointShadowFrame.ViewProjections[slot * kCubeFaceCount + face]);
                drawCasters(
                    m_pointLightShadowMap.GetRootSignature(),
                    m_pointLightShadowMap.GetPipelineState(),
                    PointLightShadowMap::kObjectConstantsParameter);
            }
        }
        m_pointLightShadowMap.EndPass(commandList);
    }

    if (m_contactShadowsEnabled && m_contactShadow.HasDepthBuffer())
    {
        m_contactShadow.BeginPass(
            commandList, frameIndex, camera.GetViewProjectionMatrix());
        drawCasters(
            m_contactShadow.GetRootSignature(),
            m_contactShadow.GetPipelineState(),
            ContactShadow::kObjectConstantsParameter);
        m_contactShadow.EndPass(commandList);
    }
}

void Renderer::RenderFrame(
    const Camera& camera,
    const std::vector<RenderItem>& items,
    const float clearColor[4],
    const Math::Vector4& lightDirection,
    const Math::Vector4& lightColor,
    const Math::Vector4& ambientLight,
    const std::vector<Light>& localLights)
{
    if (!m_initialized || !m_context)
    {
        return;
    }
    if (!EnsureDepthBuffer(m_context->GetWidth(), m_context->GetHeight()) ||
        !EnsureContactShadowBuffer(m_context->GetWidth(), m_context->GetHeight()))
    {
        return;
    }

    std::vector<RenderItem> optimizedItems;
    std::vector<uint32_t> optimizedIndices;
    const std::vector<RenderItem>& sceneItems = m_largeScaleConfig.Enabled
        ? (m_largeScaleOptimizer.Optimize(camera, items, m_largeScaleConfig,
                                          optimizedItems, optimizedIndices),
           optimizedItems)
        : items;

    PrepareShadowPass(camera, sceneItems, lightDirection, localLights);
    RHI::RHIContext::FramePrePass prePass;
    if (!sceneItems.empty() &&
        ((m_shadowsEnabled && m_shadowMap.IsInitialized()) ||
         (m_cascadeShadowsEnabled && m_cascadeShadowMap.IsInitialized()) ||
         (m_pointLightShadowsEnabled && m_pointLightShadowMap.IsInitialized() &&
          m_pointShadowFrame.Count > 0u) ||
         (m_contactShadowsEnabled && m_contactShadow.HasDepthBuffer())))
    {
        prePass = [this, &camera, &sceneItems](RHI::RHICommandList& commandList)
        {
            RenderShadowPass(
                commandList, m_context->GetCurrentFrameIndex(), camera, sceneItems);
        };
    }

    ApplyMemoryOptimization();
    const bool modern = m_modern && m_modern->IsActive();
    if (modern)
    {
        if (!EnsureDepthBuffer(m_context->GetWidth(), m_context->GetHeight()) ||
            !m_modern->EnsureSize(
                m_context->GetWidth(), m_context->GetHeight(), clearColor))
        {
            return;
        }
        m_displayRTV = m_context->GetSwapChain()->GetBackBufferView(
            m_context->GetSwapChain()->GetCurrentBackBufferIndex());
    }

    auto* commandList = m_context->BeginFrame(
        clearColor, modern ? GetModernDepthStencilView() : GetDepthStencilView(),
        1.0f, prePass);
    if (!commandList)
    {
        return;
    }
    if (modern)
    {
        m_modern->Render(*commandList, m_context->GetCurrentFrameIndex(),
            m_displayRTV, camera, sceneItems, clearColor, lightDirection, lightColor,
            ambientLight, localLights);
    }
    else
    {
        Render(*commandList, camera, sceneItems, lightDirection, lightColor,
               ambientLight, localLights);
    }
    m_context->EndFrame();
}

void Renderer::RenderFrameToTarget(
    const RenderTargetDesc& target,
    const Camera& camera,
    const std::vector<RenderItem>& items,
    const float clearColor[4],
    const Math::Vector4& lightDirection,
    const Math::Vector4& lightColor,
    const Math::Vector4& ambientLight,
    const std::vector<Light>& localLights)
{
    if (!m_initialized || !m_context ||
        !EnsureContactShadowBuffer(target.Width, target.Height))
    {
        return;
    }

    std::vector<RenderItem> optimizedItems;
    std::vector<uint32_t> optimizedIndices;
    const std::vector<RenderItem>& sceneItems = m_largeScaleConfig.Enabled
        ? (m_largeScaleOptimizer.Optimize(camera, items, m_largeScaleConfig,
                                          optimizedItems, optimizedIndices),
           optimizedItems)
        : items;

    PrepareShadowPass(camera, sceneItems, lightDirection, localLights);
    RHI::RHIContext::FramePrePass prePass;
    if (!sceneItems.empty() &&
        ((m_shadowsEnabled && m_shadowMap.IsInitialized()) ||
         (m_cascadeShadowsEnabled && m_cascadeShadowMap.IsInitialized()) ||
         (m_pointLightShadowsEnabled && m_pointLightShadowMap.IsInitialized() &&
          m_pointShadowFrame.Count > 0u) ||
         (m_contactShadowsEnabled && m_contactShadow.HasDepthBuffer())))
    {
        prePass = [this, &camera, &sceneItems](RHI::RHICommandList& commandList)
        {
            RenderShadowPass(
                commandList, m_context->GetCurrentFrameIndex(), camera, sceneItems);
        };
    }

    ApplyMemoryOptimization();
    const bool modern = m_modern && m_modern->IsActive();
    if (modern && !m_modern->EnsureSize(target.Width, target.Height, clearColor))
    {
        return;
    }
    m_displayRTV = target.RTV;

    auto* commandList = m_context->BeginFrame(
        clearColor, target.RTV,
        modern ? GetModernDepthStencilView() : target.DSV,
        target.Width, target.Height, 1.0f, prePass);
    if (!commandList)
    {
        return;
    }
    if (modern)
    {
        m_modern->Render(*commandList, m_context->GetCurrentFrameIndex(),
            m_displayRTV, camera, sceneItems, clearColor, lightDirection, lightColor,
            ambientLight, localLights);
    }
    else
    {
        Render(*commandList, camera, sceneItems, lightDirection, lightColor,
               ambientLight, localLights);
    }
    m_context->EndFrame();
}

void Renderer::DrawSkybox(
    RHI::RHICommandList& commandList, uint32_t frameIndex, const Camera& camera,
    RHI::RHIPipelineState* pipelineOverride)
{
    if (!m_environmentMap || !m_environmentMap->IsInitialized() ||
        !m_skyboxMaterial.IsInitialized() || !m_cube.IsInitialized() ||
        frameIndex >= m_skyboxConstantBuffers.size())
    {
        return;
    }

    SkyboxConstants constants{};
    // Translation-free view matrix keeps the skybox centered on the camera.
    constants.ViewProjection =
        Math::Matrix4x4::LookAtLH(
            Math::Vector3::Zero(), camera.GetForwardVector(), Math::Vector3::UnitY()) *
        camera.GetProjectionMatrix();
    constants.ExposureTint = {
        m_skyboxExposure, m_skyboxTint.X, m_skyboxTint.Y, m_skyboxTint.Z
    };

    auto& buffer = m_skyboxConstantBuffers[frameIndex];
    void* mapped = buffer->Map();
    if (!mapped)
    {
        return;
    }
    std::memcpy(mapped, &constants, sizeof(constants));
    buffer->Unmap();

    auto& environmentHeap = m_environmentMap->GetSRVHeap();
    commandList.SetRootSignature(m_skyboxMaterial.GetRootSignature());
    commandList.SetPipelineState(pipelineOverride
        ? *pipelineOverride : m_skyboxMaterial.GetPipelineState());
    commandList.SetGraphicsRootConstantBuffer(SkyboxMaterial::kConstantsParameter, *buffer);
    commandList.SetDescriptorHeap(environmentHeap);
    commandList.SetGraphicsRootDescriptorTable(
        SkyboxMaterial::kEnvironmentTextureParameter, environmentHeap, 0);
    commandList.SetVertexBuffer(0, m_cube.GetVertexBuffer());
    commandList.SetIndexBuffer(m_cube.GetIndexBuffer(), 0, RHI::RHIFormat::R32_UINT);
    commandList.DrawIndexed(m_cube.GetIndexCount());
}

void Renderer::Render(
    RHI::RHICommandList& commandList,
    const Camera& camera,
    const std::vector<RenderItem>& items,
    const Math::Vector4& lightDirection,
    const Math::Vector4& lightColor,
    const Math::Vector4& ambientLight,
    const std::vector<Light>& localLights,
    const std::function<RHI::RHIPipelineState*(const RenderItem&)>& pipelineOverride,
    RHI::RHIPipelineState* skyboxPipelineOverride)
{
    if (!m_initialized || !m_context || items.size() > kMaxRenderItems)
    {
        return;
    }

    const uint32_t frameIndex = m_context->GetCurrentFrameIndex();
    DrawSkybox(commandList, frameIndex, camera, skyboxPipelineOverride);
    if (items.empty())
    {
        return;
    }

    WriteFrameConstants(frameIndex, camera, lightDirection, lightColor,
                        ambientLight, localLights);

    RHI::RHIRootSignature* boundRootSignature = nullptr;
    const Mesh* boundMesh = nullptr;

    for (uint32_t i = 0; i < items.size(); ++i)
    {
        const RenderItem& item = items[i];
        if (!item.Mesh || !item.Mesh->IsInitialized())
        {
            continue;
        }

        RHI::RHIRootSignature* rootSignature = nullptr;
        RHI::RHIPipelineState* pipelineState = nullptr;
        const PBRMaterial* pbr = nullptr;

        if (m_pbrEnabled && item.PBR && item.PBR->IsInitialized())
        {
            pbr = item.PBR;
            rootSignature = &pbr->GetRootSignature();
            pipelineState = &pbr->GetPipelineState();
        }
        else
        {
            const BasicMaterial* material =
                (item.Material && item.Material->IsInitialized())
                    ? item.Material : &m_defaultMaterial;
            if (!material->IsInitialized())
            {
                continue;
            }
            rootSignature = &material->GetRootSignature();
            pipelineState = &material->GetPipelineState();
        }
        if (pipelineOverride)
        {
            if (RHI::RHIPipelineState* overridden = pipelineOverride(item))
            {
                pipelineState = overridden;
            }
        }

        if (rootSignature != boundRootSignature)
        {
            commandList.SetRootSignature(*rootSignature);
            commandList.SetPipelineState(*pipelineState);
            commandList.SetGraphicsRootConstantBuffer(
                BasicMaterial::kFrameConstantsParameter, *m_frameConstantBuffers[frameIndex]);
            boundRootSignature = rootSignature;
            boundMesh = nullptr;
        }
        if (pbr)
        {
            commandList.SetGraphicsRootConstantBuffer(
                PBRMaterial::kMaterialConstantsParameter,
                pbr->GetMaterialConstantsBuffer());

            // D3D12 allows one shader-visible CBV_SRV_UAV heap at a time, so
            // all PBR SRVs share a per-frame descriptor heap. Per-item normal
            // and baseColor maps get dedicated slots to avoid CPU overwrite
            // races within the same command list.
            auto& textureHeap = *m_pbrTextureHeaps[frameIndex];
            const Texture2D* normalTexture =
                (pbr->HasNormalMap() && pbr->GetNormalTexture())
                    ? pbr->GetNormalTexture() : m_defaultNormalTexture.get();
            const bool iblActive = m_iblIntensity > 0.001f &&
                                   m_environmentMap && m_iblMap.HasGenerated();
            RHI::RHITexture& irradianceTexture = iblActive
                ? m_iblMap.GetIrradianceTexture()
                : m_fallbackEnvironment.GetTexture();
            RHI::RHITexture& prefilteredTexture = iblActive
                ? m_iblMap.GetPrefilteredTexture()
                : m_fallbackEnvironment.GetTexture();

            const bool shadowActive = m_shadowsEnabled && m_shadowMap.IsInitialized();
            RHI::RHITexture& shadowTexture = shadowActive
                ? m_shadowMap.GetTexture() : m_whiteTexture->GetTexture();
            const bool cascadeActive =
                m_cascadeShadowsEnabled && m_cascadeShadowMap.IsInitialized();
            RHI::RHITexture& cascadeTexture = cascadeActive
                ? m_cascadeShadowMap.GetTexture() : *m_fallbackCascadeTexture;
            const bool pointShadowActive =
                m_pointLightShadowsEnabled && m_pointLightShadowMap.IsInitialized() &&
                m_pointShadowFrame.Count > 0u;
            RHI::RHITexture& pointShadowTexture = pointShadowActive
                ? m_pointLightShadowMap.GetTexture() : *m_fallbackPointShadowTexture;
            const bool contactShadowActive =
                m_contactShadowsEnabled && m_contactShadow.HasDepthBuffer();
            RHI::RHITexture& contactShadowTexture = contactShadowActive
                ? m_contactShadow.GetTexture() : m_whiteTexture->GetTexture();

            const Texture2D* itemTextures[5] = {
                normalTexture,
                (pbr->HasBaseColorMap() && pbr->GetBaseColorTexture())
                    ? pbr->GetBaseColorTexture() : m_whiteTexture.get(),
                (pbr->HasMetallicRoughnessMap() && pbr->GetMetallicRoughnessTexture())
                    ? pbr->GetMetallicRoughnessTexture() : m_whiteTexture.get(),
                (pbr->HasOcclusionMap() && pbr->GetOcclusionTexture())
                    ? pbr->GetOcclusionTexture() : m_whiteTexture.get(),
                (pbr->HasEmissiveMap() && pbr->GetEmissiveTexture())
                    ? pbr->GetEmissiveTexture() : m_whiteTexture.get()
            };
            textureHeap.CreateShaderResourceView(itemTextures[0]->GetTexture(), 0);
            textureHeap.CreateShaderResourceView(irradianceTexture, 1);
            textureHeap.CreateShaderResourceView(prefilteredTexture, 2);
            textureHeap.CreateShaderResourceView(m_brdfLUT.GetTexture(), 3);
            textureHeap.CreateShaderResourceView(shadowTexture, 4);
            textureHeap.CreateShaderResourceView(cascadeTexture, 5);
            textureHeap.CreateShaderResourceView(pointShadowTexture, 6);
            textureHeap.CreateShaderResourceView(contactShadowTexture, 7);
            textureHeap.CreateShaderResourceView(itemTextures[1]->GetTexture(), 8);
            textureHeap.CreateShaderResourceView(itemTextures[2]->GetTexture(), 9);
            textureHeap.CreateShaderResourceView(itemTextures[3]->GetTexture(), 10);
            textureHeap.CreateShaderResourceView(itemTextures[4]->GetTexture(), 11);
            commandList.SetDescriptorHeap(textureHeap);
            for (uint32_t param = PBRMaterial::kNormalTextureParameter;
                 param <= PBRMaterial::kEmissiveTextureParameter; ++param)
            {
                commandList.SetGraphicsRootDescriptorTable(
                    param, textureHeap, param - PBRMaterial::kNormalTextureParameter);
            }
            const uint32_t perItemSlot =
                PBRMaterial::kMaterialTextureCount + i * 5;
            for (uint32_t t = 0; t < 5; ++t)
            {
                textureHeap.CreateShaderResourceView(
                    itemTextures[t]->GetTexture(), perItemSlot + t);
            }
            // Only t0 and t8..t11 are per-item material maps. Rebinding t1..t7
            // here would clobber the IBL cubemaps, BRDF LUT and shadow maps.
            commandList.SetGraphicsRootDescriptorTable(
                PBRMaterial::kNormalTextureParameter, textureHeap, perItemSlot);
            for (uint32_t t = 0; t < 4; ++t)
            {
                commandList.SetGraphicsRootDescriptorTable(
                    PBRMaterial::kBaseColorTextureParameter + t,
                    textureHeap, perItemSlot + 1u + t);
            }
        }
        if (item.Mesh != boundMesh)
        {
            commandList.SetVertexBuffer(0, item.Mesh->GetVertexBuffer());
            commandList.SetIndexBuffer(
                item.Mesh->GetIndexBuffer(), 0, RHI::RHIFormat::R32_UINT);
            boundMesh = item.Mesh;
        }

        WriteObjectConstants(frameIndex, i, item);
        commandList.SetGraphicsRootConstantBuffer(
            BasicMaterial::kObjectConstantsParameter,
            *m_objectConstantBuffers[frameIndex * kMaxRenderItems + i]);
        commandList.DrawIndexed(item.Mesh->GetIndexCount());
    }
}

Stage7Config Renderer::ApplyMemoryDegrade(
    const Stage7Config& base, uint32_t degradeLevel)
{
    Stage7Config effective = base;
    if (degradeLevel >= 1u)
    {
        // Drop the highest-VRAM optional features first (DXR acceleration
        // structures, CSM-occluded shafts, DOF and full-resolution bloom).
        effective.RayTracingEnabled = false;
        effective.GlobalIlluminationEnabled = false;
        effective.VolumetricShaftsEnabled = false;
        effective.DepthOfFieldEnabled = false;
        effective.BloomScale = 0.25f;
    }
    if (degradeLevel >= 2u)
    {
        effective.SunShaftsEnabled = false;
        effective.MotionBlurEnabled = false;
        effective.BloomEnabled = false;
        effective.SSAOEnabled = false;
        effective.TAAEnabled = false;
        effective.FogStepCount = 8u;
    }
    return effective;
}

void Renderer::ApplyMemoryOptimization()
{
    m_memoryBudget.Evaluate(m_memoryOptimizationConfig);
    if (!m_modern)
    {
        return;
    }
    const Stage7Config effective =
        ApplyMemoryDegrade(m_baseStage7Config, m_memoryBudget.GetDegradeLevel());
    const Stage7Config& current = m_modern->GetConfig();
    const bool same =
        effective.RayTracingEnabled == current.RayTracingEnabled &&
        effective.GlobalIlluminationEnabled == current.GlobalIlluminationEnabled &&
        effective.VolumetricShaftsEnabled == current.VolumetricShaftsEnabled &&
        effective.DepthOfFieldEnabled == current.DepthOfFieldEnabled &&
        effective.BloomScale == current.BloomScale &&
        effective.SunShaftsEnabled == current.SunShaftsEnabled &&
        effective.MotionBlurEnabled == current.MotionBlurEnabled &&
        effective.BloomEnabled == current.BloomEnabled &&
        effective.SSAOEnabled == current.SSAOEnabled &&
        effective.TAAEnabled == current.TAAEnabled &&
        effective.FogStepCount == current.FogStepCount;
    if (m_memoryConfigDirty || !same)
    {
        m_modern->SetConfig(effective);
        m_memoryConfigDirty = false;
    }
}

} // namespace Aether::Renderer
