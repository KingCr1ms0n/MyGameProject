#include "Renderer/Renderer.h"

#include <algorithm>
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
    const std::string& brdfLUTShaderFilePath)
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

    m_pbrTextureHeaps.clear();
    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        RHI::RHIDescriptorHeapDesc heapDesc{};
        heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
        heapDesc.Capacity = 4;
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

    m_objectConstantBuffers.clear();
    m_frameConstantBuffers.clear();
    m_skyboxConstantBuffers.clear();
    m_pbrTextureHeaps.clear();
    m_skyboxMaterial.Shutdown();
    m_environmentMap = nullptr;
    m_iblIntensity = 0.0f;
    m_useBRDFLUT = true;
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
    if (!EnsureDepthBuffer(m_context->GetWidth(), m_context->GetHeight()))
    {
        return;
    }

    auto* commandList = m_context->BeginFrame(clearColor, GetDepthStencilView());
    if (!commandList)
    {
        return;
    }
    Render(*commandList, camera, items, lightDirection, lightColor,
           ambientLight, localLights);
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
    if (!m_initialized || !m_context)
    {
        return;
    }

    auto* commandList = m_context->BeginFrame(
        clearColor, target.RTV, target.DSV, target.Width, target.Height, 1.0f);
    if (!commandList)
    {
        return;
    }
    Render(*commandList, camera, items, lightDirection, lightColor,
           ambientLight, localLights);
    m_context->EndFrame();
}

void Renderer::DrawSkybox(
    RHI::RHICommandList& commandList, uint32_t frameIndex, const Camera& camera)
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
    commandList.SetPipelineState(m_skyboxMaterial.GetPipelineState());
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
    const std::vector<Light>& localLights)
{
    if (!m_initialized || !m_context || items.size() > kMaxRenderItems)
    {
        return;
    }

    const uint32_t frameIndex = m_context->GetCurrentFrameIndex();
    DrawSkybox(commandList, frameIndex, camera);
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

        if (item.PBR && item.PBR->IsInitialized())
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
            // all four PBR SRVs share a per-frame descriptor heap.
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

            textureHeap.CreateShaderResourceView(normalTexture->GetTexture(), 0);
            textureHeap.CreateShaderResourceView(irradianceTexture, 1);
            textureHeap.CreateShaderResourceView(prefilteredTexture, 2);
            textureHeap.CreateShaderResourceView(m_brdfLUT.GetTexture(), 3);
            commandList.SetDescriptorHeap(textureHeap);
            commandList.SetGraphicsRootDescriptorTable(
                PBRMaterial::kNormalTextureParameter, textureHeap, 0);
            commandList.SetGraphicsRootDescriptorTable(
                PBRMaterial::kIrradianceTextureParameter, textureHeap, 1);
            commandList.SetGraphicsRootDescriptorTable(
                PBRMaterial::kPrefilteredTextureParameter, textureHeap, 2);
            commandList.SetGraphicsRootDescriptorTable(
                PBRMaterial::kBRDFLUTParameter, textureHeap, 3);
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

} // namespace Aether::Renderer
