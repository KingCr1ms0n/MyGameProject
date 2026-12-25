#include "Renderer/Shadow/PointLightShadowMap.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Core/Logging/Log.h"
#include "Core/Math/MathUtils.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

namespace
{

// Must match ShadowConstants (b0) in Shadow.hlsl, reused by the point shadow pass.
struct PointShadowConstants
{
    Math::Matrix4x4 ViewProjection;
};
static_assert(sizeof(PointShadowConstants) == 64, "PointShadowConstants layout mismatch");

} // namespace

std::array<PointShadowFaceBasis, kCubeFaceCount> PointLightShadowMap::GetFaceBases()
{
    using namespace Math;
    // D3D12 cubemap face order: +X, -X, +Y, -Y, +Z, -Z, with the "up"
    // directions required by the DirectX cubemap coordinate convention.
    return {{
        { Vector3::UnitX(),  -Vector3::UnitZ(), Vector3::UnitY()  }, // +X: right = -Z, up = +Y
        { -Vector3::UnitX(),  Vector3::UnitZ(), Vector3::UnitY()  }, // -X: right = +Z, up = +Y
        { Vector3::UnitY(),  -Vector3::UnitX(), Vector3::UnitZ()  }, // +Y: right = -X, up = +Z
        { -Vector3::UnitY(), -Vector3::UnitX(), -Vector3::UnitZ() }, // -Y: right = -X, up = -Z
        { Vector3::UnitZ(),   Vector3::UnitX(), Vector3::UnitY()  }, // +Z: right = +X, up = +Y
        { -Vector3::UnitZ(), -Vector3::UnitX(), Vector3::UnitY()  }  // -Z: right = -X, up = +Y
    }};
}

uint32_t PointLightShadowMap::ComputeCubeFace(const Math::Vector3& direction)
{
    const float ax = std::abs(direction.X);
    const float ay = std::abs(direction.Y);
    const float az = std::abs(direction.Z);
    // D3D tie-break order: X wins ties, then Y, then Z.
    if (ax >= ay && ax >= az)
    {
        return direction.X >= 0.0f ? 0u : 1u;
    }
    if (ay >= az)
    {
        return direction.Y >= 0.0f ? 2u : 3u;
    }
    return direction.Z >= 0.0f ? 4u : 5u;
}

std::array<Math::Matrix4x4, kCubeFaceCount> PointLightShadowMap::BuildFaceViewProjections(
    const Math::Vector3& lightPosition, float nearPlane, float farPlane)
{
    using namespace Math;
    const float nearZ = std::max(nearPlane, 0.01f);
    const float farZ = std::max(farPlane, nearZ + 0.1f);
    const Matrix4x4 projection = Matrix4x4::PerspectiveLH(kPi * 0.5f, 1.0f, nearZ, farZ);
    const auto bases = GetFaceBases();

    std::array<Matrix4x4, kCubeFaceCount> viewProjections{};
    for (uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        const Matrix4x4 view = Matrix4x4::LookAtLH(
            lightPosition, lightPosition + bases[face].Direction, bases[face].Up);
        viewProjections[face] = view * projection;
    }
    return viewProjections;
}

PointLightShadowFrameData PointLightShadowMap::BuildPointLightShadows(
    const std::vector<Light>& localLights,
    const PointLightShadowMapConfig& config)
{
    PointLightShadowFrameData frame{};
    const float nearPlane = std::max(config.NearPlane, 0.01f);
    const float defaultRange = std::max(config.DefaultRange, nearPlane + 0.1f);

    for (uint32_t i = 0; i < localLights.size() &&
                         frame.Count < kMaxPointShadowLights; ++i)
    {
        const Light& light = localLights[i];
        if (light.Type != LightType::Point)
        {
            continue;
        }
        const float range = light.Range > 0.0f ? light.Range : defaultRange;
        const float farPlane = std::clamp(range, nearPlane + 0.1f, 200.0f);
        const uint32_t slot = frame.Count++;
        frame.LightIndices[slot] = i;
        frame.FarPlanes[slot] = farPlane;

        const auto faces = BuildFaceViewProjections(light.Position, nearPlane, farPlane);
        for (uint32_t face = 0; face < kCubeFaceCount; ++face)
        {
            frame.ViewProjections[slot * kCubeFaceCount + face] = faces[face];
        }
    }
    return frame;
}

bool PointLightShadowMap::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& shaderFilePath,
    const PointLightShadowMapConfig& config)
{
    Shutdown();
    m_device = &device;
    m_config = config;
    m_config.FaceResolution = std::max<uint32_t>(m_config.FaceResolution, 64u);
    m_config.NearPlane = std::clamp(m_config.NearPlane, 0.01f, 10.0f);
    m_config.DefaultRange = std::max(m_config.DefaultRange, 1.0f);

    // Shadow.hlsl's VSMain consumes ShadowConstants (b0) and ObjectConstants (b1),
    // so the same depth-only vertex shader works for directional and point passes.
    const ShaderCompileResult vs =
        compiler.CompileFile(shaderFilePath, "VSMain", "vs_6_0");
    if (!vs.Success)
    {
        AETHER_LOG_ERROR("Renderer", "Point shadow vertex shader compilation failed: ",
            vs.Diagnostics);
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
    m_constants.reserve(RHI::RHIContext::kFramesInFlight * kTotalFaces);
    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        for (uint32_t face = 0; face < kTotalFaces; ++face)
        {
            RHI::RHIBufferDesc bufferDesc{};
            bufferDesc.SizeInBytes = sizeof(PointShadowConstants);
            bufferDesc.Usage = RHI::RHIBufferUsage::Constant;
            bufferDesc.CPUAccessible = true;
            bufferDesc.DebugName = "PointShadowConstants";
            auto buffer = device.CreateBuffer(bufferDesc);
            if (!buffer)
            {
                Shutdown();
                return false;
            }
            m_constants.push_back(std::move(buffer));
        }
    }
    m_constantsReady = true;

    AETHER_LOG_INFO("Renderer", "Point light shadow maps initialized (",
        kMaxPointShadowLights, " cubes, ", kCubeFaceCount, " faces x ",
        m_config.FaceResolution, "x", m_config.FaceResolution,
        ", PCF radius = ", m_config.PCFRadius, ")");
    return true;
}

bool PointLightShadowMap::InitializeResources(RHI::RHIDevice& device)
{
    m_dsvs.fill({});
    m_dsvHeap.reset();
    m_depthTexture.reset();
    m_inShaderResourceState = false;

    RHI::RHITextureDesc depthDesc{};
    depthDesc.Width = m_config.FaceResolution;
    depthDesc.Height = m_config.FaceResolution;
    depthDesc.DepthOrArraySize = static_cast<uint16_t>(kMaxPointShadowLights);
    depthDesc.Dimension = RHI::RHITextureDimension::TextureCubeArray;
    depthDesc.Format = RHI::RHIFormat::D32_FLOAT;
    depthDesc.Usage = RHI::RHITextureUsage::DepthStencil |
                      RHI::RHITextureUsage::ShaderResource;
    depthDesc.InitialState = RHI::RHIResourceState::DepthWrite;
    depthDesc.DebugName = "PointLightShadowCubeArray";
    m_depthTexture = device.CreateTexture(depthDesc);

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::DSV;
    heapDesc.Capacity = kTotalFaces;
    m_dsvHeap = device.CreateDescriptorHeap(heapDesc);

    if (!m_depthTexture || !m_dsvHeap)
    {
        return false;
    }
    for (uint32_t face = 0; face < kTotalFaces; ++face)
    {
        m_dsvs[face] = m_dsvHeap->CreateDepthStencilView(*m_depthTexture, face, face);
        if (!m_dsvs[face].Valid)
        {
            return false;
        }
    }
    return true;
}

bool PointLightShadowMap::CreatePipeline(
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
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    pipelineDesc.DepthTestEnabled = true;
    pipelineDesc.DepthWriteEnabled = true;
    pipelineDesc.DepthBias = m_config.DepthBias;
    pipelineDesc.SlopeScaledDepthBias = m_config.SlopeScaledDepthBias;

    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);
    return m_pipeline != nullptr;
}

void PointLightShadowMap::SetConfig(const PointLightShadowMapConfig& config)
{
    if (!m_device || !IsInitialized())
    {
        return;
    }
    const PointLightShadowMapConfig previous = m_config;
    m_config = config;
    m_config.FaceResolution = std::max<uint32_t>(m_config.FaceResolution, 64u);
    m_config.NearPlane = std::clamp(m_config.NearPlane, 0.01f, 10.0f);
    m_config.DefaultRange = std::max(m_config.DefaultRange, 1.0f);

    if (m_config.FaceResolution != previous.FaceResolution)
    {
        if (!InitializeResources(*m_device))
        {
            AETHER_LOG_ERROR("Renderer", "Failed to resize point shadow map to ",
                m_config.FaceResolution, "x", m_config.FaceResolution);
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

void PointLightShadowMap::BeginPass(RHI::RHICommandList& commandList)
{
    if (!IsInitialized())
    {
        return;
    }
    if (m_inShaderResourceState)
    {
        commandList.TransitionBarrier(
            *m_depthTexture,
            RHI::RHIResourceState::ShaderResource,
            RHI::RHIResourceState::DepthWrite);
        m_inShaderResourceState = false;
    }
    commandList.SetRootSignature(*m_rootSignature);
    commandList.SetPipelineState(*m_pipeline);
}

void PointLightShadowMap::BeginFace(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    uint32_t shadowLightIndex,
    uint32_t faceIndex,
    const Math::Matrix4x4& viewProjection)
{
    if (!IsInitialized() || frameIndex >= RHI::RHIContext::kFramesInFlight ||
        shadowLightIndex >= kMaxPointShadowLights || faceIndex >= kCubeFaceCount)
    {
        return;
    }
    const uint32_t face = shadowLightIndex * kCubeFaceCount + faceIndex;
    RHI::RHIBuffer& buffer = *m_constants[frameIndex * kTotalFaces + face];

    PointShadowConstants constants{};
    constants.ViewProjection = viewProjection;
    void* mapped = buffer.Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        buffer.Unmap();
    }

    const float resolution = static_cast<float>(m_config.FaceResolution);
    commandList.ClearDepthStencil(m_dsvs[face], 1.0f);
    commandList.SetRenderTarget({}, m_dsvs[face]);
    commandList.SetViewport(0.0f, 0.0f, resolution, resolution);
    commandList.SetScissorRect(
        0, 0, static_cast<int32_t>(m_config.FaceResolution),
        static_cast<int32_t>(m_config.FaceResolution));
    commandList.SetGraphicsRootConstantBuffer(kShadowConstantsParameter, buffer);
}

void PointLightShadowMap::EndPass(RHI::RHICommandList& commandList)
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

void PointLightShadowMap::Shutdown()
{
    m_constants.clear();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_dsvs.fill({});
    m_dsvHeap.reset();
    m_depthTexture.reset();
    m_constantsReady = false;
    m_inShaderResourceState = false;
    m_device = nullptr;
    m_config = {};
}

} // namespace Aether::Renderer
